#include "network/http_client.hpp"

#include <cpr/cpr.h>
#include <curl/curl.h>

namespace btxr {
namespace {

TransportErrorKind classify(cpr::ErrorCode code, bool too_large) {
    using E = cpr::ErrorCode;
    switch (code) {
    case E::OPERATION_TIMEDOUT:
        return TransportErrorKind::Timeout;
    case E::COULDNT_RESOLVE_HOST:
    case E::COULDNT_RESOLVE_PROXY:
    case E::COULDNT_CONNECT:
    case E::SEND_ERROR:
    case E::RECV_ERROR:
    case E::GOT_NOTHING:
        return TransportErrorKind::Connection;
    case E::PEER_FAILED_VERIFICATION:
    case E::SSL_CONNECT_ERROR:
    case E::SSL_CERTPROBLEM:
    case E::SSL_CIPHER:
    case E::SSL_CACERT_BADFILE:
    case E::SSL_ISSUER_ERROR:
    case E::SSL_PINNEDPUBKEYNOTMATCH:
    case E::SSL_INVALIDCERTSTATUS:
        return TransportErrorKind::Tls;
    case E::FILESIZE_EXCEEDED:
    case E::TOO_LARGE:
        return TransportErrorKind::ResponseTooLarge;
    case E::WRITE_ERROR:
    case E::ABORTED_BY_CALLBACK:
        // The write callback aborts this way when the body is too large.
        return too_large ? TransportErrorKind::ResponseTooLarge : TransportErrorKind::Cancelled;
    default:
        return TransportErrorKind::Other;
    }
}

} // namespace

struct HttpClient::Impl {
    HttpClientConfig config;
    cpr::Session session;
    std::string body;
    bool too_large = false;
    const std::atomic<bool>* cancel = nullptr;
};

std::expected<std::unique_ptr<HttpClient>, std::string> HttpClient::create(HttpClientConfig config,
                                                                           const std::string& bearer_token) {
    auto impl = std::make_unique<Impl>();
    impl->config = std::move(config);
    const HttpClientConfig& cfg = impl->config;
    cpr::Session& s = impl->session;
    Impl* self = impl.get(); // Stable: Impl is heap-allocated and never moved.

    // The token lives only in the session's headers; it is never logged and,
    // because redirects are refused, never sent to another URL.
    s.SetHeader(cpr::Header{{"Authorization", "Bearer " + bearer_token}, {"Accept", "application/json"}});
    s.SetUserAgent(cpr::UserAgent{cfg.user_agent});
    s.SetTimeout(cpr::Timeout{std::chrono::milliseconds(cfg.timeout_ms)});
    s.SetConnectTimeout(cpr::ConnectTimeout{std::chrono::milliseconds(cfg.timeout_ms)});
    s.SetRedirect(cpr::Redirect{0L, false, false, cpr::PostRedirectFlags::NONE});
    s.SetSslOptions(cpr::Ssl(cpr::ssl::TLSv1_2{}, cpr::ssl::VerifyHost{cfg.verify_certificate},
                             cpr::ssl::VerifyPeer{cfg.verify_certificate}));
    s.SetWriteCallback(cpr::WriteCallback{[self](std::string_view data, intptr_t) {
        if (self->body.size() + data.size() > self->config.max_response_bytes) {
            self->too_large = true;
            return false; // Aborts the transfer.
        }
        self->body.append(data);
        return true;
    }});
    s.SetProgressCallback(cpr::ProgressCallback{
        [self](cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, intptr_t) {
            return !(self->cancel && self->cancel->load());
        }});

    // Hardening that cpr does not expose: pin the scheme, bound the size, and
    // never route loopback traffic (possibly plain HTTP) through a proxy.
    CURL* c = s.GetCurlHolder()->handle;
    bool ok = curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, cfg.endpoint.scheme.c_str()) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_MAXFILESIZE_LARGE,
                                static_cast<curl_off_t>(cfg.max_response_bytes)) == CURLE_OK;
    if (cfg.endpoint.loopback) {
        ok = ok && curl_easy_setopt(c, CURLOPT_NOPROXY, "*") == CURLE_OK;
    }
    if (!ok) {
        return std::unexpected(std::string("libcurl does not support a required option (need >= 7.85)"));
    }
    return std::unique_ptr<HttpClient>(new HttpClient(std::move(impl)));
}

HttpClient::HttpClient(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
HttpClient::~HttpClient() = default;

HttpOutcome HttpClient::get(std::string_view path, const std::atomic<bool>& cancel) {
    Impl& m = *impl_;
    m.body.clear();
    m.too_large = false;
    m.cancel = &cancel;
    m.session.SetUrl(cpr::Url{m.config.endpoint.url(path)});
    const cpr::Response r = m.session.Get();
    m.cancel = nullptr;
    if (r.error.code != cpr::ErrorCode::OK) {
        return std::unexpected(TransportError{classify(r.error.code, m.too_large), r.error.message});
    }
    return HttpResponse{r.status_code, std::move(m.body)};
}

} // namespace btxr
