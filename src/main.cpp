// JamTUI entry point: reads options (command line, JAMENDO_CLIENT_ID, jamtui.conf) and starts
// the FTXUI interface, or one of the console modes (--play, --queue, --cli) for quick checks.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include <boost/program_options.hpp>

#include "jamtui/app/AppController.hpp"
#include "jamtui/audio/AudioPlayer.hpp"
#include "jamtui/core/config_text.hpp"
#include "jamtui/core/library.hpp"
#include "jamtui/core/music_source.hpp"
#include "jamtui/core/time_format.hpp"
#include "jamtui/net/AnyProvider.hpp"
#include "jamtui/net/IcyStream.hpp"
#include "jamtui/net/lyrics.hpp"
#include "jamtui/runtime/Scheduler.hpp"
#include "jamtui/ui/MainWindow.hpp"

namespace po = boost::program_options;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

// The config file keeps the Jamendo key out of the shell history and out of git (jamtui.conf is
// in .gitignore). First match wins: --config, ./jamtui.conf, ~/.config/jamtui/jamtui.conf.
std::optional<fs::path> findConfigFile(const po::variables_map& vm) {
    if (vm.count("config")) return fs::path{vm["config"].as<std::string>()};

    std::vector<fs::path> candidates{"jamtui.conf"};
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        candidates.push_back(fs::path{xdg} / "jamtui" / "jamtui.conf");
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        candidates.push_back(fs::path{home} / ".config" / "jamtui" / "jamtui.conf");
    }
    std::error_code ignored;
    for (const auto& path : candidates) {
        if (fs::is_regular_file(path, ignored)) return path;
    }
    return std::nullopt;
}

// Where the theme chosen with `t` is saved: the config file that was read, or a new one
// in ~/.config/jamtui/ (only the "theme = ..." line is touched, the Jamendo key stays as it was).
std::optional<fs::path> configFileForSaving(const std::optional<fs::path>& loaded) {
    if (loaded) return loaded;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return fs::path{xdg} / "jamtui" / "jamtui.conf";
    if (const char* home = std::getenv("HOME"); home && *home) return fs::path{home} / ".config" / "jamtui" / "jamtui.conf";
    return std::nullopt;
}

std::string readFile(const fs::path& path) {
    std::string text;
    if (std::ifstream in{path, std::ios::binary}; in) text.assign(std::istreambuf_iterator<char>{in}, {});
    return text;
}

// Writes a temporary file and renames it, so a crash never leaves a half-written file.
bool writeFileAtomically(const fs::path& path, const std::string& text) {
    std::error_code ignored;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ignored);
    const fs::path temp = fs::path{path}.concat(".tmp");
    {
        std::ofstream out{temp, std::ios::trunc | std::ios::binary};
        if (!out) return false;  // read-only directory
        out << text;
        if (!out) return false;
    }
    std::error_code error;
    fs::rename(temp, path, error);
    return !error;
}

void saveConfigValue(const fs::path& path, const std::string& key, const std::string& value) {
    writeFileAtomically(path, jamtui::setConfigValue(readFile(path), key, value));
}

// Favourites, playlists, history and recent searches: ~/.config/jamtui/library.json.
std::optional<fs::path> libraryFile() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return fs::path{xdg} / "jamtui" / "library.json";
    if (const char* home = std::getenv("HOME"); home && *home) return fs::path{home} / ".config" / "jamtui" / "library.json";
    return std::nullopt;
}

