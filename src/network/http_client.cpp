#include "network/http_client.hpp"

#include <curl/curl.h>

#include <mutex>

namespace btxr {
namespace {

std::once_flag g_curl_init;

TransportErrorKind classify(CURLcode code, bool too_large) {
    switch (code) {
    case CURLE_OPERATION_TIMEDOUT:
        return TransportErrorKind::Timeout;
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_COULDNT_CONNECT:
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING:
        return TransportErrorKind::Connection;
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ISSUER_ERROR:
    case CURLE_SSL_PINNEDPUBKEYNOTMATCH:
    case CURLE_SSL_INVALIDCERTSTATUS:
        return TransportErrorKind::Tls;
    case CURLE_FILESIZE_EXCEEDED:
        return TransportErrorKind::ResponseTooLarge;
    case CURLE_WRITE_ERROR:
        return too_large ? TransportErrorKind::ResponseTooLarge : TransportErrorKind::Other;
    case CURLE_ABORTED_BY_CALLBACK:
        return TransportErrorKind::Cancelled;
    default:
        return TransportErrorKind::Other;
    }
}

} // namespace

struct HttpClient::Impl {
    HttpClientConfig config;
    CURL* curl = nullptr;
    curl_slist* headers = nullptr;
    std::string body;
    bool too_large = false;
    const std::atomic<bool>* cancel = nullptr;
    char error[CURL_ERROR_SIZE] = {};

    ~Impl() {
        curl_slist_free_all(headers);
        if (curl) {
            curl_easy_cleanup(curl);
        }
    }

    static std::size_t on_write(char* data, std::size_t size, std::size_t count, void* user) {
        auto* self = static_cast<Impl*>(user);
        const std::size_t n = size * count;
        if (self->body.size() + n > self->config.max_response_bytes) {
            self->too_large = true;
            return 0; // Aborts the transfer with CURLE_WRITE_ERROR.
        }
        self->body.append(data, n);
        return n;
    }

    static int on_progress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        const auto* self = static_cast<Impl*>(user);
        return self->cancel && self->cancel->load() ? 1 : 0;
    }
};

std::expected<std::unique_ptr<HttpClient>, std::string> HttpClient::create(HttpClientConfig config,
                                                                           const std::string& bearer_token) {
    std::call_once(g_curl_init, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    auto impl = std::make_unique<Impl>();
    impl->config = std::move(config);
    impl->curl = curl_easy_init();
    if (!impl->curl) {
        return std::unexpected(std::string("libcurl initialization failed"));
    }

    // The token lives only in this header list; it is never logged and,
    // because redirects are refused, never sent to another URL.
    const std::string authorization = "Authorization: Bearer " + bearer_token;
    for (const std::string& h : {authorization, std::string("Accept: application/json")}) {
        curl_slist* next = curl_slist_append(impl->headers, h.c_str());
        if (!next) {
            return std::unexpected(std::string("libcurl header allocation failed"));
        }
        impl->headers = next;
    }

    CURL* c = impl->curl;
    const HttpClientConfig& cfg = impl->config;
    const long verify = cfg.verify_certificate ? 1L : 0L;
    bool ok = curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, cfg.endpoint.scheme.c_str()) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, verify) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, verify * 2) == CURLE_OK;
    ok =
        ok && curl_easy_setopt(c, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2)) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, static_cast<long>(cfg.timeout_ms)) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(cfg.timeout_ms)) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_HTTPHEADER, impl->headers) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_USERAGENT, cfg.user_agent.c_str()) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_MAXFILESIZE_LARGE,
                                static_cast<curl_off_t>(cfg.max_response_bytes)) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, &Impl::on_write) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_WRITEDATA, impl.get()) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, &Impl::on_progress) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_XFERINFODATA, impl.get()) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L) == CURLE_OK;
    ok = ok && curl_easy_setopt(c, CURLOPT_ERRORBUFFER, impl->error) == CURLE_OK;
    if (cfg.endpoint.loopback) {
        // Never route loopback traffic, possibly plain HTTP, through a proxy.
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
    m.error[0] = '\0';
    const std::string url = m.config.endpoint.url(path);
    curl_easy_setopt(m.curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(m.curl, CURLOPT_HTTPGET, 1L);

    const CURLcode code = curl_easy_perform(m.curl);
    m.cancel = nullptr;
    if (code != CURLE_OK) {
        std::string detail = m.error[0] ? m.error : curl_easy_strerror(code);
        return std::unexpected(TransportError{classify(code, m.too_large), std::move(detail)});
    }
    long status = 0;
    curl_easy_getinfo(m.curl, CURLINFO_RESPONSE_CODE, &status);
    return HttpResponse{status, std::move(m.body)};
}

} // namespace btxr
