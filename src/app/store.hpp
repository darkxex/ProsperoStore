// ProsperoStore - Controller-driven store screens assembled from Homebrew UI.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gfx/renderer.hpp"
#include "catalog/catalog.hpp"
#include "core/i18n.hpp"
#include "social/comments.hpp"
#include "system/inventory.hpp"
#include "ui/components/dialog.hpp"
#include "ui/components/hold_button.hpp"
#include "ui/components/text_view.hpp"
#include "ui/components/toast.hpp"
#include "ui/motion.hpp"
#include "gfx/draw_list.hpp"

#include <algorithm>
#include <functional>
#include <tuple>
#include <map>
#include <string>
#include <vector>
#include <optional>

namespace store
{

// The console's internal storage, where an app with "internalOnly" in the catalog is installed.
inline const std::string kInternalLocation = "/data/homebrew";

struct App
{
    std::string title_id;
    std::string name;
    std::string author;
    std::string description;
    std::string kind;
    std::string version;
    std::string badge;
    std::uint32_t icon = 0;
    std::string released, updated;
    std::optional<catalog::Entry> detail = {};
    std::string detail_error = {};
    std::string catalog_badge = {}, available_version = {};
    std::vector<system::InstalledApp> installed = {};
    bool local_only = false;
    std::uint32_t art = 0; // the full-size picture, once the page has asked for it
    std::string folded_name = {}, folded_author = {}; // for sorting and search
    // Everything the search looks in but the category's name: the title ID, the description, the
    // kind and the category's key, folded for search (no case, no accents).
    std::string folded_search = {};
    // The app's key art (its home-screen background, 16:9) and the colour the
    // screen leans toward while it is in focus.
    std::uint32_t background = 0;
    bool ambient = false; // the background was made from the icon (make_ambient)
    hui::gfx::Color accent = hui::gfx::Color::rgb(0x42358f);
    std::uint64_t size = 0;
    bool backdrop = false; // the catalog lists the app's own picture (a WebP) for it
    // From the catalog's index: the GitHub account the developer is grouped under (empty when the
    // catalog doesn't say), and how many times GitHub has served the release file (unset: unknown).
    std::string owner = {};
    std::optional<std::uint64_t> downloads = {};
    std::string added = {};    // when the catalog first listed it
    std::string category = {}; // its shelf: a catalog category key, or empty
    bool extra = false;        // from the custom catalog: it has no likes or comments
    // What the console knows the app as; empty unless it shares its title ID with another app.
    // title_id above is the catalog's key for it.
    std::string console_id = {};
    // The catalog keys of the other apps with the same title ID: installing one replaces them.
    std::vector<std::string> conflicts = {};
    const std::string &console() const
    {
        return console_id.empty() ? title_id : console_id;
    }
};

// What the page asks the installer to do. The frame loop hands it to the
// service and clears it once it has been accepted.
struct Order
{
    enum class Kind
    {
        none,
        install, // or update: the engine decides from what is on disk
        uninstall,
        adopt, // take over an app that was installed by hand
        cancel,
        pause, // hold back the running download
        resume // let it go on
    } kind = Kind::none;
    catalog::Entry entry; // install: the app's verified detail record
    std::string id, location;
    // The install puts this app where another one with the same title ID is: its version need
    // not be newer, because it is a different app.
    bool replace = false;
    // An app that asks for internal storage was installed elsewhere: once the new copy is in
    // place, the older one in this location is uninstalled. Empty for every other order.
    std::string remove_after;
    // An update that lays the new files over the installed folder and keeps what they don't
    // replace, instead of putting a new folder in place of it.
    bool overwrite = false;
};
// What the player chose, kept in /data/prosperostore/settings.txt.
struct Settings
{
    std::string location = "/data/homebrew"; // where new apps are installed
    bool check_updates = true;               // ask the catalog for a newer store at start
    bool sounds = true;
    bool music = true; // the song under the store; off keeps only the interface sounds
    bool vibration = true;
    bool reduce_motion = false; // no drifting, floating or sliding: things fade instead
    bool list_view = false;     // the grids are lists: one app a row, with its facts
    bool keep_previous = true;  // an update keeps the old folder in the store's "previous" one
    // Records what the store does at each step, for a report: shown in About, written to
    // /data/prosperostore/debug-trace.txt (or a USB drive) and the kernel log.
    bool debug_log = false;
    // The custom catalogs, each named as catalog::custom_catalog keeps it: a GitHub repository
    // laid out like ps5-homebrew-catalog ("owner/repository"), whose GitHub Pages site serves its
    // API, or the full HTTPS address of a catalog's API directory. In the order they were added:
    // where two list the same app, the earlier one's is shown.
    std::vector<std::string> catalogs;
    static constexpr std::size_t kMaxCatalogs = 8; // each one is read when the store opens
    // The two sources, each switched on or off by itself in Development options. Both on:
    // the custom catalogs' apps are added to prosperostore.net's. Never both off.
    bool use_official = true;
    bool use_custom = false;
    // The custom catalogs are in use: switched on, and at least one is listed.
    bool custom_active() const
    {
        return use_custom && !catalogs.empty();
    }
    // The API directory of each custom catalog, in order (catalog::custom_catalog_api).
    std::vector<std::string> catalog_urls() const;
    bool verify_signatures = true;
    std::string news_seen; // the newest news item that was read
    // Likes and comments from the apps' discussions on GitHub. On until the player says no:
    // while it is off the store reads nothing from that address and shows none of it.
    bool show_comments = true;
    // The language of the store's own words: the console's until the player picks one here.
    bool language_auto = true;
    i18n::Language language = i18n::Language::english; // the pick, when it is not automatic
};
std::string format_settings(const Settings &settings);
Settings parse_settings(std::string_view text);

// What the installer is doing right now, as the page shows it.
struct Activity
{
    std::string id; // empty when idle
    int phase = 0;  // install::Phase
    std::uint64_t done = 0, total = 0;
    std::vector<std::string> waiting;
    bool paused = false; // the running download is held back
};

// The layout follows the UI library's "Storefront" design: a featured banner,
// section chips, a grid of cards and a product page. The colours are those of
// "Farlight" as the Aurora Shelf design shows it.
class Screen
{
  public:
    Screen();
    void set_catalog(std::vector<App> apps, std::string status, bool current = false);
    void set_inventory(system::Inventory inventory);
    void set_detail(const catalog::Entry &entry);
    void set_detail_error(const std::string &id, std::string message);
    void set_icon(const std::string &id, std::uint32_t texture);
    void set_art(const std::string &id, std::uint32_t texture);
    void set_background(const std::string &id, std::uint32_t texture);
    // The field made from the app's icon; key art drawn for the store wins over it.
    void set_ambient(const std::string &id, std::uint32_t texture);
    void set_accent(const std::string &id, hui::gfx::Color accent);
    // Every catalog app with a picture, the ones on screen first: the frame
    // loop loads them all once and keeps them, so moving never waits.
    std::vector<std::string> artwork_backlog() const;
    void set_qr(std::string id, std::uint32_t texture, int width);
    // Likes and comments (social/comments.hpp): the counts of every app, and the latest
    // comments of one. Both are dropped unless "Show likes and comments" is on.
    void set_likes(social::Index likes);
    void set_comments(const std::string &id, social::Thread thread);
    // "Like or comment" on an app's page (Touchpad): a code for its discussion on GitHub.
    // The frame loop turns the pending address into the code.
    std::string pending_discussion_link;
    // "Open page" on an app's page (L3): the address the frame loop opens in the console's
    // browser, the one the page's QR code holds.
    std::string pending_browser_url;
    // The app whose own picture the catalog should be asked for: the one in focus for a moment, or
    // open. The frame loop hands it to the service and clears it.
    std::string pending_backdrop;
    // The apps whose pictures to keep ready on disk: the open section's first, then the others in
    // the order of the sections. Set when it changes; the frame loop hands it to the service.
    std::vector<std::string> pending_backdrops;
    bool backdrops_changed = false;
    // The system refused to open pending_browser_url: for a discussion the code is the way (the
    // page shows it), for anything else a notice says so.
    void browser_failed();
    void set_discussion_qr(std::string link, std::uint32_t texture, int width)
    {
        discussion_qr_link_ = std::move(link);
        discussion_qr_ = texture;
        discussion_qr_width_ = width;
    }
    bool discussion_open() const
    {
        return discussion_;
    }
    // R2 on an app's page took the article to its comments (R2 again, or L2, goes back up).
    bool at_comments() const
    {
        return at_comments_;
    }
    // A developer's page: every app by one developer, opened from an app's page (R3) and
    // left with Circle. The link is the developer's (catalog::developer_link); the frame
    // loop turns the pending one into a code.
    bool open_developer(const std::string &key, const std::string &name);
    const std::string &developer() const
    {
        return developer_;
    }
    std::string pending_developer_link;
    void set_developer_qr(std::string link, std::uint32_t texture)
    {
        developer_qr_link_ = std::move(link);
        developer_qr_ = texture;
    }
    // The picture shown for a coming-soon app that has no artwork of its own.
    void set_coming_soon_art(std::uint32_t texture)
    {
        coming_soon_art_ = texture;
    }
    // A floating notice in the top-right corner; it leaves after ten seconds.
    void notify(std::string title, std::string body);
    // A newer ProsperoStore is listed: asked once each time the store opens
    // (Update now / What's new / Skip), with the release notes in a view of their own.
    // release: set when the catalog could not be reached and the offer comes from GitHub's newest
    // release instead (Service::check_store_release); empty when the catalog lists the update.
    void offer_store_update(std::string version, catalog::Entry release = {});
    // Whether this build and this console can install (reason says why not),
    // whether running apps can be told apart (updates and uninstalls need it),
    // and the scanned folder new apps go to.
    void set_installer(bool available, bool guard, std::string reason, std::string location);
    void set_activity(Activity activity);
    void finish_job(bool ok, bool restart, std::string title, std::string body,
                    std::function<std::pair<std::string, std::string>()> describe = {});
    void set_settings(Settings settings)
    {
        active_catalogs_ =
            settings.custom_active() ? settings.catalogs : std::vector<std::string>{};
        active_with_official_ = !settings.custom_active() || settings.use_official;
        settings_ = std::move(settings);
        apply_language();
    }
    // What the console is set to (hui::sys::language_id()); the store follows it until the
    // player chooses a language in Settings.
    void set_console_language(int console_language)
    {
        console_language_ = console_language;
        apply_language();
    }
    const Settings &settings() const
    {
        return settings_;
    }
    bool settings_changed = false; // the frame loop saves them and clears this
    // The frame loop opens the keyboard for a catalog ("owner/repository" or an address) and
    // hands what was typed to add_catalog.
    bool pending_catalog_add = false;
    void add_catalog(std::string_view typed);
    // The keyboard was closed without an answer: custom catalogs that were just switched
    // on, with none listed yet, go off again.
    void catalog_add_cancelled();
    // The scanned folders apps can be installed to, with the room in each.
    void set_locations(std::vector<std::pair<std::string, std::uint64_t>> locations);
    // The running store: its title and the version it was built as.
    // The debug build's trace, shown first in About (diag/trace.hpp).
    void set_debug(std::vector<std::string> lines, std::string file)
    {
        debug_lines_ = std::move(lines);
        debug_file_ = std::move(file);
        write_about();
    }
    // The catalog's news, newest first: its own room, and a notice for an item not read yet.
    void set_news(std::vector<catalog::News> news);
    // What to check in ShadowMountPlus's settings: a notice now, the whole list in About.
    void set_setup_notes(std::vector<std::string> notes);
    void set_self(std::string id, std::string version)
    {
        self_id_ = std::move(id);
        self_version_ = std::move(version);
    }
    // Queue (0), Settings (1), Catalogs (2), About (3) or News (4), over whatever is on screen.
    void open_panel(int tab);
    // The titles running now; known is false when that can't be told, and
    // then nothing installed is changed.
    void set_running(std::vector<std::string> ids, bool known)
    {
        running_ = std::move(ids);
        guard_ = known;
    }
    // Scripted runs: what a player would do with the controller.
    bool open_app(const std::string &id);
    bool page_open() const
    {
        return details_;
    }
    void remote_install(const std::string &id);
    bool remote_uninstall(const std::string &id);
    bool remote_adopt(const std::string &id);
    // Sends the open page's install or update to the installer even when the
    // page would not offer it, to see the installer's own refusal.
    bool remote_order();
    // Every app the Updates shelf lists, as Square does there. Returns how many.
    std::size_t remote_update_all();
    // The time-left text of the running job, as the page shows it.
    std::string remote_time_left() const
    {
        return time_left();
    }
    // Fills the catalog with copies up to count apps, to measure a large one.
    void stress(std::size_t count);
    Order pending_order;
    std::vector<std::string> artwork() const;
    void set_query(std::string query);
    const std::string &query() const
    {
        return query_;
    }
    void set_status(std::string status)
    {
        status_ = std::move(status);
    }
    // No catalog could be loaded: the loading animation gives way to the reason.
    void catalog_failed(std::string status)
    {
        loading_ = false;
        status_ = std::move(status);
    }
    std::string pending_detail;
    bool pending_search = false;
    void update(const hui::InputFrame &input, float dt, hui::ui::Feedback &feedback);
    // The opening: the store's mark assembles while the catalog loads, then hands
    // over to the top bar. Off unless asked for (the console build asks).
    void play_intro()
    {
        intro_on_ = true;
        intro_clock_ = intro_leave_ = 0.0f;
        intro_leaving_ = false;
    }
    bool intro_showing() const
    {
        return intro_on_ && intro_leave_ < 1.0f;
    }
    // The intro has begun to hand over (or there is none): the music may come in.
    bool intro_finishing() const
    {
        return !intro_on_ || intro_leaving_;
    }
    void draw(hui::gfx::Renderer &renderer, const hui::ui::Fonts &fonts);
    bool wants_quit() const
    {
        return quit_;
    }

