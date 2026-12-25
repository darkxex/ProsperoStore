// ProsperoStore - Strict bounded JSON, signed manifests and download policy.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/catalog.hpp"
#include <array>
#include "third_party/monocypher/monocypher-ed25519.h"
#include "third_party/picosha2/picosha2.h"
#include "third_party/yyjson/yyjson.h"

#include <algorithm>
#include <charconv>
#include <memory>
#include <set>

namespace store::catalog
{
namespace
{
bool unique_members(yyjson_val *value, unsigned depth = 0)
{
    if (depth > 32)
        return false;
    if (yyjson_is_obj(value))
    {
        std::set<std::string_view> keys;
        std::size_t index = 0, count = 0;
        yyjson_val *key = nullptr, *child = nullptr;
        yyjson_obj_foreach(value, index, count, key, child)
        {
            if (!keys.insert({yyjson_get_str(key), yyjson_get_len(key)}).second ||
                !unique_members(child, depth + 1))
                return false;
        }
    }
    else if (yyjson_is_arr(value))
    {
        std::size_t index = 0, count = 0;
        yyjson_val *child = nullptr;
        yyjson_arr_foreach(value, index, count,
                           child) if (!unique_members(child, depth + 1)) return false;
    }
    return true;
}

struct Json
{
    std::vector<char> pool;
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc{nullptr, yyjson_doc_free};
    yyjson_val *read(std::string_view body, std::size_t limit, unsigned expected_schema = 3)
    {
        if (body.empty() || body.size() > limit)
            return nullptr;
        pool.resize(yyjson_read_max_memory_usage(body.size(), 0));
        yyjson_alc allocator{};
        if (!yyjson_alc_pool_init(&allocator, pool.data(), pool.size()))
            return nullptr;
        doc.reset(
            yyjson_read_opts(const_cast<char *>(body.data()), body.size(), 0, &allocator, nullptr));
        if (!doc)
            return nullptr;
        auto *root = yyjson_doc_get_root(doc.get());
        auto *schema = yyjson_obj_get(root, "schema");
        return yyjson_is_obj(root) &&
                       (expected_schema == 0 ||
                        (yyjson_is_uint(schema) && yyjson_get_uint(schema) == expected_schema)) &&
                       unique_members(root)
                   ? root
                   : nullptr;
    }
};

bool field(yyjson_val *object, const char *key, std::string &out, std::size_t limit,
           bool required = false)
{
    auto *value = yyjson_obj_get(object, key);
    if (!value || yyjson_is_null(value))
    {
        out.clear();
        return !required;
    }
    if (!yyjson_is_str(value) || yyjson_get_len(value) > limit)
        return false;
    out.assign(yyjson_get_str(value), yyjson_get_len(value));
    return out.find('\0') == std::string::npos && (!required || !out.empty());
}

// One of the values this version knows, or nothing: a word from a newer catalog is not an error.
std::string known_word(yyjson_val *object, const char *key,
                       std::initializer_list<std::string_view> words)
{
    auto *value = yyjson_obj_get(object, key);
    if (!value || !yyjson_is_str(value))
        return {};
    const std::string_view word{yyjson_get_str(value), yyjson_get_len(value)};
    for (const auto known : words)
        if (word == known)
            return std::string{word};
    return {};
}

std::uint32_t small_count(yyjson_val *object, const char *key)
{
    auto *value = yyjson_obj_get(object, key);
    return value && yyjson_is_uint(value) && yyjson_get_uint(value) <= 1000
               ? static_cast<std::uint32_t>(yyjson_get_uint(value))
               : 0;
}

// An address a code may carry: HTTPS, a host, printable characters only.
bool link_url(std::string_view url)
{
    if (!url.starts_with("https://") || url.size() < 12 || url.size() > 512)
        return false;
    if (std::any_of(url.begin(), url.end(), [](unsigned char c)
                    { return c <= 32 || c >= 127 || c == '\\' || c == '"' || c == '<'; }))
        return false;
    const auto end = url.find('/', 8);
    const auto name = url.substr(8, end == std::string_view::npos ? end : end - 8);
    return name.find('.') != std::string_view::npos && name.find('@') == std::string_view::npos;
}

bool read_entry(yyjson_val *value, Entry &entry, bool detail)
{
    if (!yyjson_is_obj(value) || !field(value, "titleid", entry.id, 9, true) ||
        !title_id(entry.id) || !field(value, "id", entry.titleid, 49) ||
        !field(value, "name", entry.name, 256, true) ||
        !field(value, "author", entry.author, 256) || !field(value, "kind", entry.kind, 32, true) ||
        !field(value, "status", entry.status, 32, true) ||
        !field(value, "version", entry.version, 128) ||
        !field(value, "content_version", entry.content_version, 10) ||
        !field(value, "format", entry.format, 16) || !field(value, "icon_small", entry.icon, 512) ||
        !field(value, "icon_hash", entry.icon_hash, 64) ||
        !field(value, "icon", entry.large_icon, 512) ||
        !field(value, "released", entry.released, 40) ||
        !field(value, "updated", entry.updated, 40) || !field(value, "added", entry.added, 40))
        return false;
    if (entry.status != "available" && entry.status != "coming_soon")
        return false;
    // The id of an older catalog is the title ID. With an id of its own, the entry is addressed
    // by it and the console knows it by the title ID.
    if (entry.titleid.empty() || entry.titleid == entry.id)
        entry.titleid.clear();
    else
    {
        if (!record_id(entry.titleid) || entry.titleid.compare(0, 9, entry.id) != 0)
            return false;
        std::swap(entry.id, entry.titleid);
    }
    if (auto *others = yyjson_obj_get(value, "conflicts_with"); others && yyjson_is_arr(others))
    {
        std::size_t at = 0, total = 0;
        yyjson_val *other = nullptr;
        yyjson_arr_foreach(others, at, total, other)
        {
            if (entry.conflicts.size() < 8 && yyjson_is_str(other) &&
                record_id(std::string_view(yyjson_get_str(other), yyjson_get_len(other))))
                entry.conflicts.emplace_back(yyjson_get_str(other), yyjson_get_len(other));
        }
    }
    // Optional; anything but a true boolean means the app may go to any location.
    if (auto *internal = yyjson_obj_get(value, "internalOnly");
        internal && yyjson_is_bool(internal))
        entry.internal_only = yyjson_get_bool(internal);
    if (!entry.icon.empty() && !api_url(entry.icon))
        return false;
    if (!entry.large_icon.empty() && !api_url(entry.large_icon))
        return false;
    if (!entry.content_version.empty() &&
        (entry.content_version = canonical_version(entry.content_version)).empty())
        return false;
    auto *size = yyjson_obj_get(value, "size");
    if (size && !yyjson_is_null(size))
    {
        if (!yyjson_is_uint(size))
            return false;
        entry.size = yyjson_get_uint(size);
    }
    // Optional, and only in the index. Anything this version does not understand is left out: it is
    // never a reason to refuse the app.
    entry.owner.clear();
    if (auto *owner = yyjson_obj_get(value, "owner");
        owner && yyjson_is_str(owner) && yyjson_get_len(owner) <= 64)
    {
        const std::string_view name(yyjson_get_str(owner), yyjson_get_len(owner));
        const auto account_char = [](unsigned char c)
        {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '-' || c == '_' || c == '.';
        };
        if (std::all_of(name.begin(), name.end(), account_char))
            entry.owner = std::string(name);
    }
    // Optional, like the owner: a value this version does not understand leaves it out, never a
    // reason to refuse the app.
    entry.backdrop.clear();
    entry.backdrop_hash.clear();
    if (auto *picture = yyjson_obj_get(value, "backdrop"),
        *digest = yyjson_obj_get(value, "backdrop_hash");
        picture && digest && yyjson_is_str(picture) && yyjson_is_str(digest) &&
        yyjson_get_len(picture) <= 512 && yyjson_get_len(digest) == 64)
    {
        std::string link(yyjson_get_str(picture), yyjson_get_len(picture));
        std::string hash(yyjson_get_str(digest), yyjson_get_len(digest));
        std::array<std::uint8_t, 32> bytes{};
        if (api_url(link) && hex_bytes(hash, bytes))
        {
            entry.backdrop = std::move(link);
            entry.backdrop_hash = std::move(hash);
        }
    }
    entry.downloads.reset();
    if (auto *downloads = yyjson_obj_get(value, "downloads");
        downloads && yyjson_is_uint(downloads) && yyjson_get_uint(downloads) <= 1000000000000ull)
        entry.downloads = yyjson_get_uint(downloads);
    entry.sandbox = known_word(value, "sandbox", {"stays", "leaves", "unclear"});
    entry.category =
        known_word(value, "category",
                   {"store", "console-ports", "pc-ports", "homebrew-games", "emulators",
                    "streaming", "video", "music", "ai", "utilities", "tools", "showcases"});
    // The index carries the short description too, which the search reads. A shape or a length
    // this version does not expect leaves it empty, never a reason to refuse the app.
    entry.description.clear();
    if (auto *text = yyjson_obj_get(value, "description");
        text && yyjson_is_str(text) && yyjson_get_len(text) <= 2048)
        entry.description.assign(yyjson_get_str(text), yyjson_get_len(text));
    if (!detail)
        return true;
    // The safety facts are advice shown beside the app; a shape this version doesn't know is
    // ignored, never a reason to refuse the app's details.
    if (auto *safety = yyjson_obj_get(value, "safety"); safety && yyjson_is_obj(safety))
    {
        entry.sandbox = known_word(safety, "sandbox", {"stays", "leaves", "unclear"});
        entry.build = known_word(safety, "build", {"attested", "workflow", "developer"});
        entry.helpers = small_count(safety, "helpers");
        entry.helpers_unapproved = small_count(safety, "helpers_unapproved");
    }
    if (!field(value, "description", entry.description, 32768) ||
        !field(value, "license", entry.license, 256) ||
        !field(value, "source_repo", entry.source, 1024) ||
        !field(value, "page", entry.page, 512) ||
        !field(value, "artifact_url", entry.artifact, 4096, entry.status == "available") ||
        !field(value, "sha256", entry.digest, 64, entry.status == "available") ||
        !field(value, "release_notes", entry.release_notes, 32768))
        return false;
    // Advice for the developer's page; an address this version can't use is left out.
    for (const auto &[key, into] :
         {std::pair<const char *, std::string *>{"author_url", &entry.author_url},
          {"donate_url", &entry.donate_url}})
    {
        std::string address;
        if (auto *member = yyjson_obj_get(value, key); member && yyjson_is_str(member))
            address.assign(yyjson_get_str(member), yyjson_get_len(member));
        if (address.size() <= 512 && link_url(address))
            *into = std::move(address);
    }
    std::array<std::uint8_t, 32> digest{};
    return entry.status != "available" || hex_bytes(entry.digest, digest);
}

std::string_view host(std::string_view url)
{
    if (!url.starts_with("https://") || url.size() > 4096 ||
        std::any_of(url.begin(), url.end(),
                    [](unsigned char c) { return c <= 32 || c >= 127 || c == '\\'; }))
        return {};
    const auto slash = url.find('/', 8);
    if (slash == std::string_view::npos)
        return {};
    return url.substr(8, slash - 8);
}
} // namespace

std::string developer_link(const Entry &entry, bool &support)
{
    support = !entry.donate_url.empty() && link_url(entry.donate_url);
    if (support)
        return entry.donate_url;
    if (!entry.author_url.empty() && link_url(entry.author_url))
        return entry.author_url;
    // The owner of the source repository, on the hosts whose first path part is the owner.
    for (const std::string_view site :
         {"https://github.com/", "https://gitlab.com/", "https://codeberg.org/"})
        if (std::string_view(entry.source).starts_with(site))
        {
            const auto owner = std::string_view(entry.source).substr(site.size());
            const auto end = owner.find('/');
            const std::string link = std::string(site) + std::string(owner.substr(0, end));
            if (end != 0 && !owner.empty() && link_url(link))
                return link;
        }
    return {};
}

std::string_view source_link(const Entry &entry)
{
    const std::string_view source = entry.source;
    for (const std::string_view site :
         {"https://github.com/", "https://gitlab.com/", "https://codeberg.org/"})
        if (source.starts_with(site) && source.size() > site.size() && api_url(source))
            return source;
    return {};
}

bool record_id(std::string_view value)
{
    if (value.size() == 9)
        return title_id(value);
    return value.size() > 10 && value.size() <= 9 + 1 + 39 && title_id(value.substr(0, 9)) &&
           value[9] == '-' &&
           std::all_of(value.begin() + 10, value.end(), [](char c)
                       { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

bool title_id(std::string_view value)
{
    // Four capitals and five digits, as ShadowMountPlus registers them. PS4 (CUSA) and system
    // (NPXS) titles are not apps of this catalog.
    return value.size() == 9 && !value.starts_with("CUSA") && !value.starts_with("NPXS") &&
           std::all_of(value.begin(), value.begin() + 4,
                       [](char c) { return c >= 'A' && c <= 'Z'; }) &&
           std::all_of(value.begin() + 4, value.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool version(std::string_view value)
{
    if (value.size() != 10 || value[2] != '.' || value[6] != '.')
        return false;
    for (std::size_t i = 0; i < value.size(); ++i)
        if (i != 2 && i != 6 && (value[i] < '0' || value[i] > '9'))
            return false;
    return true;
}

std::string canonical_version(std::string_view value)
{
    std::string out = value.size() == 9 ? "0" + std::string(value) : std::string(value);
    return version(out) ? out : std::string();
}

bool update_available(std::string_view installed, std::string_view available)
{
    const std::string from = canonical_version(installed), to = canonical_version(available);
    return !from.empty() && !to.empty() && to > from;
}

bool api_url(std::string_view url)
{
    auto authority = host(url);
    if (authority.empty() || url.find('#') != url.npos)
        return false;
    const auto colon = authority.find(':');
    if (colon != authority.npos)
    {
        const auto port = authority.substr(colon + 1);
        unsigned number = 0;
        const auto result = std::from_chars(port.data(), port.data() + port.size(), number);
        if (result.ec != std::errc{} || result.ptr != port.data() + port.size() || number == 0 ||
            number > 65535)
            return false;
        authority = authority.substr(0, colon);
    }
    return !authority.empty() &&
           std::all_of(authority.begin(), authority.end(),
                       [](char c)
                       {
                           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                  (c >= '0' && c <= '9') || c == '.' || c == '-';
                       });
}

bool official_url(std::string_view url)
{
    const auto name = host(url);
    if (name == "prosperostore.net" || name == "homebrew.page")
        return true;
    // The mirror is one repository's pages on a host shared with everyone's: its path is part
    // of its identity, and nothing may climb out of it.
    return name == "darkxex.github.io" && url.starts_with(kApiMirror) &&
           url.find("..") == std::string_view::npos && url.find('%') == std::string_view::npos;
}

bool normalize_api(std::string_view value, std::string &out)
{
    while (!value.empty() && value.front() == ' ')
        value.remove_prefix(1);
    while (!value.empty() && value.back() == ' ')
        value.remove_suffix(1);
    std::string candidate(value.empty() ? kDefaultApi : value);
    if (!candidate.ends_with('/'))
        candidate += '/';
    if (candidate.size() > 512 || candidate.find('?') != candidate.npos || !api_url(candidate))
        return false;
    out = std::move(candidate);
    return true;
}
namespace
{
// A GitHub user or organisation name: letters, digits and single hyphens, at most 39, not at
// the ends. A repository name: letters, digits, "-", "_" and ".", at most 100, not "." or "..".
bool github_owner(std::string_view name)
{
    if (name.empty() || name.size() > 39 || name.front() == '-' || name.back() == '-' ||
        name.find("--") != name.npos)
        return false;
    return std::all_of(name.begin(), name.end(),
                       [](char c) {
                           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                  (c >= '0' && c <= '9') || c == '-';
                       });
}

bool github_repository(std::string_view name)
{
    if (name.empty() || name.size() > 100 || name == "." || name == ".." || name.ends_with(".git"))
        return false;
    return std::all_of(name.begin(), name.end(),
                       [](char c)
                       {
                           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                  (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
                       });
}

std::string lower_ascii(std::string_view text)
{
    std::string out(text);
    for (auto &c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}
} // namespace

bool github_catalog(std::string_view typed, std::string &out)
{
    const auto blank = [](char c) { return static_cast<unsigned char>(c) <= 32; };
    while (!typed.empty() && blank(typed.front()))
        typed.remove_prefix(1);
    while (!typed.empty() && blank(typed.back()))
        typed.remove_suffix(1);
    if (typed.size() > 512)
        return false;
    // What a person pastes: the repository's page address in any of its spellings.
    for (std::string_view prefix : {"https://", "http://"})
        if (typed.size() >= prefix.size() && lower_ascii(typed.substr(0, prefix.size())) == prefix)
        {
            typed.remove_prefix(prefix.size());
            break;
        }
    for (std::string_view prefix : {"www.github.com/", "github.com/"})
        if (typed.size() >= prefix.size() && lower_ascii(typed.substr(0, prefix.size())) == prefix)
        {
            typed.remove_prefix(prefix.size());
            break;
        }
    if (typed.starts_with('@'))
        typed.remove_prefix(1);
    while (typed.ends_with('/'))
        typed.remove_suffix(1);
    if (typed.ends_with(".git"))
        typed.remove_suffix(4);
    const auto slash = typed.find('/');
    if (slash == typed.npos || typed.find('/', slash + 1) != typed.npos)
        return false;
    const auto owner = typed.substr(0, slash), repository = typed.substr(slash + 1);
    if (!github_owner(owner) || !github_repository(repository))
        return false;
    out = lower_ascii(owner) + "/" + std::string(repository);
    return true;
}

std::string github_catalog_api(std::string_view shorthand)
{
    std::string name;
    if (!github_catalog(shorthand, name))
        return {};
    const auto slash = name.find('/');
    return "https://" + name.substr(0, slash) + ".github.io/" + name.substr(slash + 1) + "/api/v1/";
}

std::string github_catalog_of(std::string_view api)
{
    constexpr std::string_view kPages = ".github.io/", kTail = "/api/v1/";
    const auto name = host(api);
    if (name.empty() || !name.ends_with(kPages.substr(0, kPages.size() - 1)) ||
        !api.ends_with(kTail))
        return {};
    const auto owner = name.substr(0, name.size() - (kPages.size() - 1));
    const auto path = api.substr(8 + name.size() + 1);
    if (path.size() <= kTail.size())
        return {};
    const auto repository = path.substr(0, path.size() - kTail.size());
    std::string shorthand;
    if (!github_catalog(std::string(owner) + "/" + std::string(repository), shorthand) ||
        github_catalog_api(shorthand) != api)
        return {};
    return shorthand;
}

bool custom_catalog(std::string_view typed, std::string &out)
{
    const auto blank = [](char c) { return static_cast<unsigned char>(c) <= 32; };
    while (!typed.empty() && blank(typed.front()))
        typed.remove_prefix(1);
    while (!typed.empty() && blank(typed.back()))
        typed.remove_suffix(1);
    // An address on any host but github.com is a catalog's own API directory: github_catalog
    // would read "https://host/name" as a repository called name.
    constexpr std::string_view kScheme = "https://";
    if (typed.size() > kScheme.size() && lower_ascii(typed.substr(0, kScheme.size())) == kScheme)
    {
        const auto rest = typed.substr(kScheme.size());
        const auto domain = lower_ascii(rest.substr(0, rest.find('/')));
        if (domain != "github.com" && domain != "www.github.com")
        {
            std::string url;
            if (!normalize_api(std::string(kScheme) + std::string(rest), url))
                return false;
            const auto repository = github_catalog_of(url);
            out = repository.empty() ? std::move(url) : repository;
            return true;
        }
    }
    return github_catalog(typed, out);
}

std::string custom_catalog_api(std::string_view name)
{
    return name.starts_with("https://") ? std::string(name) : github_catalog_api(name);
}

std::string custom_catalog_label(std::string_view name)
{
    return name.starts_with("https://") ? std::string(host(name)) : std::string(name);
}

bool artifact_url(std::string_view url, bool redirected, std::string_view custom)
{
    const auto domain = host(url);
    if (domain == "github.com" || (redirected && domain == "release-assets.githubusercontent.com"))
        return true;
    // The user chose the custom catalog, so its host is trusted with the files it lists.
    const auto own = host(custom);
    return !domain.empty() && !own.empty() && !official_url(custom) && api_url(custom) &&
           std::equal(domain.begin(), domain.end(), own.begin(), own.end(),
                      [](char a, char b)
                      {
                          const auto lower = [](char c)
                          { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
                          return lower(a) == lower(b);
                      });
}

std::string sha256(std::string_view bytes)
{
    std::array<std::uint8_t, 32> digest{};
    picosha2::hash256(bytes.begin(), bytes.end(), digest.begin(), digest.end());
    // Avoid the library's iostream formatter: the PS5 runtime has no locale backend.
    constexpr char digits[] = "0123456789abcdef";
    std::string text(64, '0');
    for (std::size_t i = 0; i < digest.size(); ++i)
    {
        text[i * 2] = digits[digest[i] >> 4];
        text[i * 2 + 1] = digits[digest[i] & 15];
    }
    return text;
}

bool hex_bytes(std::string_view text, std::span<std::uint8_t> bytes)
{
    if (text.size() != bytes.size() * 2)
        return false;
    const auto digit = [](char c) -> int
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < bytes.size(); ++i)
    {
        const int a = digit(text[i * 2]), b = digit(text[i * 2 + 1]);
        if (a < 0 || b < 0)
            return false;
        bytes[i] = static_cast<std::uint8_t>(a * 16 + b);
    }
    return true;
}

std::array<PublicKey, 2> public_keys()
{
    std::array<PublicKey, 2> keys{};
    hex_bytes("87391bf1698ecef101bf5e29dc8585ee5947d571e19470de7411c5d3b137b5cf", keys[0]);
    hex_bytes("509bcfab7edfb4e5ed23639488517c6ef2657c13b6b7f2bf699c8989d9b0dd7b", keys[1]);
    return keys;
}

bool Manifest::verifies(std::string_view path, std::string_view body) const
{
    const auto entry = files.find(std::string(path));
    return entry != files.end() && entry->second == sha256(body);
}

bool verify_manifest(std::string_view body, std::string_view signature, std::uint64_t highest,
                     std::span<const PublicKey> keys, Manifest &out, std::string &error)
{
    error = "The catalog could not be verified";
    if (body.empty() || body.size() > kVersionsLimit || signature.size() != 64)
        return false;
    bool signed_by_us = false;
    for (const auto &key : keys)
        signed_by_us |= crypto_ed25519_check(
                            reinterpret_cast<const std::uint8_t *>(signature.data()), key.data(),
                            reinterpret_cast<const std::uint8_t *>(body.data()), body.size()) == 0;
    if (!signed_by_us)
        return false;
    return parse_manifest(body, highest, out, error);
}

bool verify_signed(std::string_view body, std::string_view signature,
                   std::span<const PublicKey> keys)
{
    if (body.empty() || signature.size() != 64)
        return false;
    bool signed_by_us = false;
    for (const auto &key : keys)
        signed_by_us |= crypto_ed25519_check(
                            reinterpret_cast<const std::uint8_t *>(signature.data()), key.data(),
                            reinterpret_cast<const std::uint8_t *>(body.data()), body.size()) == 0;
    return signed_by_us;
}

bool parse_manifest(std::string_view body, std::uint64_t highest, Manifest &out, std::string &error)
{
    error = "The catalog manifest is invalid";
    Json json;
    auto *root = json.read(body, kVersionsLimit);
    auto *sequence = yyjson_obj_get(root, "sequence");
    auto *files = yyjson_obj_get(root, "files");
    if (!root || !yyjson_is_uint(sequence) || !yyjson_is_obj(files))
        return false;
    Manifest candidate;
    candidate.sequence = yyjson_get_uint(sequence);
    if (candidate.sequence < highest)
    {
        error = "An older catalog was refused";
        return false;
    }
    if (!field(root, "commit", candidate.commit, 64, true))
        return false;
    std::size_t index = 0, count = 0;
    yyjson_val *key = nullptr, *value = nullptr;
    yyjson_obj_foreach(files, index, count, key, value)
    {
        const std::string path(yyjson_get_str(key), yyjson_get_len(key));
        // A file this version doesn't know is passed over, so the catalog can add one later.
        if (path != "index.json" && path != "versions.json" &&
            !(path.size() > 10 && path.starts_with("apps/") && path.ends_with(".json") &&
              record_id(std::string_view(path).substr(5, path.size() - 10))))
            continue;
        if (!yyjson_is_str(value))
            return false;
        const std::string digest(yyjson_get_str(value), yyjson_get_len(value));
        std::array<std::uint8_t, 32> bytes{};
        if (!hex_bytes(digest, bytes))
            return false;
        candidate.files.emplace(path, digest);
    }
    if (!candidate.files.contains("index.json") || !candidate.files.contains("versions.json"))
        return false;
    out = std::move(candidate);
    error.clear();
    return true;
}

bool parse_index(std::string_view body, std::vector<Entry> &out, std::string &error)
{
    error = "The catalog response is invalid";
    Json json;
    auto *root = json.read(body, kIndexLimit);
    auto *apps = yyjson_obj_get(root, "apps");
    if (!root || !yyjson_is_arr(apps) || yyjson_arr_size(apps) > 10000)
        return false;
    // "shared" lists the apps that share a title ID with an earlier one: the older stores
    // refuse a title ID twice, so they are kept out of "apps".
    auto *shared = yyjson_obj_get(root, "shared");
    if (shared && (!yyjson_is_arr(shared) || yyjson_arr_size(shared) > 10000))
        return false;
    std::vector<Entry> entries;
    std::set<std::string> ids;
    for (auto *list : {apps, shared})
    {
        std::size_t index = 0, count = 0;
        yyjson_val *value = nullptr;
        if (list)
            yyjson_arr_foreach(list, index, count, value)
            {
                Entry entry;
                if (!read_entry(value, entry, false) || !ids.insert(entry.id).second)
                    return false;
                entries.push_back(std::move(entry));
            }
    }
    out = std::move(entries);
    error.clear();
    return true;
}

bool parse_detail(std::string_view body, std::string_view expected, Entry &out, std::string &error)
{
    error = "The app response is invalid";
    Json json;
    auto *root = json.read(body, kDetailLimit);
    Entry candidate;
    if (!root || !read_entry(root, candidate, true) || candidate.id != expected)
        return false;
    out = std::move(candidate);
    error.clear();
    return true;
}

bool parse_self_release(std::string_view body, Entry &out, std::string &error)
{
    error = "The release response is invalid";
    Json json;
    auto *root = json.read(body, kDetailLimit * 8);
    if (!root || !yyjson_is_obj(root))
        return false;
    const auto flag = [&](const char *key)
    {
        auto *value = yyjson_obj_get(root, key);
        return value && yyjson_is_bool(value) && yyjson_get_bool(value);
    };
    std::string tag;
    if (flag("draft") || flag("prerelease") || !field(root, "tag_name", tag, 32, true))
        return false;
    // v1.000.114 is the release of contentVersion 01.000.114.
    const std::string_view number = std::string_view(tag).substr(1);
    if (!tag.starts_with('v') || number.size() != 9 ||
        !std::all_of(number.begin(), number.end(),
                     [](char c) { return (c >= '0' && c <= '9') || c == '.'; }) ||
        number[1] != '.' || number[5] != '.')
        return false;
    Entry entry;
    entry.id = "PPSA99000";
    entry.name = "ProsperoStore";
    entry.status = "available";
    entry.format = "zip";
    entry.version = std::string(number);
    entry.content_version = "0" + entry.version;
    if (!version(entry.content_version))
        return false;
    const std::string prefix =
        "https://github.com/darkxex/ProsperoStore/releases/download/" + tag + "/";
    auto *assets = yyjson_obj_get(root, "assets");
    if (!assets || !yyjson_is_arr(assets))
        return false;
    std::size_t index = 0, count = 0;
    yyjson_val *asset = nullptr;
    yyjson_arr_foreach(assets, index, count, asset)
    {
        std::string name, address, digest;
        auto *bytes = yyjson_obj_get(asset, "size");
        if (!yyjson_is_obj(asset) || !field(asset, "name", name, 128) || name != "PPSA99000.zip")
            continue;
        std::array<std::uint8_t, 32> check{};
        if (!field(asset, "browser_download_url", address, 512, true) ||
            address != prefix + "PPSA99000.zip" || !field(asset, "digest", digest, 71, true) ||
            !digest.starts_with("sha256:") ||
            !hex_bytes(std::string_view(digest).substr(7), check) || !bytes ||
            !yyjson_is_uint(bytes) || yyjson_get_uint(bytes) == 0 ||
            yyjson_get_uint(bytes) > kArtifactLimit)
            return false;
        entry.artifact = std::move(address);
        entry.digest = digest.substr(7);
        entry.size = yyjson_get_uint(bytes);
        std::string notes;
        if (field(root, "body", notes, 32768))
            entry.release_notes = std::move(notes);
        out = std::move(entry);
        error.clear();
        return true;
    }
    error = "The release has no PPSA99000.zip";
    return false;
}

bool parse_installed(std::string_view body, Entry &out, std::string &error)
{
    error = "Installed app metadata is invalid";
    Json json;
    auto *root = json.read(body, kDetailLimit, 0);
    Entry candidate;
    if (!root || !field(root, "titleId", candidate.id, 9, true) || !title_id(candidate.id) ||
        !field(root, "contentVersion", candidate.content_version, 10, true) ||
        (candidate.content_version = canonical_version(candidate.content_version)).empty())
        return false;
    auto *localized = yyjson_obj_get(root, "localizedParameters");
    if (localized && !yyjson_is_obj(localized))
        return false;
    std::string language;
    if (!field(localized, "defaultLanguage", language, 32))
        return false;
    auto *preferred = yyjson_obj_get(localized, language.empty() ? "en-US" : language.c_str());
    if (!preferred)
        preferred = yyjson_obj_get(localized, "en-US");
    if (preferred && !yyjson_is_obj(preferred))
        return false;
    if (!field(preferred, "titleName", candidate.name, 256))
        return false;
    if (candidate.name.empty())
        candidate.name = candidate.id;
    out = std::move(candidate);
    error.clear();
    return true;
}

bool parse_receipt(std::string_view body, Receipt &out, std::string &error)
{
    error = "The installation receipt is invalid";
    Json json;
    auto *root = json.read(body, 16 * 1024, 1);
    Receipt candidate;
    std::array<std::uint8_t, 32> digest{};
    if (!root || !field(root, "titleId", candidate.id, 9, true) || !title_id(candidate.id) ||
        !field(root, "location", candidate.location, 1023, true) ||
        !field(root, "contentVersion", candidate.content_version, 10, true) ||
        (candidate.content_version = canonical_version(candidate.content_version)).empty() ||
        !field(root, "releaseTag", candidate.release_tag, 128, true) ||
        !field(root, "sha256", candidate.digest, 64, true) ||
        !hex_bytes(candidate.digest, digest) ||
        !field(root, "installedAt", candidate.installed_at, 40, true) ||
        !field(root, "catalogId", candidate.catalog_id, 49) ||
        (!candidate.catalog_id.empty() && !record_id(candidate.catalog_id)))
        return false;
    out = std::move(candidate);
    error.clear();
    return true;
}

namespace
{
void member(std::string &out, const char *key, std::string_view value)
{
    constexpr char digits[] = "0123456789abcdef";
    out += out.size() > 1 ? ",\"" : "\"";
    out += key;
    out += "\":\"";
    for (const unsigned char c : value)
    {
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += static_cast<char>(c);
        }
        else if (c < 32 || c == 127)
        {
            out += "\\u00";
            out += digits[c >> 4];
            out += digits[c & 15];
        }
        else
            out += static_cast<char>(c);
    }
    out += '"';
}
} // namespace

std::string format_receipt(const Receipt &receipt)
{
    std::string out = "{";
    out += "\"schema\":1";
    member(out, "titleId", receipt.id);
    member(out, "location", receipt.location);
    member(out, "contentVersion", receipt.content_version);
    member(out, "releaseTag", receipt.release_tag);
    member(out, "sha256", receipt.digest);
    member(out, "installedAt", receipt.installed_at);
    if (!receipt.catalog_id.empty())
        member(out, "catalogId", receipt.catalog_id);
    return out + "}\n";
}

bool parse_journal(std::string_view body, Journal &out, std::string &error)
{
    error = "The transaction journal is invalid";
    Json json;
    auto *root = json.read(body, 16 * 1024, 1);
    Journal candidate;
    std::array<std::uint8_t, 32> digest{};
    if (!root || !field(root, "operation", candidate.operation, 16, true) ||
        !field(root, "state", candidate.state, 16, true) ||
        !field(root, "titleId", candidate.id, 9, true) || !title_id(candidate.id) ||
        !field(root, "location", candidate.location, 1023, true) ||
        !field(root, "contentVersion", candidate.content_version, 10) ||
        (!candidate.content_version.empty() &&
         (candidate.content_version = canonical_version(candidate.content_version)).empty()) ||
        !field(root, "releaseTag", candidate.release_tag, 128) ||
        !field(root, "sha256", candidate.digest, 64) ||
        (!candidate.digest.empty() && !hex_bytes(candidate.digest, digest)) ||
        !field(root, "catalogId", candidate.catalog_id, 49) ||
        (!candidate.catalog_id.empty() && !record_id(candidate.catalog_id)))
        return false;
    const auto &operation = candidate.operation;
    const auto &state = candidate.state;
    const bool placing = operation == "install" || operation == "update";
    if (!(placing && state == "staging") && !(operation == "install" && state == "activate") &&
        !(operation == "update" && (state == "swap" || state == "overwrite")) &&
        !(operation == "uninstall" && state == "remove"))
        return false;
    if ((state == "activate" || state == "swap" || state == "overwrite") &&
        (candidate.content_version.empty() || candidate.digest.empty()))
        return false;
    out = std::move(candidate);
    error.clear();
    return true;
}

std::string format_journal(const Journal &journal)
{
    std::string out = "{";
    out += "\"schema\":1";
    member(out, "operation", journal.operation);
    member(out, "state", journal.state);
    member(out, "titleId", journal.id);
    member(out, "location", journal.location);
    if (!journal.content_version.empty())
        member(out, "contentVersion", journal.content_version);
    if (!journal.release_tag.empty())
        member(out, "releaseTag", journal.release_tag);
    if (!journal.digest.empty())
        member(out, "sha256", journal.digest);
    if (!journal.catalog_id.empty())
        member(out, "catalogId", journal.catalog_id);
    return out + "}\n";
}

bool parse_versions(std::string_view body, std::map<std::string, std::string> &out,
                    std::string &error)
{
    error = "The versions response is invalid";
    Json json;
    auto *root = json.read(body, kVersionsLimit);
    auto *apps = yyjson_obj_get(root, "apps");
    if (!root || !yyjson_is_obj(apps))
        return false;
    auto *shared = yyjson_obj_get(root, "shared");
    if (shared && !yyjson_is_obj(shared))
        return false;
    std::map<std::string, std::string> versions;
    for (auto *list : {apps, shared})
    {
        std::size_t index = 0, count = 0;
        yyjson_val *key = nullptr, *value = nullptr;
        if (list)
            yyjson_obj_foreach(list, index, count, key, value)
            {
                const std::string id(yyjson_get_str(key), yyjson_get_len(key));
                std::string content;
                if (!record_id(id) || !yyjson_is_obj(value) ||
                    !field(value, "content_version", content, 10) ||
                    (!content.empty() && (content = canonical_version(content)).empty()))
                    return false;
                versions.emplace(id, content);
            }
    }
    out = std::move(versions);
    error.clear();
    return true;
}

bool parse_news(std::string_view body, std::vector<News> &out, std::string &error)
{
    error = "The news response is invalid";
    Json json;
    auto *root = json.read(body, kNewsLimit);
    auto *items = yyjson_obj_get(root, "news");
    if (!root || !yyjson_is_arr(items))
        return false;
    std::vector<News> news;
    std::size_t index = 0, count = 0;
    yyjson_val *item = nullptr;
    yyjson_arr_foreach(items, index, count, item)
    {
        News one;
        if (news.size() >= 20 || !yyjson_is_obj(item) || !field(item, "id", one.id, 64, true) ||
            !field(item, "date", one.date, 40, true) ||
            !field(item, "title", one.title, 120, true) || !field(item, "body", one.body, 2000))
            continue;
        news.push_back(std::move(one));
    }
    out = std::move(news);
    error.clear();
    return true;
}
} // namespace store::catalog
