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

enum class Verb { Get, Post, Delete };

} // namespace

struct HttpClient::Impl {
    HttpClientConfig config;
    // GET and POST use separate sessions: cpr keeps a body set on a session
    // and would send it with a later GET. DELETE has no body and shares the
    // GET session; cpr resets the custom method before each GET.
    cpr::Session get_session;
    cpr::Session post_session;
    std::string body;
    bool too_large = false;
    const std::atomic<bool>* cancel = nullptr;

    bool configure(cpr::Session& s, const std::string& token, bool json_body);
    cpr::Header headers(const std::string& token, bool json_body) const;
    HttpOutcome perform(cpr::Session& s, std::string_view path, const std::atomic<bool>& cancel, Verb verb);
};

cpr::Header HttpClient::Impl::headers(const std::string& token, bool json_body) const {
    cpr::Header h{{"Accept", "application/json"}};
    if (!token.empty()) {
        switch (config.token_header) {
        case TokenHeader::Bearer:
            h.emplace("Authorization", "Bearer " + token);
            break;
        case TokenHeader::XAuthToken:
            h.emplace("X-Auth-Token", token);
            break;
        case TokenHeader::None:
            break;
        }
    }
    if (json_body) {
        h.emplace("Content-Type", "application/json");
    }
    return h;
}

bool HttpClient::Impl::configure(cpr::Session& s, const std::string& token, bool json_body) {
    const HttpClientConfig& cfg = config;
    Impl* self = this; // Stable: Impl is heap-allocated and never moved.

    // The token lives only in the session's headers; it is never logged and,
    // because redirects are refused, never sent to another URL.
    s.SetHeader(headers(token, json_body));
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
    return ok;
}

HttpOutcome HttpClient::Impl::perform(cpr::Session& s, std::string_view path,
                                      const std::atomic<bool>& cancel_flag, Verb verb) {
    body.clear();
    too_large = false;
    cancel = &cancel_flag;
    s.SetUrl(cpr::Url{config.endpoint.url(path)});
    const cpr::Response r = verb == Verb::Post ? s.Post() : verb == Verb::Delete ? s.Delete() : s.Get();
    cancel = nullptr;
    if (r.error.code != cpr::ErrorCode::OK) {
        return std::unexpected(TransportError{classify(r.error.code, too_large), r.error.message});
    }
    HttpResponse response{r.status_code, std::move(body)};
    if (config.capture_subject_token) {
        if (auto it = r.header.find("X-Subject-Token"); it != r.header.end()) {
            response.subject_token = it->second;
        }
    }
    return response;
}

std::expected<std::unique_ptr<HttpClient>, std::string> HttpClient::create(HttpClientConfig config,
                                                                           const std::string& token) {
    auto impl = std::make_unique<Impl>();
    impl->config = std::move(config);
    if (!impl->configure(impl->get_session, token, false) ||
        !impl->configure(impl->post_session, token, true)) {
        return std::unexpected(std::string("libcurl does not support a required option (need >= 7.85)"));
    }
    return std::unique_ptr<HttpClient>(new HttpClient(std::move(impl)));
}

HttpClient::HttpClient(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
HttpClient::~HttpClient() = default;

HttpOutcome HttpClient::get(std::string_view path, const std::atomic<bool>& cancel) {
    return impl_->perform(impl_->get_session, path, cancel, Verb::Get);
}

HttpOutcome HttpClient::del(std::string_view path, const std::atomic<bool>& cancel) {
    return impl_->perform(impl_->get_session, path, cancel, Verb::Delete);
}

HttpOutcome HttpClient::post(std::string_view path, std::string json_body, const std::atomic<bool>& cancel) {
    impl_->post_session.SetBody(cpr::Body{std::move(json_body)});
    HttpOutcome outcome = impl_->perform(impl_->post_session, path, cancel, Verb::Post);
    // A login body holds the password: do not keep it in the session.
    impl_->post_session.SetBody(cpr::Body{});
    return outcome;
}

void HttpClient::set_token(const std::string& token) {
    impl_->get_session.SetHeader(impl_->headers(token, false));
    impl_->post_session.SetHeader(impl_->headers(token, true));
}

} // namespace btxr
