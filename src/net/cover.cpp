// Album covers: download (cpr) + decode (stb_image) + shrink to a thumbnail.

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO  // decode from memory only, no files
#include "stb_image.h"

#include <cstddef>
#include <memory>
#include <utility>

#include "jamtui/net/http.hpp"

namespace jamtui::net {

namespace {
constexpr int kThumbnailSize = 48;  // the UI shrinks it further to fit its box
constexpr std::size_t kMaxImageBytes = 4u * 1024u * 1024u;
}  // namespace

Result<CoverImage> downloadCover(const Track& track) {
    if (track.cover_url.empty()) return fail(ErrorCode::InvalidArgument, "track has no cover");

    auto body = httpGetBinary(track.cover_url);
    if (!body) return std::unexpected{std::move(body.error())};
    if (body->empty() || body->size() > kMaxImageBytes) return fail(ErrorCode::Decode, "bad cover size");

    int width = 0;
    int height = 0;
    int channels = 0;
    // RAII for the C buffer stb_image returns.
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{
        stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(body->data()), static_cast<int>(body->size()), &width,
                              &height, &channels, 3),
        &stbi_image_free};
    if (!pixels) return fail(ErrorCode::Decode, stbi_failure_reason());

    Image full{width, height, std::vector<std::uint8_t>(pixels.get(), pixels.get() + static_cast<std::size_t>(width) *
                                                                                      static_cast<std::size_t>(height) * 3)};
    return std::make_shared<const Image>(resizeImage(full, kThumbnailSize, kThumbnailSize));
}

}  // namespace jamtui::net
