// ProsperoStore - Backdrop cache: the pictures apps ship, checked against the signed catalog.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "catalog/catalog.hpp"
#include "core/image.hpp"

namespace store::catalog
{
// An app's own picture (a WebP of at most 1920 x 1080) is untrusted data twice over: it is only
// accepted when its SHA-256 is the one the signed catalog lists, and only then decoded. Callers
// run on a worker.
class Backdrops
{
  public:
    explicit Backdrops(std::string root) : root_(std::move(root))
    {
    }
    // The file's name in the cache (its hash), empty when the entry lists no usable picture.
    static std::string key(const Entry &entry);
    bool cached(const Entry &entry, hui::Image &out) const;
    // Checks, decodes and keeps a downloaded file. False: it is not the listed picture.
    bool store(const Entry &entry, std::string_view encoded, hui::Image &out) const;
    // A file for the picture is in the cache (not read or checked: cached() does that).
    bool has(const Entry &entry) const;
    // Checks and keeps a downloaded file without decoding it, to have it ready for later. False:
    // it is not the listed picture, or the cache is unavailable.
    bool keep(const Entry &entry, std::string_view encoded) const;

  private:
    std::string root_;
};
} // namespace store::catalog
