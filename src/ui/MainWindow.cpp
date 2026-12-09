#include "jamtui/ui/MainWindow.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <string>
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

}  // namespace

struct MainWindow::Impl {
    explicit Impl(std::shared_ptr<AppController> c) : controller(std::move(c)) {}

    std::shared_ptr<AppController> controller;
    std::shared_ptr<ScreenBridge> bridge = std::make_shared<ScreenBridge>();

    // State owned by the widgets
    std::string searchText;
    int searchCursor = 0;  // kept at the end of a preset query, so the first arrow key leaves the field
    std::string filterText;
    int genreIndex = 0;
    int trackIndex = 0;
    int volume = 70;
    bool showHelp = false;

    std::vector<std::string> genres{kGenres.begin(), kGenres.end()};
    std::vector<std::string> rows;  // rebuilt every frame from Snapshot::visible
    Snapshot snap;

    // Look
    std::size_t themeIndex = 0;
    bool showSpectrum = true;
    bool showCover = true;
    std::function<void(const std::string&)> onThemeChange;
    std::string toast;  // short note in the header ("Motyw: ocean"), replaces the status message
    Clock::time_point toastUntil{};

    // Visualiser: smoothed bars and their falling peaks, updated every frame.
    std::vector<float> bars = std::vector<float>(kBands, 0.0f);
    std::vector<float> peaks = std::vector<float>(kBands, 0.0f);
    Clock::time_point lastFrame = Clock::now();

