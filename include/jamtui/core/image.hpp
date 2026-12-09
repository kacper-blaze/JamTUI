#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace jamtui {

// A small RGB picture (album cover). Decoding (JPEG/PNG) happens in the net layer;
// core only stores and resizes pixels, so it stays free of image libraries.
struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgb;  // width * height * 3 bytes, row by row

    [[nodiscard]] bool empty() const noexcept { return width <= 0 || height <= 0; }
    [[nodiscard]] std::array<std::uint8_t, 3> pixel(int x, int y) const noexcept {
        const auto i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3;
        return {rgb[i], rgb[i + 1], rgb[i + 2]};
    }
};

// Shared between the download job, the controller and every UI frame.
using CoverImage = std::shared_ptr<const Image>;

// Box filter: each target pixel is the average of the source pixels it covers
// (and a copy of the nearest one when enlarging). An empty source gives an empty image.
[[nodiscard]] Image resizeImage(const Image& source, int width, int height);

}  // namespace jamtui
