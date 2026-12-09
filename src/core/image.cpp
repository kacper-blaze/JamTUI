#include "jamtui/core/image.hpp"

#include <algorithm>
#include <cstddef>

namespace jamtui {

Image resizeImage(const Image& source, int width, int height) {
    if (source.empty() || width <= 0 || height <= 0 ||
        source.rgb.size() < static_cast<std::size_t>(source.width) * static_cast<std::size_t>(source.height) * 3) {
        return {};
    }

    Image out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3)};
    for (int y = 0; y < height; ++y) {
        // Source rows [y0, y1) map onto target row y; at least one row when enlarging.
        const int y0 = y * source.height / height;
        const int y1 = std::max(y0 + 1, (y + 1) * source.height / height);
        for (int x = 0; x < width; ++x) {
            const int x0 = x * source.width / width;
            const int x1 = std::max(x0 + 1, (x + 1) * source.width / width);

            std::array<unsigned, 3> sum{};
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    const auto p = source.pixel(sx, sy);
                    for (std::size_t c = 0; c < 3; ++c) sum[c] += p[c];
                }
            }
            const auto count = static_cast<unsigned>((y1 - y0) * (x1 - x0));
            const auto i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3;
            for (std::size_t c = 0; c < 3; ++c) out.rgb[i + c] = static_cast<std::uint8_t>((sum[c] + count / 2) / count);
        }
    }
    return out;
}

}  // namespace jamtui
