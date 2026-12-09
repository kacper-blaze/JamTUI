// miniaudio is a single-header library: exactly one translation unit defines the implementation.
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include "jamtui/audio/AudioPlayer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <utility>

namespace jamtui {

namespace {
constexpr ma_uint32 kChannels = 2;
constexpr ma_uint32 kSampleRate = 44100;

// Ring of the last mono samples for the visualiser. The device asks for ~100 ms at once
// (conservative profile), so it must hold one such chunk plus the window being read.
constexpr std::size_t kRingSize = 16384;  // power of two, ~370 ms

std::chrono::milliseconds framesToMs(std::uint64_t frames) {
    return std::chrono::milliseconds{static_cast<std::int64_t>(frames * 1000u / kSampleRate)};
}
}  // namespace

struct AudioPlayer::Impl {
    // The context (connection to the sound server) lives as long as the player. The device (the
    // actual stream) is opened right before playback and closed on pause/stop: on WSLg a PulseAudio
    // stream that sat idle for a while sometimes did not start again (silence, or a hang).
    ma_context context{};
    ma_device device{};
    bool contextReady = false;
    bool onlyNullBackend = false;  // miniaudio fell back to its silent "Null" backend
    bool deviceReady = false;      // device initialised
    std::atomic<bool> deviceRunning{false};  // also read by recentSamples() on the UI thread
    float volume = 1.0f;
    ma_decoder decoder{};
    AudioBytes data;  // the decoder reads from this memory: must outlive it

    std::atomic<bool> decoderReady{false};
    std::atomic<bool> endReached{false};
    std::atomic<std::uint64_t> framesPlayed{0};
    std::atomic<std::uint64_t> totalFrames{0};

    // Visualiser tap. The callback writes, recentSamples() reads, both without locks: every slot
    // is an atomic float (relaxed is enough, a torn frame of the visualiser is harmless).
    // The callback renders a whole chunk ahead of time, so the reader estimates which part of
    // the latest chunk is audible now from the time elapsed since that callback.
    std::array<std::atomic<float>, kRingSize> ring{};
    std::atomic<std::uint64_t> chunkStart{0};  // total samples written before the latest chunk
    std::atomic<std::uint64_t> chunkEnd{0};    // total samples written so far
    std::atomic<std::int64_t> chunkTimeNs{0};  // steady_clock time of the latest callback

    // Runs on miniaudio's audio thread. No locks, no allocations.
    static void onAudio(ma_device* device, void* output, const void* /*input*/, ma_uint32 frameCount) {
        auto* self = static_cast<Impl*>(device->pUserData);
        auto* out = static_cast<float*>(output);
        ma_uint64 read = 0;

        if (self->decoderReady.load(std::memory_order_acquire)) {
            ma_decoder_read_pcm_frames(&self->decoder, out, frameCount, &read);
            self->framesPlayed.fetch_add(read, std::memory_order_relaxed);
            if (read < frameCount) self->endReached.store(true, std::memory_order_release);
        }
        std::memset(out + read * kChannels, 0, (frameCount - read) * kChannels * sizeof(float));
        self->tap(out, frameCount);
    }

    // Copies the chunk just rendered (mixed to mono) into the visualiser ring. No locks, no allocations.
    void tap(const float* out, ma_uint32 frameCount) {
        const std::uint64_t start = chunkEnd.load(std::memory_order_relaxed);
        for (ma_uint32 f = 0; f < frameCount; ++f) {
            const float mono = 0.5f * (out[f * kChannels] + out[f * kChannels + 1]);
            ring[(start + f) % kRingSize].store(mono, std::memory_order_relaxed);
        }
        chunkStart.store(start, std::memory_order_relaxed);
        chunkTimeNs.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
        chunkEnd.store(start + frameCount, std::memory_order_release);
    }

    bool openDevice() {
        if (deviceReady) return true;
        if (!contextReady) return false;
        ma_device_config config = ma_device_config_init(ma_device_type_playback);
        config.playback.format = ma_format_f32;
        config.playback.channels = kChannels;
        config.sampleRate = kSampleRate;
        // Bigger buffers (about 100 ms instead of 10 ms): a music player does not need low latency,
        // and small buffers crackle and stutter on WSLg, where the sound goes through RDP to Windows.
        config.performanceProfile = ma_performance_profile_conservative;
        config.dataCallback = &Impl::onAudio;
        config.pUserData = this;
        deviceReady = ma_device_init(&context, &config, &device) == MA_SUCCESS;
        if (deviceReady) ma_device_set_master_volume(&device, volume);
        return deviceReady;
    }

