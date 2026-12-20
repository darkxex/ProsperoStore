// ProsperoStore - Verified catalog models and trust boundary.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace store::catalog
{
constexpr std::size_t kIndexLimit = 8 * 1024 * 1024;
constexpr std::size_t kDetailLimit = 64 * 1024;
constexpr std::size_t kVersionsLimit = 1024 * 1024;
constexpr std::size_t kNewsLimit = 64 * 1024;
constexpr std::uint64_t kArtifactLimit = 2ULL * 1024 * 1024 * 1024;

bool title_id(std::string_view value);
// A catalog id: a title ID, or TITLEID-owner for an app that shares its title ID with another
// (apps/PPSA01234-janedoe.json). The console only knows the title ID.
bool record_id(std::string_view value);
// A content version in its NN.NNN.NNN form (01.000.350).
bool version(std::string_view value);
// A content version as NN.NNN.NNN: a one-digit major (1.000.350) gains its leading zero, so the
// two spellings are the same version. "" when the value is neither.
std::string canonical_version(std::string_view value);
// Both in either spelling; the versions are compared as NN.NNN.NNN.
bool update_available(std::string_view installed, std::string_view available);
// The catalog is published twice: on its own site, and as a mirror for networks that block that
// site. Both are signed with the same keys; each has its own manifest, because the icon
// addresses inside the files name the place they are served from.
inline constexpr std::string_view kApi = "https://prosperostore.net/api/v1/";
inline constexpr std::string_view kApiMirror = "https://darkxex.github.io/ps5-homebrew-catalog/";
bool api_url(std::string_view url);
struct Entry;
// The app's source repository when it is on a host the catalog knows (GitHub, GitLab, Codeberg):
// what the app's page opens and its QR code holds. Empty otherwise.
std::string_view source_link(const Entry &entry);
// Where the store looks for its own newest release when the catalog can't be reached: GitHub's
// answer for the project's latest published release, and nowhere it redirects to.
inline constexpr std::string_view kSelfReleaseApi =
    "https://api.github.com/repos/darkxex/ProsperoStore/releases/latest";
// One of the official catalog's own places: prosperostore.net, or its mirror (one repository's
// pages on a host shared with everyone's, so the path is part of its identity).
bool official_url(std::string_view url);
inline constexpr const char *kDefaultApi = "https://prosperostore.net/api/v1/";
// Empty input restores the official API; otherwise require an HTTPS directory URL.
bool normalize_api(std::string_view value, std::string &out);
// A homebrew catalog kept on GitHub, named as "owner/repository": a repository laid out like
// ps5-homebrew-catalog, whose GitHub Pages site serves the store API. Accepts the shorthand as
// typed, with or without "github.com/" or "https://github.com/" in front, a ".git" or a slash
// at the end; out is the plain "owner/repository" (the owner in lower case, as GitHub treats
// it). False, and out untouched, for anything that is not one repository's name.
bool github_catalog(std::string_view typed, std::string &out);
// The API directory of such a catalog: https://<owner>.github.io/<repository>/api/v1/.
std::string github_catalog_api(std::string_view shorthand);
// The reverse, for a saved address: "owner/repository" when the URL is a repository's GitHub
// Pages API directory, empty otherwise.
std::string github_catalog_of(std::string_view api);
// A custom catalog as the user names it: a GitHub repository (github_catalog, also typed as its
// github.com page), or the full HTTPS address of any catalog's API directory (normalize_api).
// out is "owner/repository" for a repository, and for an address that is one's GitHub Pages
// API directory; the normalized address otherwise. False, and out untouched, for anything else.
// The official catalog's places are accepted here: official_url(custom_catalog_api(out)) says so.
bool custom_catalog(std::string_view typed, std::string &out);
// The API directory of a catalog named by custom_catalog.
std::string custom_catalog_api(std::string_view name);
// What the store shows for it where room is short: the repository's name, or the address's host.
std::string custom_catalog_label(std::string_view name);
// A release file's address: github.com, GitHub's release file host after a redirect, or the
// host of the custom catalog that lists the app (custom; ignored when it is an official address).
bool artifact_url(std::string_view url, bool redirected = false, std::string_view custom = {});
// Where a developer can be found, for the code on their page: the catalog's donation address
// (support is set), else their own page, else the owner of the source repository on a known
// host. Empty when none of them is an HTTPS address.
std::string developer_link(const struct Entry &entry, bool &support);
std::string sha256(std::string_view bytes);
bool hex_bytes(std::string_view text, std::span<std::uint8_t> bytes);

struct Entry
{
    // id is the catalog's key for the app; titleid is what the console knows it as. They differ
    // only for an app that shares its title ID with another; titleid is empty when they don't.
    std::string id, titleid, name, author, kind, status;
    // The other listed apps with the same title ID: installing this one replaces them.
    std::vector<std::string> conflicts = {};
    // The developer asked for this app to be installed on the console's internal storage only
    // ("internalOnly": true in the catalog); false when absent or not true.
    bool internal_only = false;
    const std::string &console_id() const
    {
        return titleid.empty() ? id : titleid;
    }
    std::string version, content_version, format, icon, icon_hash, released, updated, large_icon;
    // The app's own picture, a WebP behind it as the website shows it: its address and the SHA-256
    // (64 hexadecimal characters) the signed catalog gives it. Both empty when the app has none, or
    // from an older catalog.
    std::string backdrop, backdrop_hash;
    std::string description, license, source, page, artifact, digest, release_notes;
    std::string added; // when the catalog first listed the app; empty from an older catalog
    // The app's shelf, one of the catalog's category keys; empty from an older catalog or for a
    // key this version doesn't know.
    std::string category;
    // Optional: the developer's own page and a place to support them (HTTPS addresses).
    std::string author_url, donate_url;
    std::uint64_t size = 0;
    // From the catalog's index only: the GitHub account the app's developer is grouped under (the
    // website's developer page), and how many times GitHub has served the release file. Empty and
    // unset when the catalog doesn't say (a reservation, a custom catalog, an older catalog).
    std::string owner;
    std::optional<std::uint64_t> downloads;
    // Not from the catalog's files: set by the store on entries that come from a custom
    // catalog shown beside the official one, with that catalog's name (custom_catalog_label).
    bool extra = false;
    std::string catalog_label = {};
    // Not from the catalog's files either: the API directory of the custom catalog the record
    // came from, beside the official one or in its place; empty for the official catalog. Its
    // host may serve the app's release file (artifact_url).
    std::string catalog_api = {};
    // What the catalog's scan of the release file found. Advice, not a guarantee: the scan reads
    // the file and can miss things. Empty strings mean "not known", never "stays".
    std::string sandbox;       // "stays", "leaves", "unclear"
    std::string build;         // "attested", "workflow", "developer"
    std::uint32_t helpers = 0; // helper programs that run outside the sandbox
    std::uint32_t helpers_unapproved = 0;
};

struct Manifest
{
    std::uint64_t sequence = 0;
    std::string commit;
    std::map<std::string, std::string> files;
    bool verifies(std::string_view path, std::string_view body) const;
};

struct Receipt
{
    std::string id, location, content_version, release_tag, digest, installed_at;
    // The catalog id of the app that was installed; empty for an app with its title ID to itself
    // and for a receipt written before title IDs could be shared.
    std::string catalog_id = {};
};

// The one transaction in progress. content_version is the version being put in
// place (empty until it has been read from the unpacked app).
struct Journal
{
    std::string operation, state, id, location, content_version, release_tag, digest;
    std::string catalog_id = {};
};

bool parse_installed(std::string_view body, Entry &out, std::string &error);
bool parse_receipt(std::string_view body, Receipt &out, std::string &error);
std::string format_receipt(const Receipt &receipt);
bool parse_journal(std::string_view body, Journal &out, std::string &error);
std::string format_journal(const Journal &journal);

using PublicKey = std::array<std::uint8_t, 32>;
std::array<PublicKey, 2> public_keys();
bool verify_manifest(std::string_view body, std::string_view signature, std::uint64_t highest,
                     std::span<const PublicKey> keys, Manifest &out, std::string &error);
bool parse_manifest(std::string_view body, std::uint64_t highest, Manifest &out,
                    std::string &error);
// A file the catalog signs by itself (news.json with news.sig): the released stores refuse a
// manifest that names a file they don't know, so a new file can't be listed there.
bool verify_signed(std::string_view body, std::string_view signature,
                   std::span<const PublicKey> keys);
// The store's own release as GitHub describes it (kSelfReleaseApi): a published release of the
// project whose PPSA99000.zip lists a SHA-256 digest. out is the store's entry, as the catalog
// would give it; false when anything is missing, so an update is never offered unchecked.
bool parse_self_release(std::string_view body, Entry &out, std::string &error);
bool parse_index(std::string_view body, std::vector<Entry> &out, std::string &error);
bool parse_detail(std::string_view body, std::string_view expected, Entry &out, std::string &error);
bool parse_versions(std::string_view body, std::map<std::string, std::string> &out,
                    std::string &error);
// A short message from the catalog's maintainers ("news.json", newest first).
struct News
{
    std::string id, date, title, body;
};
// At most twenty items are kept. An item this version can't read is left out; a file that
// is not the feed at all is an error.
bool parse_news(std::string_view body, std::vector<News> &out, std::string &error);
} // namespace store::catalog
