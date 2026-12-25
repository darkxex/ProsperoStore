// ProsperoStore - Bounded WebP decode for the catalog's pictures.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/webp.hpp"
#include "src/webp/decode.h"
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>
namespace hui
{
bool decode_webp(std::string_view encoded, Image &out)
{
    constexpr std::size_t kMaxEncoded = 8u << 20;
    constexpr int kMaxSide = 2048;
    constexpr std::size_t kMaxPixels = 4u << 20; // 16 MiB as RGBA
    if (encoded.size() < 12 || encoded.size() > kMaxEncoded)
        return false;
    const auto *bytes = reinterpret_cast<const std::uint8_t *>(encoded.data());
    // The container first: "RIFF", a size, then "WEBP".
    if (encoded.substr(0, 4) != "RIFF" || encoded.substr(8, 4) != "WEBP")
        return false;
    // The library starts its own tables on first use: one decoder at a time.
    static std::mutex decoder_mutex;
    std::lock_guard lock(decoder_mutex);
    int width = 0, height = 0;
    if (!WebPGetInfo(bytes, encoded.size(), &width, &height) || width <= 0 || height <= 0 ||
        width > kMaxSide || height > kMaxSide ||
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) > kMaxPixels)
        return false;
    const std::size_t stride = static_cast<std::size_t>(width) * 4;
    std::vector<std::uint8_t> pixels(stride * static_cast<std::size_t>(height));
    if (!WebPDecodeRGBAInto(bytes, encoded.size(), pixels.data(), pixels.size(),
                            static_cast<int>(stride)))
        return false;
    Image next;
    next.width = width;
    next.height = height;
    next.rgba = std::move(pixels);
    out = std::move(next);
    return true;
}
} // namespace hui
