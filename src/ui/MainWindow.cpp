#include "jamtui/ui/MainWindow.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <ftxui/component/component.hpp>
#include <ftxui/component/component_options.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/mouse.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>

#include "Theme.hpp"
#include "Visuals.hpp"
#include "jamtui/core/library.hpp"
#include "jamtui/core/lyrics.hpp"
#include "jamtui/core/time_format.hpp"

namespace jamtui::ui {
namespace {

using namespace ftxui;
using Clock = std::chrono::steady_clock;

constexpr std::chrono::seconds kSeekStep{5};
constexpr std::chrono::milliseconds kFrameInterval{50};  // ~20 fps while the visualiser moves
constexpr std::chrono::milliseconds kDoubleClick{400};
constexpr std::chrono::seconds kToastTime{3};

constexpr std::size_t kBands = 48;         // spectrum resolution (the UI merges them to fit the width)
constexpr float kBarFallPerSecond = 2.5f;  // a bar falls from full to zero in 0.4 s
constexpr float kPeakFallPerSecond = 0.6f;
constexpr int kSpectrumRows = 6;  // with the status and progress rows: as tall as the cover
constexpr int kCoverColumns = 16;  // 16x8 cells = 16x16 pixels with half blocks: roughly square
constexpr int kCoverRows = 8;

constexpr std::array<const char*, 8> kGenres{"pop",   "rock",    "jazz",    "electronic",
                                             "hip-hop", "classical", "ambient", "metal"};

// Lets the controller's callback (any thread) reach the screen safely, even after the UI is gone.
struct ScreenBridge {
    std::mutex mutex;
    ScreenInteractive* screen = nullptr;

    void poke() {
        std::lock_guard lock(mutex);
        if (screen) screen->PostEvent(Event::Custom);
    }
    void set(ScreenInteractive* s) {
        std::lock_guard lock(mutex);
        screen = s;
    }
};

const char* repeatLabel(RepeatMode mode) {
    switch (mode) {
        case RepeatMode::Off: return "Powtarzanie: wyłączone";
        case RepeatMode::All: return "Powtarzanie: wszystkie";
        case RepeatMode::One: return "Powtarzanie: jeden utwór";
    }
    return "";
}

std::string sortLabel(SortKey key, bool descending) {
    if (key == SortKey::None) return "Sortowanie: brak";
    const char* name = key == SortKey::Artist ? "wykonawca" : key == SortKey::Title ? "tytuł" : "czas";
    return std::string{"Sortowanie: "} + name + (descending ? " ↓" : " ↑");
}

SortKey nextSortKey(SortKey key) {
    switch (key) {
        case SortKey::None: return SortKey::Artist;
        case SortKey::Artist: return SortKey::Title;
        case SortKey::Title: return SortKey::Duration;
        case SortKey::Duration: return SortKey::None;
    }
    return SortKey::None;
}

Color stateColor(const PlayerState& state, const Theme& theme) {
    return std::visit(Overloaded{[&](const Playing&) { return theme.playing; },
                                 [&](const Paused&) { return theme.paused; },
                                 [&](const Loading&) { return theme.loading; },
                                 [&](const Failed&) { return theme.failed; },
                                 [&](const Stopped&) { return theme.text; }},
                      state);
}

// What an entry of the "Moje" (library) tab does.
struct LibraryEntry {
    enum class Kind { Favorites, History, Playlist, NewPlaylist } kind;
    std::string playlist;
};

}  // namespace

struct MainWindow::Impl {
    explicit Impl(std::shared_ptr<AppController> c) : controller(std::move(c)) {}

    std::shared_ptr<AppController> controller;
    std::shared_ptr<ScreenBridge> bridge = std::make_shared<ScreenBridge>();

    // State owned by the widgets
    std::string searchText;
    int searchCursor = 0;  // kept at the end of a preset query, so the first arrow key leaves the field
    int searchHistoryPos = -1;  // -1: not browsing the recent searches (↑/↓ in the search field)
    std::string searchDraft;    // what was typed before ↑ was pressed
    std::string filterText;
    int tabIndex = 0;  // left panel: 0 Gatunki, 1 Moje, 2 Radio
    int leftFocus = 1;  // 0 = tab bar, 1 = the menu below it
    int genreIndex = 0;
    int libraryIndex = 0;
    int radioIndex = 0;
    int trackIndex = 0;
    int volume = 70;
    bool showHelp = false;
    bool showLyrics = false;

    std::vector<std::string> tabs{"Gatunki", "Moje", "Radio"};
    std::vector<std::string> genres{kGenres.begin(), kGenres.end()};
    std::vector<std::string> libraryRows;  // rebuilt every frame from the library
    std::vector<LibraryEntry> libraryEntries;
    std::vector<Track> radioPresets;
    std::vector<std::string> radioRows;
    std::vector<std::string> rows;  // rebuilt every frame from Snapshot::visible
    Snapshot snap;

