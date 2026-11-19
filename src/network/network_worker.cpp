#include "network/network_worker.hpp"

#include "network/http_client.hpp"

#include <chrono>
#include <utility>

namespace btxr {

NetworkWorker::NetworkWorker(std::unique_ptr<HttpClient> client)
    : client_(std::move(client)), thread_([this] { run(); }) {}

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
        const HttpOutcome outcome = request.method() == HttpMethod::Post
                                        ? client_->post(request.path(), request.body(), stop_)
                                        : client_->get(request.path(), stop_);
        ApiResult result = interpret_response(request, outcome);
        result.latency_ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::lock_guard lock(mutex_);
        results_.push_back(std::move(result));
    }
}

} // namespace btxr
