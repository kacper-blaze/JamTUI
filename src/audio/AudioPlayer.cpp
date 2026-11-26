// miniaudio is a single-header library: exactly one translation unit defines the implementation.
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include "jamtui/audio/AudioPlayer.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <utility>

namespace jamtui {

namespace {
constexpr ma_uint32 kChannels = 2;
constexpr ma_uint32 kSampleRate = 44100;

std::chrono::milliseconds framesToMs(std::uint64_t frames) {
    return std::chrono::milliseconds{static_cast<std::int64_t>(frames * 1000u / kSampleRate)};
}
}  // namespace

struct AudioPlayer::Impl {
    ma_device device{};
    ma_decoder decoder{};
    bool deviceReady = false;
    bool onlyNullBackend = false;  // miniaudio fell back to its silent "Null" backend
    bool deviceRunning = false;
    AudioBytes data;  // the decoder reads from this memory: must outlive it

    std::atomic<bool> decoderReady{false};
    std::atomic<bool> endReached{false};
    std::atomic<std::uint64_t> framesPlayed{0};
    std::atomic<std::uint64_t> totalFrames{0};

    // Runs on miniaudio's audio thread. No locks, no allocations.
    static void onAudio(ma_device* device, void* output, const void* /*input*/, ma_uint32 frameCount) {
        auto* self = static_cast<Impl*>(device->pUserData);
        auto* out = static_cast<float*>(output);
        ma_uint64 read = 0;

        // ma_device_init() pulls a first chunk of audio before it returns, i.e. before any
        // decoder exists, hence the readiness flag.
        if (self->decoderReady.load(std::memory_order_acquire)) {
            ma_decoder_read_pcm_frames(&self->decoder, out, frameCount, &read);
            self->framesPlayed.fetch_add(read, std::memory_order_relaxed);
            if (read < frameCount) self->endReached.store(true, std::memory_order_release);
        }
        std::memset(out + read * kChannels, 0, (frameCount - read) * kChannels * sizeof(float));
    }
};

AudioPlayer::AudioPlayer() : impl_(std::make_unique<Impl>()) {
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = kChannels;
    config.sampleRate = kSampleRate;
    config.dataCallback = &Impl::onAudio;
    config.pUserData = impl_.get();
    impl_->deviceReady = ma_device_init(nullptr, &config, &impl_->device) == MA_SUCCESS;

    // With no sound server miniaudio silently falls back to the Null backend: it "plays" in
    // real time but discards the samples. Treat that as "no device" so the user gets an error.
    if (impl_->deviceReady && impl_->device.pContext->backend == ma_backend_null) {
        ma_device_uninit(&impl_->device);
        impl_->deviceReady = false;
        impl_->onlyNullBackend = true;
    }
}

AudioPlayer::~AudioPlayer() {
    stop();
    if (impl_->deviceReady) ma_device_uninit(&impl_->device);
}

bool AudioPlayer::available() const noexcept { return impl_->deviceReady; }

std::string_view AudioPlayer::backendName() const noexcept {
    return impl_->deviceReady ? ma_get_backend_name(impl_->device.pContext->backend) : "none";
}

void AudioPlayer::stop() {
    if (impl_->deviceRunning) {
        ma_device_stop(&impl_->device);  // blocks until the callback has returned
        impl_->deviceRunning = false;
    }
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
    if (!impl_->deviceReady) return fail(ErrorCode::AudioDevice, "no audio playback device available");
    if (!impl_->decoderReady.load()) return fail(ErrorCode::Decode, "nothing loaded");
    if (!impl_->deviceRunning) {
        if (ma_device_start(&impl_->device) != MA_SUCCESS) return fail(ErrorCode::AudioDevice, "cannot start device");
        impl_->deviceRunning = true;
    }
    return {};
}

Result<void> AudioPlayer::pause() {
    if (impl_->deviceRunning) {
        ma_device_stop(&impl_->device);
        impl_->deviceRunning = false;
    }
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
    if (impl_->deviceReady) ma_device_set_master_volume(&impl_->device, std::clamp(volume01, 0.0f, 1.0f));
}

std::chrono::milliseconds AudioPlayer::position() const noexcept { return framesToMs(impl_->framesPlayed.load()); }
std::chrono::milliseconds AudioPlayer::length() const noexcept { return framesToMs(impl_->totalFrames.load()); }
bool AudioPlayer::finished() const noexcept { return impl_->endReached.load(std::memory_order_acquire); }

}  // namespace jamtui
