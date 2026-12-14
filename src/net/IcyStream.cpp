#include "jamtui/net/IcyStream.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include <cpr/cpr.h>

#include "jamtui/core/icy.hpp"
#include "jamtui/net/http.hpp"

namespace jamtui::net {

namespace {

constexpr std::size_t kMaxBuffered = 512u * 1024u;  // ~30 s of 128 kbps MP3
constexpr std::chrono::seconds kOpenTimeout{15};
constexpr std::int32_t kConnectTimeoutMs = 10'000;

// Counts the running download threads, for waitForStreams().
std::mutex g_threadsMutex;
std::condition_variable g_threadsDone;
int g_threads = 0;

std::string lowercase(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

}  // namespace

struct IcyStream::Shared {
    std::string url;

    mutable std::mutex mutex;
    std::condition_variable changed;  // new data, free space, answer, end or close
    std::deque<std::uint8_t> buffer;
    std::string title;
    bool answered = false;  // the server sent the first body bytes (or we gave up)
    bool ended = false;
    bool closed = false;
    std::optional<AppError> error;

    // Only touched by the download thread.
    long status = 0;
    std::size_t metaInterval = 0;
    std::optional<IcyDemuxer> demuxer;
    std::vector<std::uint8_t> audio;

    bool onHeader(const std::string& line) {
        if (line.starts_with("HTTP/") || line.starts_with("ICY ")) {  // a new response (e.g. after a redirect)
            const auto space = line.find(' ');
            status = 0;
            if (space != std::string::npos) std::from_chars(line.data() + space + 1, line.data() + line.size(), status);
            metaInterval = 0;
        } else if (const auto colon = line.find(':'); colon != std::string::npos) {
            if (lowercase(line.substr(0, colon)) == "icy-metaint") {
                auto value = line.substr(colon + 1);
                value.erase(0, value.find_first_not_of(' '));
                std::from_chars(value.data(), value.data() + value.size(), metaInterval);
            }
        }
        std::scoped_lock lock{mutex};
        return !closed;
    }

    bool onBody(const std::string& data) {
        if (!demuxer) {
            if (status != 200) {
                finish(AppError{ErrorCode::Http, "radio: HTTP " + std::to_string(status)});
                return false;
            }
            demuxer.emplace(metaInterval);
        }
        audio.clear();
        auto newTitle = demuxer->feed({reinterpret_cast<const std::uint8_t*>(data.data()), data.size()}, audio);

        std::unique_lock lock{mutex};
        // Bounded queue: wait for the player to catch up (it reads in real time).
        changed.wait(lock, [&] { return closed || buffer.size() + audio.size() <= kMaxBuffered; });
        if (closed) return false;
        buffer.insert(buffer.end(), audio.begin(), audio.end());
        if (newTitle) title = std::move(*newTitle);
        answered = true;
        lock.unlock();
        changed.notify_all();
        return true;
    }

    void finish(std::optional<AppError> failure) {
        {
            std::scoped_lock lock{mutex};
            if (failure && !error && !closed) error = std::move(failure);
            ended = true;
            answered = true;
        }
        changed.notify_all();
    }

    bool keepGoing() const {
        std::scoped_lock lock{mutex};
        return !closed;
    }

    // The download thread's body: returns when the stream ends, fails or is closed.
    void run() {
        std::optional<cpr::Session> created;
        {
            std::scoped_lock lock{sessionCreationMutex()};
            created.emplace();
        }
        cpr::Session& session = *created;
        session.SetUrl(cpr::Url{url});
        session.SetHeader(cpr::Header{{"Icy-MetaData", "1"}});
        session.SetUserAgent(cpr::UserAgent{"JamTUI/0.3 (university project)"});
        session.SetConnectTimeout(cpr::ConnectTimeout{kConnectTimeoutMs});
        session.SetLowSpeed(cpr::LowSpeed{1, 15});  // no data for 15 s: the station is gone
        session.SetHeaderCallback(cpr::HeaderCallback{[this](std::string line, intptr_t) { return onHeader(line); }});
        session.SetWriteCallback(cpr::WriteCallback{[this](std::string data, intptr_t) { return onBody(data); }});
        // Called by curl about once a second even when no data arrives: lets close() abort a stall.
        session.SetProgressCallback(cpr::ProgressCallback{
            [this](cpr::cpr_off_t, cpr::cpr_off_t, cpr::cpr_off_t, cpr::cpr_off_t, intptr_t) { return keepGoing(); }});

        const cpr::Response response = session.Get();
        std::optional<AppError> failure;
        if (response.error && keepGoing()) {
            failure = AppError{ErrorCode::Network, "radio: " + response.error.message};
        } else if (!demuxer && keepGoing()) {
            failure = AppError{ErrorCode::Http, "radio: HTTP " + std::to_string(response.status_code)};
        }
        finish(std::move(failure));
    }
};

IcyStream::IcyStream(std::shared_ptr<Shared> shared) : shared_(std::move(shared)) {}

IcyStream::~IcyStream() { close(); }

Result<LiveStreamPtr> IcyStream::open(std::string url) {
    auto shared = std::make_shared<Shared>();
    shared->url = std::move(url);

    {
        std::scoped_lock lock{g_threadsMutex};
        ++g_threads;
    }
    std::thread{[shared] {
        shared->run();
        std::scoped_lock lock{g_threadsMutex};
        --g_threads;
        g_threadsDone.notify_all();
    }}.detach();

    auto stream = std::make_shared<IcyStream>(shared);
    std::unique_lock lock{shared->mutex};
    if (!shared->changed.wait_for(lock, kOpenTimeout, [&] { return shared->answered; })) {
        lock.unlock();
        stream->close();
        return fail(ErrorCode::Network, "radio: serwer nie odpowiada");
    }
    if (shared->error) {
        auto error = *shared->error;
        lock.unlock();
        stream->close();
        return std::unexpected{std::move(error)};
    }
    return LiveStreamPtr{std::move(stream)};
}

std::size_t IcyStream::read(std::span<std::uint8_t> out) {
    std::unique_lock lock{shared_->mutex};
    shared_->changed.wait(lock, [&] { return shared_->closed || shared_->ended || !shared_->buffer.empty(); });
    if (shared_->closed) return 0;
    const std::size_t n = std::min(out.size(), shared_->buffer.size());
    std::copy_n(shared_->buffer.begin(), n, out.begin());
    shared_->buffer.erase(shared_->buffer.begin(), shared_->buffer.begin() + static_cast<std::ptrdiff_t>(n));
    lock.unlock();
    shared_->changed.notify_all();  // free space for the download thread
    return n;
}

void IcyStream::close() {
    {
        std::scoped_lock lock{shared_->mutex};
        shared_->closed = true;
    }
    shared_->changed.notify_all();
}

std::string IcyStream::title() const {
    std::scoped_lock lock{shared_->mutex};
    return shared_->title;
}

void waitForStreams(std::chrono::milliseconds timeout) {
    std::unique_lock lock{g_threadsMutex};
    g_threadsDone.wait_for(lock, timeout, [] { return g_threads == 0; });
}

}  // namespace jamtui::net