    // Dialogs (a second Modal): new playlist name, or "add the track to which playlist?".
    bool dialogShown = false;
    int dialogTab = 0;  // 0 = name input, 1 = playlist picker
    std::string newPlaylistName;
    std::optional<Track> pendingTrack;  // the track to add once the playlist is chosen/created
    std::vector<std::string> pickerRows;
    int pickerIndex = 0;
    Component nameInput;
    Component pickerMenu;
    std::string pendingDelete;  // playlist waiting for a second `x` to be deleted
    Clock::time_point pendingDeleteUntil{};

    // Look
    std::size_t themeIndex = 0;
    bool showSpectrum = true;
    bool showCover = true;
    std::function<void(const std::string&)> onThemeChange;
    std::string toast;  // short note in the header ("Motyw: ocean"), replaces the status message
    Clock::time_point toastUntil{};
    std::string shuffleButton = " Losowo ";

    // Visualiser: smoothed bars and their falling peaks, updated every frame.
    std::vector<float> bars = std::vector<float>(kBands, 0.0f);
    std::vector<float> peaks = std::vector<float>(kBands, 0.0f);
    Clock::time_point lastFrame = Clock::now();

    // Mouse: where things were drawn in the last frame (filled by ftxui::reflect).
    Box progressBox;
    Box bottomBox;
    Box coverBox;
    Box tracksBox;
    Box leftMenuBox;
    Clock::time_point lastClick{};
    int lastClickX = -1;
    int lastClickY = -1;

    // Animation: while the visualiser moves (or a toast is shown) this thread asks for a new
    // frame every 50 ms. Declared last, so it stops before the members it uses are destroyed.
    std::atomic<bool> animate{false};
    std::jthread animator;

    [[nodiscard]] const Theme& theme() const { return allThemes()[themeIndex]; }

    // Secondary text: the terminal's `dim` attribute in the default theme, a theme colour otherwise.
    [[nodiscard]] Element dimmed(Element e) const {
        return theme().dim == Color::Default ? std::move(e) | dim : std::move(e) | color(theme().dim);
    }
    [[nodiscard]] Element line() const {
        return theme().border == Color::Default ? separator() : separator() | color(theme().border);
    }
    [[nodiscard]] Decorator frameBorder() const {
        return theme().border == Color::Default ? Decorator{border} : borderStyled(theme().border);
    }

    void showToast(std::string text) {
        toast = std::move(text);
        toastUntil = Clock::now() + kToastTime;
    }

    // A new result list starts unfiltered; an old filter could otherwise hide every new track.
    void clearFilter() {
        filterText.clear();
        controller->setFilter({});
    }

    void cycleTheme() {
        themeIndex = (themeIndex + 1) % allThemes().size();
        const std::string name{theme().name};
        showToast("Motyw: " + name);
        if (onThemeChange) onThemeChange(name);
    }

    // The track the letter shortcuts (f, a, x) act on: the one under the cursor, else the playing one.
    [[nodiscard]] std::optional<Track> selectedTrack() const {
        if (!snap.visible.empty() && trackIndex >= 0 && static_cast<std::size_t>(trackIndex) < snap.visible.size()) {
            return snap.visible[static_cast<std::size_t>(trackIndex)];
        }
        return snap.nowPlaying;
    }

    // Menu entries in theme colours: the cursor gets the accent background, the selected entry
    // accent text, and the playing track (♪) the "playing" colour.
    MenuEntryOption entryStyle() {
        MenuEntryOption option;
        option.transform = [this](const EntryState& s) {
            auto e = text(s.label);
            if (s.focused) return e | bgcolor(theme().accent) | color(theme().onAccent) | bold;
            if (s.active) return e | color(theme().accent) | bold;
            if (s.label.starts_with("♪")) return e | color(theme().playing);
            return e;
        };
        return option;
    }

    // Text fields in theme colours (FTXUI's default paints them white, unreadable on "light").
    void styleInput(InputOption& option) {
        option.transform = [this](InputState state) {
            const Theme& t = theme();
            if (t.paintBackground) state.element |= color(t.text);
            if (state.is_placeholder) state.element = dimmed(std::move(state.element));
            if (state.focused) {
                state.element |= t.paintBackground ? bgcolor(t.border) : inverted;
            } else if (state.hovered) {
                state.element |= bgcolor(t.paintBackground ? t.border : Color::GrayDark);
            }
            return state.element;
        };
    }

    // Nothing may PostEvent() while FTXUI tears its event queue down after Exit() (ThreadSanitizer
    // caught the controller callback and the animator doing that): detach both first.
    void quit(ScreenInteractive& screen) {
        bridge->set(nullptr);
        animator = {};  // request_stop() + join()
        screen.Exit();
    }

    void startAnimator() {
        animator = std::jthread([this, screenBridge = bridge](std::stop_token stop) {
            std::mutex m;
            std::condition_variable_any wake;
            std::unique_lock lock(m);
            while (!stop.stop_requested()) {
                // Sleeps 50 ms, but wakes up at once when stop is requested (jthread + stop_token).
                wake.wait_for(lock, stop, kFrameInterval, [] { return false; });
                if (!stop.stop_requested() && animate.load(std::memory_order_relaxed)) screenBridge->poke();
            }
        });
    }