    // Mouse: where things were drawn in the last frame (filled by ftxui::reflect).
    Box progressBox;
    Box bottomBox;
    Box coverBox;
    Box tracksBox;
    Box genreBox;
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
        animate = (showSpectrum && (playing || moving)) || now < toastUntil;
    }

    Element coverPanel() const {
        Element art;
        if (snap.cover && !snap.cover->empty()) {
            art = pixelArt(*snap.cover, kCoverColumns, kCoverRows);
        } else {
            const bool loading = snap.nowPlaying.has_value();
            art = vbox({filler(), text("♪") | bold | hcenter | color(theme().accent),
                        dimmed(text(loading ? "okładka..." : "JamTUI")) | hcenter, filler()});
        }
        return art | size(WIDTH, EQUAL, kCoverColumns) | size(HEIGHT, EQUAL, kCoverRows);
    }

    // Mouse: wheel over the player = volume, click on the progress bar = seek, click on the cover
    // = play/pause, double click on a track = play it, on a genre = load it.
    bool onMouse(Event event) {
        if (showHelp) return false;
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

        if (tracksBox.Contain(m.x, m.y) && !snap.visible.empty()) {
            controller->playVisible(static_cast<std::size_t>(trackIndex));
            return true;
        }
        if (genreBox.Contain(m.x, m.y)) {
            clearFilter();
            controller->browse(genres[static_cast<std::size_t>(genreIndex)]);
            return true;
        }
        return false;
    }

    Component build(ScreenInteractive& screen) {
        InputOption searchOpt;
        searchOpt.placeholder = "Szukaj (Enter)...";
        searchOpt.multiline = false;
        styleInput(searchOpt);
        searchOpt.cursor_position = &searchCursor;  // FTXUI v6 defaults to multiline: Enter would add "\n" to the query
        searchOpt.on_enter = [this] {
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

        MenuOption genreOpt;
        genreOpt.entries = &genres;
        genreOpt.selected = &genreIndex;
        genreOpt.entries_option = entryStyle();
        genreOpt.on_enter = [this] {
            clearFilter();
            controller->browse(genres[static_cast<std::size_t>(genreIndex)]);
        };
        auto genreMenu = Menu(genreOpt);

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

        auto prev = Button("  |<  ", [this] { controller->previous(); }, ButtonOption::Ascii());
        auto play = Button(" Play/Pause ", [this] { controller->togglePause(); }, ButtonOption::Ascii());
        auto next = Button("  >|  ", [this] { controller->next(); }, ButtonOption::Ascii());
        auto back = Button(" <<5s ", [this] { controller->seekBy(-kSeekStep); }, ButtonOption::Ascii());
        auto forward = Button(" 5s>> ", [this] { controller->seekBy(kSeekStep); }, ButtonOption::Ascii());
        auto stop = Button(" Stop ", [this] { controller->stop(); }, ButtonOption::Ascii());
        auto repeat = Button(" Powtarzaj ", [this] { controller->cycleRepeat(); }, ButtonOption::Ascii());

        auto controls = Container::Horizontal({prev, back, play, forward, next, stop, repeat, volumeSlider});
        auto center = Container::Vertical({search, filter, tracks});
        auto layout = Container::Horizontal({genreMenu, center});
        auto all = Container::Vertical({layout, controls});

        auto view = Renderer(all, [=, this] {
            snap = controller->snapshot();
            volume = snap.volume;
            rebuildRows();
            updateSpectrum();
            const Theme& t = theme();

            const auto progress = static_cast<float>(progressFraction(snap.position, snap.length));
            const auto time = formatMmSs(snap.position) + " / " + formatMmSs(snap.length);

            auto left = vbox({text(" Gatunki ") | bold | color(t.accent), line(),
                              genreMenu->Render() | vscroll_indicator | frame | reflect(genreBox), filler(), line(),
                              dimmed(text(repeatLabel(snap.repeat))),
                              dimmed(text(sortLabel(snap.sort, snap.descending)))}) |
                        size(WIDTH, EQUAL, 26);
            auto middle = vbox({hbox(text(" Szukaj: "), search->Render() | flex),
                                hbox(text(" Filtr:  "), filter->Render() | flex), line(),
                                tracks->Render() | vscroll_indicator | yframe | flex | reflect(tracksBox)}) |
                          flex;

            // statusLine() already names the track, so it gets the whole row (long titles are clipped).
            Elements info;
            info.push_back(text(" " + statusLine(snap.state)) | color(stateColor(snap.state, t)) | bold | flex);
            if (showSpectrum) {
                info.push_back(spectrumBars(bars, peaks, t.spectrumLow, t.spectrumMid, t.spectrumHigh,
                                            t.dim == Color::Default ? Color::GrayDark : t.dim) |
                               size(HEIGHT, EQUAL, kSpectrumRows));
            } else {
                info.push_back(filler());
            }
            info.push_back(hbox(text(" " + time + " "), gauge(progress) | flex | color(t.progress) | reflect(progressBox)));
            Element nowPlaying = vbox(std::move(info)) | flex;
            if (showCover) nowPlaying = hbox({coverPanel() | reflect(coverBox), line(), nowPlaying});
            // The buttons get the full width, under the cover.
            auto buttons = hbox(prev->Render(), back->Render(), play->Render(), forward->Render(), next->Render(),
                                stop->Render(), repeat->Render(), filler(), text(" Głośność "),
                                forceColor(volumeSlider->Render(), t.accent) | size(WIDTH, EQUAL, 20),
                                text(" " + std::to_string(snap.volume) + "% "));
            Element bottom = vbox({nowPlaying, buttons});

            const bool toastOn = Clock::now() < toastUntil;
            auto header = hbox(text(" JamTUI ") | bold | bgcolor(t.accent) | color(t.onAccent),
                               text(" źródło: " + snap.source + (snap.sourceCount > 1 ? " (F9 zmień)  " : "  ")),
                               toastOn ? text(toast) | bold | color(t.accent)
                                       : dimmed(text(snap.busy ? "szukam..." : snap.message)),
                               filler(), dimmed(text("F1/? pomoc  F10/q wyjście ")));

            const Decorator frameDecorator = t.border == Color::Default ? Decorator{border} : borderStyled(t.border);
            auto root = vbox({header, hbox({left, line(), middle}) | flex, line(), bottom | reflect(bottomBox)}) |
                        frameDecorator;
            if (t.paintBackground) root = root | color(t.text) | bgcolor(t.background);
            return root;
        });

        auto help = Renderer([this] {
            const Theme& t = theme();
            auto pane = vbox({text(" Pomoc JamTUI ") | bold | hcenter | color(t.accent), line(),
                              text("Strzałki / Tab       poruszanie się między panelami"),
                              text("Enter (gatunek)      wczytaj popularne utwory z gatunku"),
                              text("Enter (szukaj)       wyszukaj frazę u dostawcy"),
                              text("Filtr                lokalne zawężanie listy wyników"),
                              text("Enter (lista)        odtwórz utwór (cała lista = kolejka)"),
                              line(),
                              text("F2  / spacja         odtwarzaj / pauza"),
                              text("F3  / p   F4 / n     poprzedni / następny"),
                              text("Ctrl+← →  / , .      przewiń o 5 s do tyłu / do przodu"),
                              text("F5  / r              powtarzanie: wył. -> wszystkie -> jeden"),
                              text("F6  / s              stop"),
                              text("F7  / o   F8 / d     sortowanie / kierunek sortowania"),
                              text("F9  / z              zmień źródło: Jamendo <-> Deezer (30 s)"),
                              text("v / c / t            widmo / okładka / następny motyw"),
                              text("F1  / ?              ta pomoc"),
                              text("F10 / q, Ctrl+C      wyjście"),
                              line(),
                              text("Mysz: klik na pasku postępu = przewiń, kółko nad"),
                              text("odtwarzaczem = głośność, klik na okładce = pauza,"),
                              text("podwójny klik na utworze lub gatunku = odtwórz."),
                              line(),
                              dimmed(text("Litery działają, gdy kursor nie stoi w polu Szukaj/Filtr.")),
                              dimmed(text("F1, ? lub Esc zamyka to okno"))}) |
                        (t.border == Color::Default ? Decorator{border} : borderStyled(t.border)) |
                        size(WIDTH, GREATER_THAN, 62) | clear_under;
            if (t.paintBackground) pane = pane | color(t.text) | bgcolor(t.background);
            return pane;
        });
        // Keys are caught around the Modal: while help is open, Modal sends events only to the help
        // pane, so a handler on `view` would never see F1/Esc and the window could not be closed.
        // Every action has an F-key and a letter: some terminals (e.g. the one in VS Code) keep F1 and
        // other F-keys for themselves. Letters only count when the cursor is not in a text field.
        auto withKeys = CatchEvent(Modal(view, help, &showHelp), [this, &screen, search, filter](const Event& e) {
            if (e.is_mouse()) return onMouse(e);

            const bool typing = search->Focused() || filter->Focused();
            const auto key = [&](const Event& fkey, const char* letter) {
                return e == fkey || (!typing && e == Event::Character(letter));
            };
            const auto letter = [&](const char* text) { return !typing && e == Event::Character(text); };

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
            if (key(Event::F10, "q")) { screen.Exit(); return true; }
            return false;
        });

        search->TakeFocus();
        return withKeys;
    }

    void rebuildRows() {
        rows.clear();
        rows.reserve(snap.visible.size());
        const std::string playingId = snap.nowPlaying ? snap.nowPlaying->id : std::string{};
        for (const auto& t : snap.visible) {
            rows.push_back((t.id == playingId ? "♪ " : "  ") + t.artist + " - " + t.title + "  [" +
                           formatMmSs(t.duration) + "]");
        }
        if (rows.empty()) rows.push_back("(brak wyników)");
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