// Plays the whole result list one track after another through AppController
// (a live test of the controller + Scheduler + AudioPlayer, without the TUI).
int runQueue(jamtui::MusicSource source, jamtui::AudioPlayer& player, const std::string& query, int volume) {
    jamtui::Scheduler scheduler;  // created after `player`, destroyed before it
    auto controller = jamtui::AppController::create(std::move(source), player, scheduler);
    controller->setVolume(volume);
    scheduler.every(250ms, [controller] { controller->tick(); });

    controller->search(query);
    while (controller->snapshot().busy) std::this_thread::sleep_for(50ms);

    const auto found = controller->snapshot();
    if (found.visible.empty()) {
        std::cerr << found.message << '\n';
        scheduler.stop();
        return 1;
    }
    std::cout << found.message << " - gram po kolei (Ctrl-C kończy)\n";
    controller->playVisible(0);

    int rc = 0;
    for (;;) {
        const auto s = controller->snapshot();
        if (std::holds_alternative<jamtui::Stopped>(s.state)) break;
        if (const auto* failed = std::get_if<jamtui::Failed>(&s.state)) {
            std::cerr << '\n' << jamtui::describe(failed->error) << '\n';
            rc = 1;
            break;
        }
        std::printf("\r\033[K%s  %s / %s", jamtui::statusLine(s.state).c_str(),
                    jamtui::formatMmSs(s.position).c_str(), jamtui::formatMmSs(s.length).c_str());
        std::fflush(stdout);
        std::this_thread::sleep_for(250ms);
    }
    scheduler.stop();
    std::puts(rc == 0 ? "\nKoniec listy." : "");
    return rc;
}

// Default mode: full-screen FTXUI interface.
// `extra`: other sources the user can switch to with F9 (empty if there is none).
int runTui(jamtui::MusicSource source, std::vector<jamtui::MusicSource> extra, jamtui::AudioPlayer& player,
           const jamtui::ui::UiOptions& options, int volume) {
    jamtui::Scheduler scheduler;  // created after `player`, destroyed before it
    auto controller = jamtui::AppController::create(std::move(source), player, scheduler);
    for (auto& other : extra) controller->addSource(std::move(other));
    controller->setVolume(volume);
    controller->setLyricsLookup(&jamtui::net::lookupLyrics);

    if (const auto path = libraryFile()) {
        if (const auto text = readFile(*path); !text.empty()) {
            if (auto library = jamtui::libraryFromJson(text)) {
                controller->setLibrary(std::move(*library));
            } else {
                // Keep the broken file for the user instead of overwriting it with an empty library.
                std::error_code ignored;
                fs::rename(*path, fs::path{*path}.concat(".broken"), ignored);
            }
        }
        controller->setOnLibraryChange([path = *path](std::shared_ptr<const jamtui::Library> library) {
            writeFileAtomically(path, jamtui::libraryToJson(*library));
        });
    }
    scheduler.every(250ms, [controller] { controller->tick(); });

    int rc = 0;
    {
        jamtui::ui::MainWindow window(controller);
        rc = window.run(options);
    }
    controller->stop();
    scheduler.stop();
    jamtui::net::waitForStreams(std::chrono::seconds{3});  // radio downloads notice the stop within ~1 s
    return rc;
}