    void closeDevice() {
        if (deviceRunning) {
            ma_device_stop(&device);  // blocks until the callback has returned
            deviceRunning = false;
        }
        if (deviceReady) {
            ma_device_uninit(&device);
            deviceReady = false;
        }
    }
};

AudioPlayer::AudioPlayer() : impl_(std::make_unique<Impl>()) {
    impl_->contextReady = ma_context_init(nullptr, 0, nullptr, &impl_->context) == MA_SUCCESS;

    // With no sound server miniaudio silently falls back to the Null backend: it "plays" in
    // real time but discards the samples. Treat that as "no device" so the user gets an error.
    if (impl_->contextReady && impl_->context.backend == ma_backend_null) {
        ma_context_uninit(&impl_->context);
        impl_->contextReady = false;
        impl_->onlyNullBackend = true;
    }
}

AudioPlayer::~AudioPlayer() {
    stop();
    if (impl_->contextReady) ma_context_uninit(&impl_->context);
}

bool AudioPlayer::available() const noexcept { return impl_->contextReady; }

std::string_view AudioPlayer::backendName() const noexcept {
    return impl_->contextReady ? ma_get_backend_name(impl_->context.backend) : "none";
}

void AudioPlayer::stop() {
    impl_->closeDevice();
    if (impl_->decoderReady.exchange(false)) ma_decoder_uninit(&impl_->decoder);
    impl_->data.reset();
    impl_->framesPlayed = 0;
    impl_->totalFrames = 0;
    impl_->endReached = false;
}

Result<void> AudioPlayer::load(AudioBytes bytes) {
    stop();
    if (!bytes || bytes->empty()) return fail(ErrorCode::Decode, "empty audio buffer");

    impl_->data = std::move(bytes);
    const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, kChannels, kSampleRate);
    const ma_result result = ma_decoder_init_memory(impl_->data->data(), impl_->data->size(), &config, &impl_->decoder);
    if (result != MA_SUCCESS) {
        impl_->data.reset();
        return fail(ErrorCode::Decode, ma_result_description(result));
    }

    ma_uint64 length = 0;
    if (ma_decoder_get_length_in_pcm_frames(&impl_->decoder, &length) == MA_SUCCESS) impl_->totalFrames = length;

    impl_->decoderReady.store(true, std::memory_order_release);
    return {};
}

Result<void> AudioPlayer::play() {
    if (impl_->onlyNullBackend) {
        return fail(ErrorCode::AudioDevice,
                    "no sound server found (only miniaudio's silent Null backend). "
                    "On Linux/WSL install libpulse0 and libasound2 (libasound2t64) and check `pactl info`");
    }
    if (!impl_->contextReady) return fail(ErrorCode::AudioDevice, "no audio playback device available");
    if (!impl_->decoderReady.load()) return fail(ErrorCode::Decode, "nothing loaded");
    if (!impl_->openDevice()) return fail(ErrorCode::AudioDevice, "cannot open the audio device");
    if (!impl_->deviceRunning) {
        if (ma_device_start(&impl_->device) != MA_SUCCESS) return fail(ErrorCode::AudioDevice, "cannot start device");
        impl_->deviceRunning = true;
    }
    return {};
}

Result<void> AudioPlayer::pause() {
    impl_->closeDevice();  // the decoder keeps its position; play() opens a fresh stream
    return {};
}

Result<void> AudioPlayer::seek(std::chrono::milliseconds target) {
    if (!impl_->decoderReady.load()) return fail(ErrorCode::Decode, "nothing loaded");

    const bool wasRunning = impl_->deviceRunning;
    if (wasRunning) {
        ma_device_stop(&impl_->device);  // the callback is not running after this returns
        impl_->deviceRunning = false;
    }

    auto frame = static_cast<std::uint64_t>(std::max<std::int64_t>(target.count(), 0)) * kSampleRate / 1000u;
    if (const auto total = impl_->totalFrames.load(); total > 0) frame = std::min(frame, total);

    const ma_result result = ma_decoder_seek_to_pcm_frame(&impl_->decoder, frame);
    if (result == MA_SUCCESS) {
        impl_->framesPlayed = frame;
        impl_->endReached = false;
    }

    if (wasRunning) {
        if (ma_device_start(&impl_->device) != MA_SUCCESS) return fail(ErrorCode::AudioDevice, "cannot start device");
        impl_->deviceRunning = true;
    }
    if (result != MA_SUCCESS) return fail(ErrorCode::Decode, ma_result_description(result));
    return {};
}

void AudioPlayer::setVolume(float volume01) {
    impl_->volume = std::clamp(volume01, 0.0f, 1.0f);
    if (impl_->deviceReady) ma_device_set_master_volume(&impl_->device, impl_->volume);
}

std::chrono::milliseconds AudioPlayer::position() const noexcept { return framesToMs(impl_->framesPlayed.load()); }
std::chrono::milliseconds AudioPlayer::length() const noexcept { return framesToMs(impl_->totalFrames.load()); }
bool AudioPlayer::finished() const noexcept { return impl_->endReached.load(std::memory_order_acquire); }

void AudioPlayer::recentSamples(std::span<float> out) const {
    std::ranges::fill(out, 0.0f);
    if (!impl_->deviceRunning || out.empty()) return;  // paused or stopped: the visualiser goes quiet

    const std::uint64_t end = impl_->chunkEnd.load(std::memory_order_acquire);
    const std::uint64_t start = impl_->chunkStart.load(std::memory_order_relaxed);
    const std::int64_t elapsedNs =
        std::chrono::steady_clock::now().time_since_epoch().count() - impl_->chunkTimeNs.load(std::memory_order_relaxed);

    // The latest chunk is heard over the next period: move through it in real time.
    const auto elapsedSamples = static_cast<std::uint64_t>(std::max<std::int64_t>(elapsedNs, 0)) * kSampleRate / 1'000'000'000u;
    const std::uint64_t now = std::min(end, start + elapsedSamples);
    const std::size_t count = std::min({out.size(), static_cast<std::size_t>(now), kRingSize / 2});
    const std::size_t offset = out.size() - count;  // too little history: leading zeros
    for (std::size_t i = 0; i < count; ++i) {
        out[offset + i] = impl_->ring[(now - count + i) % kRingSize].load(std::memory_order_relaxed);
    }
}

}  // namespace jamtui
