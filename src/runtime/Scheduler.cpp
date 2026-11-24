#include "jamtui/runtime/Scheduler.hpp"

namespace jamtui {

Scheduler::Scheduler(unsigned workerThreads) : timer_(timerContext_), pool_(workerThreads == 0 ? 1 : workerThreads) {}

Scheduler::~Scheduler() { stop(); }

void Scheduler::every(std::chrono::milliseconds period, Tick tick) {
    if (timerThread_.joinable()) return;  // already running
    period_ = period;
    tick_ = std::move(tick);
    arm();  // queue the first wait before run(), otherwise run() would return immediately
    timerThread_ = std::jthread([this] { timerContext_.run(); });
}

void Scheduler::arm() {
    timer_.expires_after(period_);
    timer_.async_wait([this](const boost::system::error_code& error) {
        if (error) return;  // cancelled / shutting down
        tick_();
        arm();
    });
}

void Scheduler::stop() {
    if (stopped_.exchange(true)) return;
    timerContext_.stop();
    if (timerThread_.joinable()) timerThread_.join();
    pool_.stop();
    pool_.join();
}

}  // namespace jamtui
