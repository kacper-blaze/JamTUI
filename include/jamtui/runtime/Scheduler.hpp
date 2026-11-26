#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <utility>

#include <boost/asio.hpp>

#include "jamtui/core/ports.hpp"

namespace jamtui {

// Boost.Asio based runtime:
//  * every(): a steady_timer on its own thread (playback position, end-of-track check,
//    UI refresh) - independent from the FTXUI render loop and from slow network calls;
//  * submit(): a small thread_pool for blocking work (search, download, prefetch).
// Keeping the two apart means a slow download can never delay the 250 ms tick.
class Scheduler final : public TaskRunner {
public:
    using Tick = std::function<void()>;

    explicit Scheduler(unsigned workerThreads = 2);
    ~Scheduler() override;
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // Starts the periodic timer (call once).
    void every(std::chrono::milliseconds period, Tick tick);

    // Runs `job` on the worker pool. The callable is perfectly forwarded (moved if it is an rvalue).
    template <class F>
    void submit(F&& job) {
        boost::asio::post(pool_, std::forward<F>(job));
    }

    // TaskRunner port (used by AppController): same pool, type-erased callable.
    void post(std::function<void()> job) override { submit(std::move(job)); }

    // Idempotent; also called by the destructor.
    void stop();

private:
    void arm();

    boost::asio::io_context timerContext_;
    boost::asio::steady_timer timer_;
    boost::asio::thread_pool pool_;
    std::chrono::milliseconds period_{250};
    Tick tick_;
    std::atomic<bool> stopped_{false};
    std::jthread timerThread_;  // declared last: joined first on destruction
};

}  // namespace jamtui