    void updateSpectrum() {
        const auto now = Clock::now();
        const float dt = std::clamp(std::chrono::duration<float>(now - lastFrame).count(), 0.0f, 0.5f);
        lastFrame = now;

        const auto fresh = showSpectrum ? controller->spectrum(kBands) : std::vector<float>(kBands, 0.0f);
        bool moving = false;
        for (std::size_t i = 0; i < kBands; ++i) {
            bars[i] = std::max(fresh[i], bars[i] - dt * kBarFallPerSecond);
            peaks[i] = std::max(bars[i], peaks[i] - dt * kPeakFallPerSecond);
            moving = moving || peaks[i] > 0.0f;
        }
        const bool playing = std::holds_alternative<Playing>(snap.state);
        // Synced lyrics also need frames: the highlighted line moves with the music.
        const bool lyricsMoving = showLyrics && playing && snap.lyrics && snap.lyrics->synced;
        animate = (showSpectrum && (playing || moving)) || lyricsMoving || now < toastUntil;
    }

    Element coverPanel() const {
        Element art;
        if (snap.cover && !snap.cover->empty()) {
            art = pixelArt(*snap.cover, kCoverColumns, kCoverRows);
        } else {
            const bool live = snap.nowPlaying && snap.nowPlaying->live;
            const bool loading = snap.nowPlaying.has_value();
            art = vbox({filler(), text(live ? "((•))" : "♪") | bold | hcenter | color(theme().accent),
                        dimmed(text(live ? "na żywo" : loading ? "okładka..." : "JamTUI")) | hcenter, filler()});
        }
        return art | size(WIDTH, EQUAL, kCoverColumns) | size(HEIGHT, EQUAL, kCoverRows);
    }

    // --- the user's lists -----------------------------------------------------

    void rebuildLibraryRows() {
        libraryRows.clear();
        libraryEntries.clear();
        const Library empty;
        const Library& lib = snap.library ? *snap.library : empty;
        libraryRows.push_back("★ Ulubione (" + std::to_string(lib.favorites.size()) + ")");
        libraryEntries.push_back({LibraryEntry::Kind::Favorites, {}});
        libraryRows.push_back("⏱ Historia (" + std::to_string(lib.history.size()) + ")");
        libraryEntries.push_back({LibraryEntry::Kind::History, {}});
        for (const auto& [name, tracks] : lib.playlists) {
            libraryRows.push_back("♫ " + name + " (" + std::to_string(tracks.size()) + ")");
            libraryEntries.push_back({LibraryEntry::Kind::Playlist, name});
        }
        libraryRows.push_back("+ Nowa playlista");
        libraryEntries.push_back({LibraryEntry::Kind::NewPlaylist, {}});
        libraryIndex = std::clamp(libraryIndex, 0, static_cast<int>(libraryRows.size()) - 1);
    }

    void openLibraryEntry() {
        const auto& entry = libraryEntries[static_cast<std::size_t>(libraryIndex)];
        clearFilter();
        switch (entry.kind) {
            case LibraryEntry::Kind::Favorites: controller->showFavorites(); break;
            case LibraryEntry::Kind::History: controller->showHistory(); break;
            case LibraryEntry::Kind::Playlist: controller->showPlaylist(entry.playlist); break;
            case LibraryEntry::Kind::NewPlaylist: openNameDialog(std::nullopt); break;
        }
    }

    void playRadioPreset() {
        const auto index = static_cast<std::size_t>(radioIndex);
        if (index >= radioPresets.size()) {  // the last entry: search Radio Browser instead
            controller->useSource("radio");
            searchText.clear();
            searchCursor = 0;
            showToast("Wpisz nazwę stacji w polu Szukaj, gatunki szukają stacji po tagu");
            return;
        }
        clearFilter();
        controller->showTracks("Radio: stacje z Krakowa", radioPresets);
        controller->playVisible(index);
    }

    void openNameDialog(std::optional<Track> track) {
        pendingTrack = std::move(track);
        newPlaylistName.clear();
        dialogTab = 0;
        dialogShown = true;
        nameInput->TakeFocus();
    }

    void openPickerDialog(Track track) {
        pickerRows.clear();
        if (snap.library) {
            for (const auto& [name, tracks] : snap.library->playlists) pickerRows.push_back("♫ " + name);
        }
        pickerRows.push_back("+ Nowa playlista...");
        pickerIndex = 0;
        pendingTrack = std::move(track);
        dialogTab = 1;
        dialogShown = true;
        pickerMenu->TakeFocus();
    }

    void closeDialog() {
        dialogShown = false;
        pendingTrack.reset();
    }

    void confirmName() {
        if (newPlaylistName.empty()) return;
        if (controller->createPlaylist(newPlaylistName) && pendingTrack) {
            controller->addToPlaylist(newPlaylistName, *pendingTrack);
        }
        closeDialog();
    }

    void confirmPicker() {
        const auto index = static_cast<std::size_t>(pickerIndex);
        if (index + 1 >= pickerRows.size()) {  // "+ Nowa playlista..."
            auto track = pendingTrack;
            openNameDialog(std::move(track));
            return;
        }
        const std::string name = pickerRows[index].substr(std::string_view{"♫ "}.size());
        if (pendingTrack) controller->addToPlaylist(name, *pendingTrack);
        closeDialog();
    }

