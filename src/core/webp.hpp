// ProsperoStore - Bounded WebP decode for the catalog's pictures.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/image.hpp"
#include <string_view>
namespace hui
{
// At most 8 MiB encoded and 2048 pixels per side; the picture's own decoded size is the only
// large allocation (RGBA, at most 16 MiB). Decode on a worker. The output is unchanged on
// failure. An animated or damaged file is refused.
bool decode_webp(std::string_view encoded, Image &out);
} // namespace hui
