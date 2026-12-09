#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "jamtui/core/error.hpp"
#include "jamtui/core/provider.hpp"
#include "jamtui/core/track.hpp"

namespace jamtui::net {

using Query = std::vector<std::pair<std::string, std::string>>;

// Blocking GET (cpr/libcurl). Network and HTTP-status problems come back as AppError.
// Error messages never contain the URL, so an API key cannot leak into the status bar or a screenshot.
[[nodiscard]] Result<std::string> httpGet(std::string_view url, const Query& query = {});

// Downloads the whole MP3 into RAM (no temporary files).
[[nodiscard]] Result<AudioBytes> downloadAudio(const Track& track);

// Downloads the track's album cover (JPEG/PNG), decodes it and shrinks it to a small thumbnail
// (the terminal shows it in about 16x16 "pixels"). Implemented in cover.cpp (stb_image).
[[nodiscard]] Result<CoverImage> downloadCover(const Track& track);

// Raw GET for binary files (images). Same timeouts as httpGet.
[[nodiscard]] Result<std::string> httpGetBinary(std::string_view url);

}  // namespace jamtui::net