    // `x`: removes the selected track from the shown favourites/playlist/history, or (in the
    // "Moje" tab) deletes the selected playlist after a second press.
    void removeSelected(bool libraryMenuFocused) {
        if (libraryMenuFocused) {
            const auto& entry = libraryEntries[static_cast<std::size_t>(libraryIndex)];
            if (entry.kind != LibraryEntry::Kind::Playlist) return;
            if (pendingDelete == entry.playlist && Clock::now() < pendingDeleteUntil) {
                controller->deletePlaylist(entry.playlist);
                pendingDelete.clear();
            } else {
                pendingDelete = entry.playlist;
                pendingDeleteUntil = Clock::now() + kToastTime;
                showToast("Naciśnij x jeszcze raz, aby usunąć playlistę " + entry.playlist);
            }
            return;
        }
        if (snap.list == ListKind::Search || snap.list == ListKind::Custom) {
            showToast("x usuwa utwory z ulubionych, playlist i historii");
            return;
        }
        if (auto track = selectedTrack(); track && !snap.visible.empty()) controller->removeFromShownList(*track);
    }

    // ↑/↓ in the search field walk through the recent searches.
    bool browseSearchHistory(bool older) {
        if (!snap.library || snap.library->searches.empty()) return false;
        const auto& searches = snap.library->searches;
        if (older) {
            if (searchHistoryPos + 1 >= static_cast<int>(searches.size())) return true;  // the oldest one
            if (searchHistoryPos < 0) searchDraft = searchText;
            ++searchHistoryPos;
        } else {
            if (searchHistoryPos < 0) return false;  // not browsing: ↓ leaves the field as usual
            --searchHistoryPos;
        }
        searchText = searchHistoryPos < 0 ? searchDraft : searches[static_cast<std::size_t>(searchHistoryPos)];
        searchCursor = static_cast<int>(searchText.size());
        return true;
    }

    // --- mouse ----------------------------------------------------------------

    // Wheel over the player = volume, click on the progress bar = seek, click on the cover =
    // play/pause, double click on a track = play it, on a left-panel entry = open it.
    bool onMouse(Event event) {
        if (showHelp || dialogShown) return false;
        const Mouse& m = event.mouse();

        if ((m.button == Mouse::WheelUp || m.button == Mouse::WheelDown) && bottomBox.Contain(m.x, m.y)) {
            controller->setVolume(snap.volume + (m.button == Mouse::WheelUp ? 5 : -5));
            return true;
        }
        if (m.button != Mouse::Left || m.motion != Mouse::Pressed) return false;

        if (progressBox.Contain(m.x, m.y) && snap.length.count() > 0) {
            const int width = std::max(1, progressBox.x_max - progressBox.x_min);
            const double fraction = std::clamp(static_cast<double>(m.x - progressBox.x_min) / width, 0.0, 1.0);
            controller->seekTo(std::chrono::milliseconds{static_cast<long long>(fraction * static_cast<double>(snap.length.count()))});
            return true;
        }
        if (showCover && coverBox.Contain(m.x, m.y)) {
            controller->togglePause();
            return true;
        }

        const auto now = Clock::now();
        const bool doubleClick = now - lastClick < kDoubleClick && m.x == lastClickX && m.y == lastClickY;
        lastClick = doubleClick ? Clock::time_point{} : now;  // a third click starts over
        lastClickX = m.x;
        lastClickY = m.y;
        if (!doubleClick) return false;  // the menu selects the entry on the first click

        if (!showLyrics && tracksBox.Contain(m.x, m.y) && !snap.visible.empty()) {
            controller->playVisible(static_cast<std::size_t>(trackIndex));
            return true;
        }
        if (leftMenuBox.Contain(m.x, m.y)) {
            openLeftEntry();
            return true;
        }
        return false;
    }

    void openLeftEntry() {
        switch (tabIndex) {
            case 0:
                clearFilter();
                controller->browse(genres[static_cast<std::size_t>(genreIndex)]);
                break;
            case 1: openLibraryEntry(); break;
            default: playRadioPreset(); break;
        }
    }

    // --- rendering helpers ----------------------------------------------------------

    Element statusRow() const {
        const Theme& t = theme();
        std::string line = statusLine(snap.state);
        if (snap.nowPlaying && snap.nowPlaying->live && !std::holds_alternative<Loading>(snap.state)) {
            const char* verb = std::holds_alternative<Paused>(snap.state) ? "Wyłączone: " : "Na żywo: ";
            line = verb + snap.nowPlaying->title;
            if (!snap.liveTitle.empty()) line += "  ♪ " + snap.liveTitle;
        }
        return text(" " + line) | color(stateColor(snap.state, t)) | bold | flex;
    }

