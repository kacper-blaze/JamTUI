#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <utility>

namespace jamtui {

enum class ErrorCode {
    Network,
    Http,
    Parse,
    EmptyAudioUrl,
    Decode,
    AudioDevice,
    InvalidArgument,
};

[[nodiscard]] constexpr std::string_view toString(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Network: return "network";
        case ErrorCode::Http: return "http";
        case ErrorCode::Parse: return "parse";
        case ErrorCode::EmptyAudioUrl: return "empty-audio-url";
        case ErrorCode::Decode: return "decode";
        case ErrorCode::AudioDevice: return "audio-device";
        case ErrorCode::InvalidArgument: return "invalid-argument";
    }
    return "unknown";
}

struct AppError {
    ErrorCode code;
    std::string message;
};

// Every fallible operation in the network/audio layers returns Result<T>
// instead of throwing (std::expected, C++23). The message ends up in the TUI status bar.
template <class T>
using Result = std::expected<T, AppError>;

[[nodiscard]] inline std::string describe(const AppError& error) {
    return std::string{toString(error.code)} + ": " + error.message;
}

[[nodiscard]] inline std::unexpected<AppError> fail(ErrorCode code, std::string message) {
    return std::unexpected<AppError>{AppError{code, std::move(message)}};
}

}  // namespace jamtui