int main(int argc, char** argv) {
    // Options that may also be written in jamtui.conf (as "client-id = ..." lines).
    po::options_description fileOptions("Opcje (także w pliku jamtui.conf)");
    fileOptions.add_options()                                                                              //
        ("provider", po::value<std::string>()->default_value("jamendo"), "źródło muzyki: jamendo | deezer | radio")  //
        ("client-id", po::value<std::string>(), "Jamendo client_id (albo zmienna JAMENDO_CLIENT_ID)")      //
        ("volume", po::value<int>()->default_value(70), "głośność 0-100")                                  //
        ("theme", po::value<std::string>()->default_value("default"),
         "motyw: default | synthwave | matrix | ocean | light (w programie: t)")                              //
        ("spectrum", po::value<bool>()->default_value(true), "wizualizator widma: true | false (w programie: v)")  //
        ("cover", po::value<bool>()->default_value(true), "okładka albumu: true | false (w programie: c)");

    po::options_description commandOptions("Opcje wiersza poleceń");
    commandOptions.add_options()                                                                           //
        ("help,h", "pokaż pomoc")                                                                          //
        ("config", po::value<std::string>(), "plik konfiguracyjny (domyślnie ./jamtui.conf)")              //
        ("search,s", po::value<std::string>()->default_value(""), "fraza do wyszukania")                   //
        ("play,p", po::value<std::size_t>(), "numer utworu z wyników (od 1) do odtworzenia")               //
        ("queue,q", po::bool_switch(), "zagraj wszystkie wyniki po kolei (tryb konsolowy, bez interfejsu)")  //
        ("cli", po::bool_switch(), "wypisz wyniki w konsoli zamiast uruchamiać interfejs (z --play gra utwór)");

    po::options_description options;
    options.add(commandOptions).add(fileOptions);

    // Priority: command line > JAMENDO_CLIENT_ID > config file. po::store keeps the first value
    // it sees, so the command line is stored before the file.
    po::variables_map vm;
    bool clientIdOnCommandLine = false;
    std::optional<fs::path> configFile;
    try {
        po::store(po::parse_command_line(argc, argv, options), vm);
        clientIdOnCommandLine = vm.count("client-id") > 0;
        configFile = findConfigFile(vm);
        if (configFile) po::store(po::parse_config_file(configFile->string().c_str(), fileOptions), vm);
        po::notify(vm);
    } catch (const po::error& e) {
        std::cerr << "Błąd argumentów: " << e.what() << "\n\n" << options << '\n';
        return 2;
    }

    if (vm.count("help")) {
        std::cout << "JamTUI - odtwarzacz muzyki z Jamendo/Deezer\n\n"
                  << "Bez opcji uruchamia interfejs terminalowy (F1 = pomoc, F9 = zmiana źródła, F10 = wyjście).\n"
                  << "W interfejsie: v = widmo, c = okładka, t = motyw (zapisywany w jamtui.conf), działa też mysz.\n\n"
                  << "Przykłady:\n"
                  << "  jamtui --provider deezer\n"
                  << "  jamtui --provider deezer --search \"daft punk\" --play 1\n"
                  << "  jamtui --client-id TWOJ_KLUCZ --search jazz\n\n"
                  << "Klucz Jamendo można zapisać w pliku jamtui.conf (w bieżącym katalogu\n"
                  << "albo w ~/.config/jamtui/), np. linia: client-id = TWOJ_KLUCZ\n"
                  << "Wczytany plik: " << (configFile ? configFile->string() : std::string{"brak"}) << "\n\n"
                  << options << '\n';
        return 0;
    }

    std::string clientId;
    if (const char* env = std::getenv("JAMENDO_CLIENT_ID"); !clientIdOnCommandLine && env && *env) {
        clientId = env;
    } else if (vm.count("client-id")) {
        clientId = vm["client-id"].as<std::string>();  // command line or config file
    }

    std::string providerName = vm["provider"].as<std::string>();
    if (vm["provider"].defaulted() && clientId.empty()) {
        providerName = "deezer";  // no key and no explicit choice: start with the source that needs none
        std::cerr << "Brak klucza Jamendo - używam Deezera (30-sekundowe fragmenty).\n";
    }

    auto provider = jamtui::makeProvider(providerName, clientId);
    if (!provider) {
        std::cerr << jamtui::describe(provider.error()) << '\n';
        return 1;
    }

    if (vm["queue"].as<bool>()) {
        jamtui::AudioPlayer player;
        std::cout << "Backend audio: " << player.backendName() << '\n';
        return runQueue(jamtui::makeMusicSource(std::move(*provider)), player, vm["search"].as<std::string>(),
                        vm["volume"].as<int>());
    }

    if (!vm["cli"].as<bool>() && !vm.count("play")) {
        jamtui::ui::UiOptions ui;
        ui.initialQuery = vm["search"].as<std::string>();
        ui.theme = vm["theme"].as<std::string>();
        ui.spectrum = vm["spectrum"].as<bool>();
        ui.cover = vm["cover"].as<bool>();
        if (const auto names = jamtui::ui::themeNames(); std::ranges::find(names, ui.theme) == names.end()) {
            std::cerr << "Nieznany motyw \"" << ui.theme << "\". Dostępne:";
            for (const auto& name : names) std::cerr << ' ' << name;
            std::cerr << '\n';
            return 2;
        }
        ui.radioPresets = jamtui::RadioProvider::presets();
        if (const auto savePath = configFileForSaving(configFile)) {
            ui.onThemeChange = [path = *savePath](const std::string& theme) { saveConfigValue(path, "theme", theme); };
        }

        jamtui::AudioPlayer player;
        // The interface can switch sources on the fly (F9): add every other source that can be built.
        std::vector<jamtui::MusicSource> extra;
        const std::string current{jamtui::providerName(*provider)};
        for (const char* name : {"jamendo", "deezer", "radio"}) {
            if (auto other = jamtui::makeProvider(name, clientId); other && jamtui::providerName(*other) != current) {
                extra.push_back(jamtui::makeMusicSource(std::move(*other)));
            }
        }
        return runTui(jamtui::makeMusicSource(std::move(*provider)), std::move(extra), player, ui,
                      vm["volume"].as<int>());
    }

    const auto tracks = jamtui::searchTracks(*provider, vm["search"].as<std::string>(), 20);
    if (!tracks) {
        std::cerr << jamtui::describe(tracks.error()) << '\n';
        return 1;
    }

    std::cout << "Źródło: " << jamtui::providerName(*provider) << " - " << tracks->size() << " utworów\n";
    for (std::size_t i = 0; i < tracks->size(); ++i) {
        const auto& t = (*tracks)[i];
        std::printf("%2zu. %s - %s [%s]\n", i + 1, t.artist.c_str(), t.title.c_str(),
                    jamtui::formatMmSs(t.duration).c_str());
    }
    if (!vm.count("play")) return 0;

    const std::size_t number = vm["play"].as<std::size_t>();
    if (number == 0 || number > tracks->size()) {
        std::cerr << "Nie ma utworu o numerze " << number << '\n';
        return 1;
    }
    const auto& track = (*tracks)[number - 1];

    jamtui::AudioPlayer player;
    std::cout << "Backend audio: " << player.backendName() << '\n';
    player.setVolume(static_cast<float>(vm["volume"].as<int>()) / 100.0f);
    jamtui::LiveStreamPtr stream;
    if (track.live) {  // radio: play while it downloads
        auto opened = jamtui::net::IcyStream::open(track.audio_url);
        if (!opened) {
            std::cerr << jamtui::describe(opened.error()) << '\n';
            return 1;
        }
        stream = *opened;
        if (auto r = player.loadStream(stream); !r) {
            std::cerr << jamtui::describe(r.error()) << '\n';
            return 1;
        }
    } else {
        const auto audio = jamtui::fetchTrackAudio(*provider, track);
        if (!audio) {
            std::cerr << jamtui::describe(audio.error()) << '\n';
            return 1;
        }
        if (auto r = player.load(*audio); !r) {
            std::cerr << jamtui::describe(r.error()) << '\n';
            return 1;
        }
    }
    if (auto r = player.play(); !r) {
        std::cerr << jamtui::describe(r.error()) << '\n';
        return 1;
    }

    std::atomic<bool> done{false};
    jamtui::Scheduler scheduler;
    scheduler.every(250ms, [&] {
        if (stream) {  // radio: elapsed time and the song on air (Ctrl-C ends)
            std::printf("\r\033[K%s  %s", jamtui::formatMmSs(player.position()).c_str(), stream->title().c_str());
        } else {
            std::printf("\r%s / %s   ", jamtui::formatMmSs(player.position()).c_str(),
                        jamtui::formatMmSs(player.length()).c_str());
        }
        std::fflush(stdout);
        if (player.finished()) done = true;
    });
    while (!done) std::this_thread::sleep_for(100ms);
    scheduler.stop();
    std::puts("\nKoniec.");
    return 0;
}