    Element progressRow() {
        const Theme& t = theme();
        if (snap.nowPlaying && snap.nowPlaying->live) {
            return hbox(text(" ● NA ŻYWO ") | bold | color(t.failed), dimmed(text(" słuchasz od " + formatMmSs(snap.position))),
                        filler()) |
                   reflect(progressBox);
        }
        const auto progress = static_cast<float>(progressFraction(snap.position, snap.length));
        const auto time = formatMmSs(snap.position) + " / " + formatMmSs(snap.length);
        return hbox(text(" " + time + " "), gauge(progress) | flex | color(t.progress) | reflect(progressBox));
    }

    Element lyricsPane() const {
        const Theme& t = theme();
        if (!snap.nowPlaying) return vbox({filler(), dimmed(text("Nic nie gra")) | hcenter, filler()});

        const std::string who = snap.nowPlaying->live
                                    ? (snap.liveTitle.empty() ? snap.nowPlaying->title : snap.liveTitle)
                                    : snap.nowPlaying->artist + " - " + snap.nowPlaying->title;
        Elements lines;
        lines.push_back(text(" Tekst: " + who) | bold | color(t.accent));
        lines.push_back(line());
        if (!snap.lyrics) {
            lines.push_back(dimmed(text(" " + (snap.lyricsStatus.empty() ? std::string{"Szukam tekstu..."} : snap.lyricsStatus))));
            return vbox(std::move(lines));
        }
        if (snap.lyrics->instrumental) {
            lines.push_back(dimmed(text(" (utwór instrumentalny)")));
            return vbox(std::move(lines));
        }

        const auto active = activeLine(*snap.lyrics, snap.position);
        Elements body;
        for (std::size_t i = 0; i < snap.lyrics->lines.size(); ++i) {
            const auto& entry = snap.lyrics->lines[i];
            auto row = text(" " + (entry.text.empty() ? std::string{"♪"} : entry.text));
            if (active && i == *active) {
                row = row | bold | color(t.accent) | focus;  // `focus` makes the frame scroll to it
            } else if (snap.lyrics->synced) {
                row = dimmed(std::move(row));
            }
            body.push_back(std::move(row));
        }
        Element text = vbox(std::move(body)) | vscroll_indicator | yframe | flex;
        lines.push_back(std::move(text));
        if (!snap.lyrics->synced) {
            lines.push_back(dimmed(paragraph(" Bez synchronizacji (fragment 30 s albo radio): tekst nie podąża za muzyką.")));
        }
        return vbox(std::move(lines));
    }

    std::string listHeader() const {
        switch (snap.list) {
            case ListKind::Favorites: return "★ Ulubione";
            case ListKind::History: return "⏱ Historia";
            case ListKind::Playlist: return "♫ " + snap.listName;
            case ListKind::Custom: return snap.listName;
            case ListKind::Search: break;
        }
        return {};
    }