  private:
    enum class Zone
    {
        banner,
        chips,
        grid
    };
    enum class Sort
    {
        name,
        released,
        updated,
        liked,     // offered once the likes are known
        downloaded // offered once some app has a download count
    };
    static constexpr int kSections = 7;
    // What the card and the banner print, fitted once per catalog, not per frame.
    struct Fit
    {
        std::string title, author;
        bool ready = false;
    };

    // What the page can say about an app on this console, and its one next step.
    struct Offer
    {
        std::string headline, note, label, reason;
        Order::Kind primary = Order::Kind::none;
        bool armed = false;     // the button can be pressed now
        bool uninstall = false; // Square uninstalls (the primary is Update)
        bool busy = false;      // a transaction for this app is running or queued
        bool cancel = false;    // Square cancels it (the primary is Pause or Resume, or none)
        int tone = 0;           // 0 ink, 1 accent, 2 installed
        float progress = -1.0f; // 0..1 while a measurable phase runs
    };
    Offer offer(const App &app) const;
    // The installed app that installing this one would replace: another catalog app with the
    // same title ID. Null when there is none.
    const App *replaces(const App &app) const;
    // Reduce motion: 0 when the setting is on, else 1.
    float motion() const
    {
        return settings_.reduce_motion ? 0.0f : 1.0f;
    }
    // A slow breath for glows, still when motion is reduced.
    float breath() const;
    void hold_fill(hui::gfx::DrawList &list, const hui::gfx::Rect &button, float radius) const;
    bool hold_shown() const;
    void order(const App &app, Order::Kind kind);
    bool in_section(const App &app, int section) const;
    void rebuild();
    // rebuild(), with the focus kept on the app (and the shelf) it was on.
    void rebuild_in_place();
    void refresh_detail();
    const App *focused() const;
    const App *page_app() const;
    bool banner_shown() const;
    std::uint32_t art(const App &app, bool large = false) const;
    float chips_rest() const;
    float chips_y() const;
    float grid_top() const;
    float window_top() const;
    float fade_at(float y) const;
    hui::gfx::Rect card_rect(int index) const;
    hui::gfx::Rect focus_target() const;
    float focus_radius() const;
    float scroll_target() const;
    void refuse(hui::ui::Feedback &feedback, bool repeat, float dx, float dy);
    // The categories the current section holds, in the catalog's order (none in Discover, a
    // search or a developer's apps), and L2 / R2 stepping through them.
    std::vector<std::string_view> categories_here() const;
    void step_category(int delta, hui::ui::Feedback &feedback);
    void step_section(int delta, bool repeat, hui::ui::Feedback &feedback);
    void show_banner(int slot);
    void update_home(const hui::InputFrame &input, hui::ui::Feedback &feedback);
    void update_page(const hui::InputFrame &input, hui::ui::Feedback &feedback);
    void layout(const hui::ui::Fonts &fonts);
    void draw_top_bar(const hui::ui::Fonts &fonts);
    void draw_stage(const hui::ui::Fonts &fonts);
    void draw_sort_label(const hui::ui::Fonts &fonts, float right, float y);
    void draw_section_header(const hui::ui::Fonts &fonts);
    void draw_tile(const hui::ui::Fonts &fonts, int index, unsigned layers);
    void draw_row(const hui::ui::Fonts &fonts, int index, unsigned layers);
    // The grids as lists (L3): one app a row, so the columns, the size of a card and the pitch
    // of the rows are the list's. Discover keeps its shelves.
    bool list_mode() const;
    int columns() const;
    float card_w() const;
    float card_h() const;
    float row_pitch() const;
    void rows_in_view(float scroll, int &first, int &last) const;
    const App *busy_app(float &progress, const char *&phase) const;
    void draw_grid(const hui::ui::Fonts &fonts);
    bool draw_art(hui::gfx::DrawList &list, int index, const hui::gfx::Rect &rect, float alpha,
                  float radius) const;
    void draw_job_card(const hui::ui::Fonts &fonts, std::uint32_t glass);
    void draw_page(const hui::ui::Fonts &fonts, std::uint32_t glass);
    void update_panel(const hui::InputFrame &input, hui::ui::Feedback &feedback);
    void draw_panel(const hui::ui::Fonts &fonts, std::uint32_t glass);
    void write_about();
    std::vector<std::string> debug_lines_;
    std::vector<std::string> setup_notes_;
    std::string debug_file_;
    const App *self_app() const;
    std::string time_left() const;
    void draw_action_box(const hui::ui::Fonts &fonts, std::uint32_t glass, const App &app,
                         float content);
    // Likes and comments are shown: the setting is on and the counts have arrived.
    bool social_shown() const
    {
        return settings_.show_comments && likes_known_;
    }
    // Some app has a download count above zero: the orders and shelves that rank by it are offered.
    bool downloads_known() const
    {
        return std::any_of(apps_.begin(), apps_.end(),
                           [](const App &app) { return app.downloads.value_or(0) > 0; });
    }
    // An app's counts while they are shown (none listed is zero), else null.
    const social::Counts *counts_of(const App &app) const;
    std::string discussion_of(const App &app) const;
    void forget_social();
    void draw_discussion(const hui::ui::Fonts &fonts, std::uint32_t glass);
    social::Index likes_;
    bool likes_known_ = false;
    // The open page's article is split in tabs: the description, what's new, the comments and
    // the safety notes, each present only when the app has it. comments_block_ is 0 when the
    // Comments tab exists, else -1.
    enum Tab : int
    {
        tab_about,
        tab_news,
        tab_comments,
        tab_safety
    };
    std::vector<int> detail_tabs_;
    int detail_tab_ = tab_about;
    std::string detail_tab_app_; // the app whose tab is shown: another app opens at the first
    void select_tab(int tab);
    std::vector<std::string> backdrops_sent_;
    int backdrops_section_ = -1;  // the section the list was made for; -1: make it again
    float backdrop_dwell_ = 0.0f; // how long the stage has shown the same app
    std::string backdrop_asked_;  // the app whose picture was asked for while it stayed in focus
    float tab_strip_ = -1.0f; // the height the article gave to the tabs when it was last laid out
    int comments_block_ = -1;
    bool at_comments_ = false;
    std::map<std::string, social::Thread> threads_;
    bool discussion_ = false;
    hui::tween::Spring discussion_value_;
    std::string discussion_link_, discussion_name_, discussion_qr_link_;
    bool browser_is_discussion_ = false; // what pending_browser_url held when it was asked
    std::uint32_t discussion_qr_ = 0;
    int discussion_qr_width_ = 0;

