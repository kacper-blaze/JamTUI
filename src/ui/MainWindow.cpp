#include "jamtui/ui/MainWindow.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ftxui/component/component.hpp>
#include <ftxui/component/component_options.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>

#include "jamtui/core/time_format.hpp"

namespace jamtui::ui {
namespace {

using namespace ftxui;

constexpr std::chrono::seconds kSeekStep{5};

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

Color stateColor(const PlayerState& state) {
    return std::visit(Overloaded{[](const Playing&) { return Color::Green; },
                                 [](const Paused&) { return Color::Yellow; },
                                 [](const Loading&) { return Color::Cyan; },
                                 [](const Failed&) { return Color::Red; },
                                 [](const Stopped&) { return Color::GrayLight; }},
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

    // A new result list starts unfiltered; an old filter could otherwise hide every new track.
    void clearFilter() {
        filterText.clear();
        controller->setFilter({});
    }

    Component build(ScreenInteractive& screen) {
        InputOption searchOpt;
        searchOpt.placeholder = "Szukaj (Enter)...";
        searchOpt.multiline = false;
        searchOpt.cursor_position = &searchCursor;  // FTXUI v6 defaults to multiline: Enter would add "\n" to the query
        searchOpt.on_enter = [this] {
            clearFilter();
            controller->search(searchText);
        };
        auto search = Input(&searchText, searchOpt);

        InputOption filterOpt;
        filterOpt.placeholder = "Filtr lokalny...";
        filterOpt.multiline = false;
        filterOpt.on_change = [this] { controller->setFilter(filterText); };
        auto filter = Input(&filterText, filterOpt);

        MenuOption genreOpt;
        genreOpt.entries = &genres;
        genreOpt.selected = &genreIndex;
        genreOpt.on_enter = [this] {
            clearFilter();
            controller->browse(genres[static_cast<std::size_t>(genreIndex)]);
        };
        auto genreMenu = Menu(genreOpt);

        MenuOption trackOpt;
        trackOpt.entries = &rows;
        trackOpt.selected = &trackIndex;
        trackOpt.on_enter = [this] {
            if (!snap.visible.empty()) controller->playVisible(static_cast<std::size_t>(trackIndex));
        };
        auto tracks = Menu(trackOpt);

        auto volumeSlider = Slider(SliderOption<int>{.value = &volume,
                                                     .min = 0,
                                                     .max = 100,
                                                     .increment = 5,
                                                     .color_active = Color::Green,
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

            const auto progress = static_cast<float>(progressFraction(snap.position, snap.length));
            const auto time = formatMmSs(snap.position) + " / " + formatMmSs(snap.length);

            auto left = vbox({text(" Gatunki ") | bold, separator(), genreMenu->Render() | vscroll_indicator | frame,
                              filler(), separator(), text(repeatLabel(snap.repeat)) | dim,
                              text(sortLabel(snap.sort, snap.descending)) | dim}) |
                        size(WIDTH, EQUAL, 26);
            auto middle = vbox({hbox(text(" Szukaj: "), search->Render() | flex),
                                hbox(text(" Filtr:  "), filter->Render() | flex), separator(),
                                tracks->Render() | vscroll_indicator | yframe | flex}) |
                          flex;
            // statusLine() already names the track, so it gets the whole row (long titles are clipped).
            auto bottom = vbox({hbox(text(" " + statusLine(snap.state)) | color(stateColor(snap.state)) | bold |
                                     flex),
                                hbox(text(" " + time + " "), gauge(progress) | flex | color(Color::Green)),
                                hbox(prev->Render(), back->Render(), play->Render(), forward->Render(), next->Render(),
                                     stop->Render(), repeat->Render(),
                                     filler(), text(" Głośność "), volumeSlider->Render() | size(WIDTH, EQUAL, 20),
                                     text(" " + std::to_string(snap.volume) + "% "))});
            auto header = hbox(text(" JamTUI ") | bold | inverted, text(" źródło: " + snap.source + (snap.sourceCount > 1 ? " (F9 zmień)  " : "  ")),
                               text(snap.busy ? "szukam..." : snap.message) | dim, filler(),
                               text("F1/? pomoc  F10/q wyjście ") | dim);
            return vbox({header, hbox({left, separator(), middle}) | flex, separator(), bottom}) | border;
        });

        auto help = Renderer([] {
            return vbox({text(" Pomoc JamTUI ") | bold | hcenter, separator(),
                         text("Strzałki / Tab       poruszanie się między panelami"),
                         text("Enter (gatunek)      wczytaj popularne utwory z gatunku"),
                         text("Enter (szukaj)       wyszukaj frazę u dostawcy"),
                         text("Filtr                lokalne zawężanie listy wyników"),
                         text("Enter (lista)        odtwórz utwór (cała lista = kolejka)"),
                         separator(),
                         text("F2  / spacja         odtwarzaj / pauza"),
                         text("F3  / p   F4 / n     poprzedni / następny"),
                         text("Ctrl+← →  / , .      przewiń o 5 s do tyłu / do przodu"),
                         text("F5  / r              powtarzanie: wył. -> wszystkie -> jeden"),
                         text("F6  / s              stop"),
                         text("F7  / o   F8 / d     sortowanie / kierunek sortowania"),
                         text("F9  / z              zmień źródło: Jamendo <-> Deezer (30 s)"),
                         text("F1  / ?              ta pomoc"),
                         text("F10 / q, Ctrl+C      wyjście"),
                         separator(),
                         text("Litery działają, gdy kursor nie stoi w polu Szukaj/Filtr.") | dim,
                         text("F1, ? lub Esc zamyka to okno") | dim}) |
                   border | size(WIDTH, GREATER_THAN, 62) | clear_under;
        });
        // Keys are caught around the Modal: while help is open, Modal sends events only to the help
        // pane, so a handler on `view` would never see F1/Esc and the window could not be closed.
        // Every action has an F-key and a letter: some terminals (e.g. the one in VS Code) keep F1 and
        // other F-keys for themselves. Letters only count when the cursor is not in a text field.
        auto withKeys = CatchEvent(Modal(view, help, &showHelp), [this, &screen, search, filter](const Event& e) {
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

int MainWindow::run(const std::string& initialQuery) {
    auto screen = ScreenInteractive::Fullscreen();
    impl_->bridge->set(&screen);

    auto root = impl_->build(screen);
    if (initialQuery.empty()) {
        impl_->controller->browse(kGenres[0]);
    } else {
        impl_->searchText = initialQuery;
        impl_->searchCursor = static_cast<int>(initialQuery.size());
        impl_->controller->search(initialQuery);
    }
    screen.Loop(root);

    impl_->bridge->set(nullptr);
    return 0;
}

}  // namespace jamtui::ui