    Component build(ScreenInteractive& screen) {
        InputOption searchOpt;
        searchOpt.placeholder = "Szukaj (Enter, ↑ ostatnie)...";
        searchOpt.multiline = false;
        styleInput(searchOpt);
        searchOpt.cursor_position = &searchCursor;  // FTXUI v6 defaults to multiline: Enter would add "\n" to the query
        searchOpt.on_change = [this] { searchHistoryPos = -1; };
        searchOpt.on_enter = [this] {
            searchHistoryPos = -1;
            clearFilter();
            controller->search(searchText);
        };
        auto search = Input(&searchText, searchOpt);

        InputOption filterOpt;
        filterOpt.placeholder = "Filtr lokalny...";
        filterOpt.multiline = false;
        styleInput(filterOpt);
        filterOpt.on_change = [this] { controller->setFilter(filterText); };
        auto filter = Input(&filterText, filterOpt);

        auto tabToggle = Toggle(&tabs, &tabIndex);

        MenuOption genreOpt;
        genreOpt.entries = &genres;
        genreOpt.selected = &genreIndex;
        genreOpt.entries_option = entryStyle();
        genreOpt.on_enter = [this] { openLeftEntry(); };
        auto genreMenu = Menu(genreOpt);

        MenuOption libraryOpt;
        libraryOpt.entries = &libraryRows;
        libraryOpt.selected = &libraryIndex;
        libraryOpt.entries_option = entryStyle();
        libraryOpt.on_enter = [this] { openLibraryEntry(); };
        auto libraryMenu = Menu(libraryOpt);

        MenuOption radioOpt;
        radioOpt.entries = &radioRows;
        radioOpt.selected = &radioIndex;
        radioOpt.entries_option = entryStyle();
        radioOpt.on_enter = [this] { playRadioPreset(); };
        auto radioMenu = Menu(radioOpt);

        auto leftTabs = Container::Tab({genreMenu, libraryMenu, radioMenu}, &tabIndex);
        // The menu, not the tab bar, gets the focus when moving into the left panel (↑ reaches the tabs).
        auto leftPanel = Container::Vertical({tabToggle, leftTabs}, &leftFocus);

        MenuOption trackOpt;
        trackOpt.entries = &rows;
        trackOpt.selected = &trackIndex;
        trackOpt.entries_option = entryStyle();
        trackOpt.on_enter = [this] {
            if (!snap.visible.empty()) controller->playVisible(static_cast<std::size_t>(trackIndex));
        };
        auto tracks = Menu(trackOpt);

        auto volumeSlider = Slider(SliderOption<int>{.value = &volume,
                                                     .min = 0,
                                                     .max = 100,
                                                     .increment = 5,
                                                     .on_change = [this] { controller->setVolume(volume); }});

        auto prev = Button(" |< ", [this] { controller->previous(); }, ButtonOption::Ascii());
        auto play = Button(" Play/Pause ", [this] { controller->togglePause(); }, ButtonOption::Ascii());
        auto next = Button(" >| ", [this] { controller->next(); }, ButtonOption::Ascii());
        auto back = Button(" <<5s ", [this] { controller->seekBy(-kSeekStep); }, ButtonOption::Ascii());
        auto forward = Button(" 5s>> ", [this] { controller->seekBy(kSeekStep); }, ButtonOption::Ascii());
        auto stop = Button(" Stop ", [this] { controller->stop(); }, ButtonOption::Ascii());
        auto repeat = Button(" Powtarzaj ", [this] { controller->cycleRepeat(); }, ButtonOption::Ascii());
        auto shuffle = Button(&shuffleButton, [this] { controller->toggleShuffle(); }, ButtonOption::Ascii());

        auto controls = Container::Horizontal({prev, back, play, forward, next, stop, repeat, shuffle, volumeSlider});
        auto center = Container::Vertical({search, filter, tracks});
        auto layout = Container::Horizontal({leftPanel, center});
        auto all = Container::Vertical({layout, controls});

        auto view = Renderer(all, [=, this] {
            snap = controller->snapshot();
            volume = snap.volume;
            rebuildRows();
            rebuildLibraryRows();
            updateSpectrum();
            shuffleButton = snap.shuffle ? " Losowo ✓ " : " Losowo ";
            const Theme& t = theme();

            Element leftMenu = tabIndex == 0 ? genreMenu->Render() : tabIndex == 1 ? libraryMenu->Render() : radioMenu->Render();
            auto left = vbox({tabToggle->Render() | color(t.accent), line(),
                              leftMenu | vscroll_indicator | frame | flex | reflect(leftMenuBox), line(),
                              dimmed(text(repeatLabel(snap.repeat))),
                              dimmed(text(snap.shuffle ? "Losowo: włączone" : "Losowo: wyłączone")),
                              dimmed(text(sortLabel(snap.sort, snap.descending)))}) |
                        size(WIDTH, EQUAL, 26);

            Element listArea;
            if (showLyrics) {
                listArea = lyricsPane() | flex;
            } else {
                Elements parts;
                if (const auto title = listHeader(); !title.empty()) {
                    parts.push_back(text(" " + title + "  ") | bold | color(t.accent));
                }
                parts.push_back(tracks->Render() | vscroll_indicator | yframe | flex | reflect(tracksBox));
                listArea = vbox(std::move(parts)) | flex;
            }
            auto middle = vbox({hbox(text(" Szukaj: "), search->Render() | flex),
                                hbox(text(" Filtr:  "), filter->Render() | flex), line(), listArea}) |
                          flex;

            Elements info;
            info.push_back(statusRow());
            if (showSpectrum) {
                info.push_back(spectrumBars(bars, peaks, t.spectrumLow, t.spectrumMid, t.spectrumHigh,
                                            t.dim == Color::Default ? Color::GrayDark : t.dim) |
                               size(HEIGHT, EQUAL, kSpectrumRows));
            } else {
                info.push_back(filler());
            }
            info.push_back(progressRow());
            Element nowPlaying = vbox(std::move(info)) | flex;
            if (showCover) nowPlaying = hbox({coverPanel() | reflect(coverBox), line(), nowPlaying});
            // The buttons get the full width, under the cover.
            auto buttons = hbox(prev->Render(), back->Render(), play->Render(), forward->Render(), next->Render(),
                                stop->Render(), repeat->Render(), shuffle->Render(), filler(), text(" Głośność "),
                                forceColor(volumeSlider->Render(), t.accent) | size(WIDTH, EQUAL, 12),
                                text(" " + std::to_string(snap.volume) + "% "));
            Element bottom = vbox({nowPlaying, buttons});

            const bool toastOn = Clock::now() < toastUntil;
            auto header = hbox(text(" JamTUI ") | bold | bgcolor(t.accent) | color(t.onAccent),
                               text(" źródło: " + snap.source + (snap.sourceCount > 1 ? " (F9 zmień)  " : "  ")),
                               // The message gives way (is clipped) when the row is too narrow.
                               (toastOn ? text(toast) | bold | color(t.accent)
                                        : dimmed(text(snap.busy ? "szukam..." : snap.message))) |
                                   xflex_shrink,
                               filler(), text("  "), dimmed(text("F1/? pomoc  F10/q wyjście ")));

            auto root = vbox({header, hbox({left, line(), middle}) | flex, line(), bottom | reflect(bottomBox)}) |
                        frameBorder();
            if (t.paintBackground) root = root | color(t.text) | bgcolor(t.background);
            return root;
        });

        auto help = Renderer([this] {
            const Theme& t = theme();
            auto pane = vbox({text(" Pomoc JamTUI ") | bold | hcenter | color(t.accent), line(),
                              text("Strzałki / Tab       poruszanie się między panelami"),
                              text("1 / 2 / 3            zakładki: Gatunki / Moje / Radio"),
                              text("Enter (lewy panel)   gatunek, lista z biblioteki, stacja radiowa"),
                              text("Enter (szukaj)       wyszukaj; ↑ / ↓ = ostatnie wyszukiwania"),
                              text("Filtr                lokalne zawężanie listy wyników"),
                              text("Enter (lista)        odtwórz utwór (cała lista = kolejka)"),
                              line(),
                              text("F2  / spacja         odtwarzaj / pauza (radio: wyłącz / włącz)"),
                              text("F3  / p   F4 / n     poprzedni / następny"),
                              text("Ctrl+← →  / , .      przewiń o 5 s do tyłu / do przodu"),
                              text("F5  / r              powtarzanie: wył. -> wszystkie -> jeden"),
                              text("m                    losowa kolejność (shuffle)"),
                              text("F6  / s              stop"),
                              text("F7  / o   F8 / d     sortowanie / kierunek sortowania"),
                              text("F9  / z              zmień źródło: Jamendo / Deezer / Radio"),
                              line(),
                              text("f                    dodaj do ulubionych / usuń z ulubionych"),
                              text("a                    dodaj utwór do playlisty"),
                              text("x                    usuń z listy (2x x w zakładce Moje: playlistę)"),
                              text("l                    tekst piosenki (lrclib.net)"),
                              text("v / c / t            widmo / okładka / następny motyw"),
                              text("F1  / ?              ta pomoc"),
                              text("F10 / q, Ctrl+C      wyjście"),
                              line(),
                              text("Mysz: klik na pasku postępu = przewiń, kółko nad"),
                              text("odtwarzaczem = głośność, klik na okładce = pauza,"),
                              text("podwójny klik na utworze lub w lewym panelu = otwórz."),
                              line(),
                              dimmed(text("Litery działają, gdy kursor nie stoi w polu Szukaj/Filtr.")),
                              dimmed(text("F1, ? lub Esc zamyka to okno"))}) |
                        frameBorder() | size(WIDTH, GREATER_THAN, 66) | clear_under;
            if (t.paintBackground) pane = pane | color(t.text) | bgcolor(t.background);
            return pane;
        });

        // Dialogs: a name for a new playlist, or the playlist to add a track to.
        InputOption nameOpt;
        nameOpt.placeholder = "nazwa playlisty";
        nameOpt.multiline = false;
        styleInput(nameOpt);
        nameOpt.on_enter = [this] { confirmName(); };
        nameInput = Input(&newPlaylistName, nameOpt);
        MenuOption pickerOpt;
        pickerOpt.entries = &pickerRows;
        pickerOpt.selected = &pickerIndex;
        pickerOpt.entries_option = entryStyle();
        pickerOpt.on_enter = [this] { confirmPicker(); };
        pickerMenu = Menu(pickerOpt);
        auto dialogBody = Container::Tab({nameInput, pickerMenu}, &dialogTab);
        auto dialog = Renderer(dialogBody, [this] {
            const Theme& t = theme();
            const std::string what = pendingTrack ? pendingTrack->title : std::string{};
            Element body;
            if (dialogTab == 0) {
                body = vbox({text(" Nowa playlista ") | bold | color(t.accent),
                             what.empty() ? text("") : dimmed(text(" z utworem: " + what)), line(),
                             hbox(text(" Nazwa: "), nameInput->Render() | flex)});
            } else {
                body = vbox({text(" Dodaj do playlisty ") | bold | color(t.accent), dimmed(text(" " + what)), line(),
                             pickerMenu->Render() | vscroll_indicator | frame | size(HEIGHT, LESS_THAN, 12)});
            }
            auto pane = vbox({body, line(), dimmed(text(" Enter = OK, Esc = anuluj"))}) | frameBorder() |
                        size(WIDTH, GREATER_THAN, 44) | clear_under;
            if (t.paintBackground) pane = pane | color(t.text) | bgcolor(t.background);
            return pane;
        });

        // Keys are caught around the Modals: while one is open, Modal sends events only to it,
        // so a handler on `view` would never see F1/Esc and the window could not be closed.
        // Every action has an F-key and a letter: some terminals (e.g. the one in VS Code) keep F1 and
        // other F-keys for themselves. Letters only count when the cursor is not in a text field.
        auto withModals = Modal(Modal(view, help, &showHelp), dialog, &dialogShown);
        auto withKeys = CatchEvent(withModals, [this, &screen, search, filter, libraryMenu](const Event& e) {
            if (e.is_mouse()) return onMouse(e);
            if (dialogShown) {  // the dialog gets every key; Esc closes it
                if (e == Event::Escape) {
                    closeDialog();
                    return true;
                }
                return false;
            }

            const bool typing = search->Focused() || filter->Focused();
            const auto key = [&](const Event& fkey, const char* letter) {
                return e == fkey || (!typing && e == Event::Character(letter));
            };
            const auto letter = [&](const char* text) { return !typing && e == Event::Character(text); };

            if (search->Focused() && (e == Event::ArrowUp || e == Event::ArrowDown)) {
                if (browseSearchHistory(e == Event::ArrowUp)) return true;
            }
            if (key(Event::F1, "?")) { showHelp = !showHelp; return true; }
            if (showHelp && e == Event::Escape) { showHelp = false; return true; }
            if (key(Event::F2, " ")) { controller->togglePause(); return true; }
            if (key(Event::F3, "p")) { controller->previous(); return true; }
            if (key(Event::F4, "n")) { controller->next(); return true; }
            if (key(Event::F5, "r")) { controller->cycleRepeat(); return true; }
            if (key(Event::F6, "s")) { controller->stop(); return true; }
            if (key(Event::F7, "o")) { controller->setSort(nextSortKey(snap.sort), snap.descending); return true; }
            if (key(Event::F8, "d")) { controller->setSort(snap.sort, !snap.descending); return true; }
            if (key(Event::F9, "z")) {
                clearFilter();
                controller->cycleSource();
                return true;
            }
            if (letter("m")) { controller->toggleShuffle(); return true; }
            if (letter("f")) {
                if (auto track = selectedTrack()) controller->toggleFavorite(*track);
                return true;
            }
            if (letter("a")) {
                if (auto track = selectedTrack()) openPickerDialog(std::move(*track));
                return true;
            }
            if (letter("x") || (!typing && e == Event::Delete)) {
                removeSelected(libraryMenu->Focused());
                return true;
            }
            if (letter("l")) {
                showLyrics = !showLyrics;
                controller->wantLyrics(showLyrics);
                return true;
            }
            if (letter("1") || letter("2") || letter("3")) {
                tabIndex = e.character()[0] - '1';
                return true;
            }
            if (letter("v")) {
                showSpectrum = !showSpectrum;
                showToast(showSpectrum ? "Widmo: włączone" : "Widmo: wyłączone");
                return true;
            }
            if (letter("c")) {
                showCover = !showCover;
                showToast(showCover ? "Okładka: włączona" : "Okładka: wyłączona");
                return true;
            }
            if (letter("t")) { cycleTheme(); return true; }
            // Ctrl+arrows seek everywhere (they win over the word jump inside the text fields).
            if (e == Event::ArrowLeftCtrl || letter(",")) { controller->seekBy(-kSeekStep); return true; }
            if (e == Event::ArrowRightCtrl || letter(".")) { controller->seekBy(kSeekStep); return true; }
            if (key(Event::F10, "q") || e == Event::CtrlC) {
                quit(screen);
                return true;
            }
            return false;
        });

        search->TakeFocus();
        return withKeys;
    }