    hui::ui::Theme theme_;
    hui::ui::TextView article_;
    int fact_rows_ = 1; // rows of chips on the product page; the article sits below them
    hui::ui::ToastStack toasts_;
    hui::ui::Dialog dialog_;
    Activity activity_;
    // How fast the running phase moves, smoothed, for the time left.
    float rate_ = 0.0f, rate_time_ = 0.0f;
    std::uint64_t rate_done_ = 0;
    Settings settings_;
    int console_language_ = 1;
    float tab_size_ = 22.0f; // the sections' words, set smaller when a language needs the room
    // Puts the language in use (the pick, else the console's) and, when it changed, rewrites what
    // was made from words already: the page, About, News, the shelves.
    void apply_language();
    // What the language row of Settings shows, and the next pick: automatic, then each language.
    std::string language_value() const;
    void turn_language(int turn);
    // The custom catalogs in use since the store opened, and whether prosperostore.net is
    // shown with them (always, when there are none).
    std::vector<std::string> active_catalogs_;
    bool active_with_official_ = true;
    // Where the apps come from, in a few words: for the top bar and About.
    std::string sources_label(bool about) const;
    std::vector<std::pair<std::string, std::uint64_t>> locations_;
    std::string self_id_, self_version_, self_location_ = "/data/homebrew";
    bool restart_needed_ = false;
    struct Done
    {
        bool ok = false;
        std::string title, body;
        // Writes title and body again in the language in use, when it changes.
        std::function<std::pair<std::string, std::string>()> describe;
    };
    std::vector<Done> history_;
    bool panel_ = false;
    int panel_tab_ = 1, queue_focus_ = 0, queue_first_ = 0, setting_focus_ = 0;
    bool tabs_focus_ = false; // the panel's focus is on its rooms at the top, not in a room
    hui::tween::Spring panel_value_;
    hui::ui::TextView about_, news_view_;
    std::vector<catalog::News> news_;
    void write_news();
    std::vector<std::string> running_;
    std::string auto_order_;
    // "Update all": the titles still to be asked for, one at a time, each
    // once its verified details have arrived.
    std::vector<std::string> update_all_;
    std::string update_asked_;
    enum class Ask
    {
        none,
        adopt,
        quit,
        disable_signatures,
        store_update,
        replace,
        update_mode,   // ask_id_ is the app: update over its folder, or install clean
        remove_catalog // ask_id_ is the catalog's name
    } ask_ = Ask::none;
    enum class StoreOffer
    {
        none,
        waiting, // for the store's own details (the release notes) and a quiet screen
        asked,
        done
    } store_offer_ = StoreOffer::none;
    std::string store_offer_version_;
    catalog::Entry store_offer_release_;
    float store_offer_wait_ = 0.0f;
    bool store_offer_detail_asked_ = false, store_offer_notes_ = false, notes_open_ = false;
    bool store_update_wanted_ = false; // "Update now" was chosen: ordered once it can be
    float store_update_wait_ = 0.0f;
    hui::ui::TextView notes_;
    void open_store_offer(hui::ui::Feedback &feedback);
    void start_store_update();
    // Uninstalling is a hold, not a question: the button fills while it is held.
    hui::ui::HoldButton hold_;
    bool chime_ = false; // a job finished well: its toast plays the completion sound
    bool intro_on_ = false, intro_leaving_ = false;
    float intro_clock_ = 0.0f, intro_leave_ = 0.0f;
    void draw_intro(const hui::ui::Fonts &fonts);
    std::string ask_id_;
    bool fresh_catalog_ = false;
    std::vector<hui::tween::Spring> appear_;
    bool installer_ = false, guard_ = false;
    std::string installer_reason_ = "Installing is not switched on in this build";
    std::string install_location_;
    hui::gfx::DrawList scene_, overlay_;
    std::vector<App> apps_;
    std::vector<std::size_t> visible_, featured_;
    std::vector<Fit> fits_;
    bool fits_stale_ = true, placed_ = false, loading_ = true;
    int counts_[kSections] = {};
    hui::gfx::Rect chips_[kSections] = {};
    hui::gfx::Rect rooms_[5] = {}; // the panel's rooms, in its top bar
    float room_size_ = 22.0f;
    std::string status_ = "Connecting to the catalog...";
    system::Inventory inventory_;
    bool inventory_ready_ = false, catalog_current_ = false;
    std::string query_;
    std::string category_; // the category a grid section is narrowed to; empty for all
    // developer_ is the key the apps are grouped by (developer_key); developer_name_ is what the
    // header says, the author's name on the app the page was opened from.
    std::string developer_, developer_name_, developer_link_, developer_qr_link_;
    bool developer_support_ = false; // the link is a place to support them
    std::uint32_t developer_qr_ = 0;
    void close_developer();
    std::string qr_id_;
    std::uint32_t qr_texture_ = 0, coming_soon_art_ = 0;
    int qr_width_ = 0;
    Sort sort_ = Sort::name;

