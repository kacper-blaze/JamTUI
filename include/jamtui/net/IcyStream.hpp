#pragma once

#include <chrono>
#include <memory>
#include <span>
#include <string>

#include "jamtui/core/error.hpp"
#include "jamtui/core/ports.hpp"

namespace jamtui::net {

// An internet radio stream (SHOUTcast/Icecast over HTTP) as a LiveStream.
//
// A background thread downloads the endless HTTP response (cpr write callback), strips the
// ICY metadata blocks out of it (IcyDemuxer) and queues the MP3 bytes; the audio player's
// decoder thread takes them with read(). The queue is bounded, so a stalled reader makes the
// download wait instead of eating memory.
//
// The download thread owns its state through a shared_ptr and is detached: closing a stream
// never blocks the caller (the UI) while curl notices the abort. waitForStreams() lets main()
// wait for those threads before the program exits.
class IcyStream final : public LiveStream {
public:
    // Connects and waits until the server answered (or failed / timed out).
    [[nodiscard]] static Result<LiveStreamPtr> open(std::string url);

    ~IcyStream() override;
    IcyStream(const IcyStream&) = delete;
    IcyStream& operator=(const IcyStream&) = delete;

    std::size_t read(std::span<std::uint8_t> out) override;
    void close() override;
    [[nodiscard]] std::string title() const override;

    struct Shared;  // state shared with the download thread (defined in the .cpp)
    explicit IcyStream(std::shared_ptr<Shared> shared);

private:
    std::shared_ptr<Shared> shared_;
};

// Blocks until every download thread has finished, at most `timeout`. Call before exiting.
void waitForStreams(std::chrono::milliseconds timeout);

}  // namespace jamtui::net