    void rebuildRows() {
        rows.clear();
        rows.reserve(snap.visible.size());
        const Track* playing = snap.nowPlaying ? &*snap.nowPlaying : nullptr;
        for (const auto& t : snap.visible) {
            const bool isPlaying = playing != nullptr && sameTrack(t, *playing);
            const bool favourite = snap.library && snap.library->isFavorite(t);
            std::string row = isPlaying ? "♪" : " ";
            row += favourite ? "★ " : "  ";
            if (t.live) {
                row += t.title + "  (" + t.artist + ")";
            } else {
                row += t.artist + " - " + t.title + "  [" + formatMmSs(t.duration) + "]";
            }
            rows.push_back(std::move(row));
        }
        if (rows.empty()) rows.push_back(snap.list == ListKind::Search ? "(brak wyników)" : "(lista jest pusta)");
        trackIndex = std::clamp(trackIndex, 0, static_cast<int>(rows.size()) - 1);
    }
};

MainWindow::MainWindow(std::shared_ptr<AppController> controller) : impl_(std::make_unique<Impl>(std::move(controller))) {
    impl_->controller->setOnChange([bridge = impl_->bridge] { bridge->poke(); });
}

MainWindow::~MainWindow() {
    impl_->bridge->set(nullptr);
}

int MainWindow::run(const UiOptions& options) {
    impl_->themeIndex = findTheme(options.theme);
    impl_->showSpectrum = options.spectrum;
    impl_->showCover = options.cover;
    impl_->onThemeChange = options.onThemeChange;
    impl_->radioPresets = options.radioPresets;
    for (const auto& station : impl_->radioPresets) impl_->radioRows.push_back("((•)) " + station.title);
    impl_->radioRows.push_back("🔎 Szukaj stacji...");

    auto screen = ScreenInteractive::Fullscreen();  // mouse tracking is on by default
    impl_->bridge->set(&screen);

    auto root = impl_->build(screen);
    if (options.initialQuery.empty()) {
        impl_->controller->browse(kGenres[0]);
    } else {
        impl_->searchText = options.initialQuery;
        impl_->searchCursor = static_cast<int>(options.initialQuery.size());
        impl_->controller->search(options.initialQuery);
    }
    impl_->startAnimator();
    screen.Loop(root);

    impl_->animator = {};  // request_stop() + join(): no more frames for a screen that is gone
    impl_->bridge->set(nullptr);
    return 0;
}

}  // namespace jamtui::ui