    Zone zone_ = Zone::grid;
    bool focus_moved_ = false; // the player has moved the focus in the grid since the store opened
    int section_ = 0, focus_ = 0, banner_ = 0, banner_previous_ = 0;
    int stage_pin_ = -1; // the app the stage keeps when the focus climbs from a shelf
    bool details_ = false, quit_ = false;
    // Closing the store: Circle held on the home page, a bar filling until it closes. The
    // hold must begin there, so leaving a page with Circle never runs on into closing.
    bool close_armed_ = false;
    float close_hold_ = 0.0f;
    float time_ = 0.0f, banner_clock_ = 0.0f;
    hui::tween::Spring scroll_, page_, banner_focus_, plate_;
    hui::tween::Timer banner_fade_, swap_;
    hui::ui::SpringRect ring_, chip_pill_, room_pill_;
    hui::tween::Spring ring_radius_;
    hui::ui::Pulse nudge_, press_;
    float nudge_x_ = 0.0f, nudge_y_ = 0.0f;
    std::vector<hui::tween::Spring> lift_;

    // Discover: shelves of tiles under a stage that shows one app big.
    struct Shelf
    {
        std::string title;
        int start = 0, count = 0, pos = 0;
        bool ranked = false; // "Most liked": each tile says its place
        // "Most downloaded": each tile says its place and its downloads, and keeps its likes.
        bool downloaded = false;
        hui::ui::Scroller scroll;
    };
    std::vector<Shelf> shelves_;
    bool discover() const;
    int shelf_of(int index) const;
    int stage_index() const; // the app the stage (or the dimmed backdrop) shows
    int stage_ = -1, stage_previous_ = -1;
    hui::tween::Timer stage_fade_;
    hui::ui::SpringColor tint_;
    float art_clock_ = 0.0f;
};

class Fonts
{
  public:
    bool load(hui::gfx::Renderer &renderer, const std::string &assets);
    // The faces for Japanese (Noto Sans CJK JP for the regular, semibold and title faces; the
    // rest as the others). They are loaded when the store first speaks Japanese, not before.
    bool load_japanese(hui::gfx::Renderer &renderer, const std::string &assets);
    bool has_japanese() const
    {
        return japanese_loaded_;
    }
    // The faces for Simplified Chinese (Noto Sans CJK SC, the same three faces), likewise.
    bool load_chinese(hui::gfx::Renderer &renderer, const std::string &assets);
    bool has_chinese() const
    {
        return chinese_loaded_;
    }
    // What the screen is drawn with: the Japanese or Chinese faces while the store speaks one of
    // them.
    const hui::ui::Fonts &active() const
    {
        if (japanese_loaded_ && i18n::language() == i18n::Language::japanese)
            return japanese;
        if (chinese_loaded_ && i18n::language() == i18n::Language::chinese)
            return chinese;
        return refs;
    }
    hui::ui::Fonts refs;
    hui::ui::Fonts japanese;
    hui::ui::Fonts chinese;

  private:
    hui::gfx::Font faces_[6];
    hui::gfx::Font japanese_faces_[3];
    hui::gfx::Font chinese_faces_[3];
    bool japanese_loaded_ = false;
    bool chinese_loaded_ = false;
};

} // namespace store
