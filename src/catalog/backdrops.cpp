// ProsperoStore - Backdrop cache: the pictures apps ship, checked against the signed catalog.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
#include "catalog/backdrops.hpp"
#include "core/save_file.hpp"
#include "core/webp.hpp"

namespace store::catalog
{
namespace
{
constexpr std::size_t kLimit = 8u << 20;
}
std::string Backdrops::key(const Entry &entry)
{
    return record_id(entry.id) && api_url(entry.backdrop) && entry.backdrop_hash.size() == 64
               ? entry.backdrop_hash
               : std::string{};
}
bool Backdrops::cached(const Entry &entry, hui::Image &out) const
{
    const auto name = key(entry);
    std::string encoded;
    // The copy on disk is checked again: a file that was changed there is not the listed picture.
    return !root_.empty() && !name.empty() &&
           hui::save::read_file(root_ + "/" + name, &encoded, kLimit) && sha256(encoded) == name &&
           hui::decode_webp(encoded, out);
}
bool Backdrops::store(const Entry &entry, std::string_view encoded, hui::Image &out) const
{
    const auto name = key(entry);
    if (name.empty() || encoded.size() > kLimit || sha256(encoded) != name ||
        !hui::decode_webp(encoded, out))
        return false;
    // An unavailable cache must not hide a successfully decoded picture.
    if (!root_.empty() && hui::save::ensure_directory(root_))
        (void)hui::save::write_atomic(root_ + "/" + name, encoded);
    return true;
}
bool Backdrops::has(const Entry &entry) const
{
    const auto name = key(entry);
    std::string unused;
    // Its size is enough to know: a file that is not the picture fails cached() and is replaced.
    return !root_.empty() && !name.empty() &&
           hui::save::read_file(root_ + "/" + name, &unused, kLimit) && !unused.empty();
}
bool Backdrops::keep(const Entry &entry, std::string_view encoded) const
{
    const auto name = key(entry);
    return !root_.empty() && !name.empty() && encoded.size() <= kLimit && sha256(encoded) == name &&
           hui::save::ensure_directory(root_) &&
           hui::save::write_atomic(root_ + "/" + name, encoded).empty();
}
} // namespace store::catalog
