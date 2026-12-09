#pragma once

// Network worker thread (spec 15.3-15.4). Owns the HTTP clients, takes
// requests from a bounded queue, and publishes immutable, identity-tagged
// results for the main loop to apply. For S4T it also performs the Keystone
// login and keeps the token and the credentials: neither ever leaves this
// thread (D-107).

#include "network/api_protocol.hpp"
#include "network/s4t_schema.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace btxr {

class HttpClient;

class NetworkWorker {
public:
    static constexpr std::size_t kQueueCapacity = 16;

    // `auth_client` and `credentials` are for S4T logins; btxr passes neither.
    NetworkWorker(std::unique_ptr<HttpClient> client, std::unique_ptr<HttpClient> auth_client,
                  ProtocolContext context, std::optional<KeystoneCredentials> credentials);
    // Cancels the request in progress and joins the thread.
    ~NetworkWorker();
    NetworkWorker(const NetworkWorker&) = delete;
    NetworkWorker& operator=(const NetworkWorker&) = delete;

    // Returns false (and counts a rejection) if the queue is full.
    bool submit(ApiRequest request);

    // Results completed since the last call, in completion order.
    std::vector<ApiResult> take_results();

    std::uint64_t rejected_count() const { return rejected_.load(); }

private:
    void run();
    ApiResult perform(const ApiRequest& request);
    ApiResult login(const ApiRequest& request);

    std::unique_ptr<HttpClient> client_;
    std::unique_ptr<HttpClient> auth_client_;
    const ProtocolContext context_;
    std::optional<KeystoneCredentials> credentials_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<ApiRequest> queue_;
    std::vector<ApiResult> results_;
    std::atomic<bool> stop_{false};
    std::atomic<std::uint64_t> rejected_{0};
    std::thread thread_; // Last: started after every other member exists.
};

} // namespace btxr
