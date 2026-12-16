#include "network/network_worker.hpp"

#include "network/http_client.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace btxr {

NetworkWorker::NetworkWorker(std::unique_ptr<HttpClient> client, std::unique_ptr<HttpClient> auth_client,
                             ProtocolContext context, std::optional<KeystoneCredentials> credentials)
    : client_(std::move(client)), auth_client_(std::move(auth_client)), context_(std::move(context)),
      credentials_(std::move(credentials)), thread_([this] { run(); }) {}

NetworkWorker::~NetworkWorker() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

bool NetworkWorker::submit(ApiRequest request) {
    {
        std::lock_guard lock(mutex_);
        if (queue_.size() >= kQueueCapacity) {
            ++rejected_;
            return false;
        }
        queue_.push_back(std::move(request));
    }
    wake_.notify_one();
    return true;
}

std::vector<ApiResult> NetworkWorker::take_results() {
    std::lock_guard lock(mutex_);
    return std::exchange(results_, {});
}

void NetworkWorker::run() {
    for (;;) {
        ApiRequest request;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (stop_) {
                return;
            }
            request = std::move(queue_.front());
            queue_.pop_front();
        }
        const auto start = std::chrono::steady_clock::now();
        ApiResult result = request.kind == ApiRequestKind::Login ? login(request) : perform(request);
        result.latency_ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::lock_guard lock(mutex_);
        results_.push_back(std::move(result));
    }
}

ApiResult NetworkWorker::perform(const ApiRequest& request) {
    const std::string path = request_path(request, context_.protocol);
    HttpOutcome outcome;
    switch (request_method(request)) {
    case HttpMethod::Post:
        outcome = client_->post(path, request_body(request, context_.protocol), stop_);
        break;
    case HttpMethod::Delete:
        outcome = client_->del(path, stop_);
        break;
    case HttpMethod::Get:
        outcome = client_->get(path, stop_);
        break;
    }
    return interpret_response(request, outcome, context_);
}

// Keystone login (docs/api-s4t.md 2). The token goes straight into the Twin
// API client; the result carries only what may be logged.
ApiResult NetworkWorker::login(const ApiRequest& request) {
    if (!auth_client_ || !credentials_) {
        return local_failure(request, FailureKind::Transport, "Login is not configured");
    }
    HttpOutcome outcome = auth_client_->post(request_path(request, context_.protocol),
                                             serialize_keystone_login(*credentials_), stop_);
    ApiResult result = interpret_response(request, outcome, context_);
    if (outcome && outcome->subject_token) {
        if (std::holds_alternative<LoginResult>(result.outcome)) {
            client_->set_token(*outcome->subject_token);
        }
        std::fill(outcome->subject_token->begin(), outcome->subject_token->end(), '\0');
    }
    return result;
}

} // namespace btxr
