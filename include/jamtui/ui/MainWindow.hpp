#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "jamtui/app/AppController.hpp"

namespace jamtui::ui {

// Names of the colour themes ("default", "synthwave", ...), for --theme and jamtui.conf.
[[nodiscard]] std::vector<std::string> themeNames();

struct UiOptions {
    std::string initialQuery;  // run this search at start; empty = the first genre preset
    std::string theme = "default";
    bool spectrum = true;      // spectrum visualiser (toggle: v)
    bool cover = true;         // album cover (toggle: c)
    std::vector<Track> radioPresets;  // stations of the "Radio" tab (RadioProvider::presets())
    // Called on the UI thread when the user picks another theme (t), e.g. to save it in jamtui.conf.
    std::function<void(const std::string&)> onThemeChange;
};

// Full-screen FTXUI front end. It only reads Snapshot and calls AppController methods;
// it contains no playback logic.
class MainWindow {
public:
    explicit MainWindow(std::shared_ptr<AppController> controller);
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    // Blocks until the user quits (F10 / q / Ctrl+C).
    int run(const UiOptions& options);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace jamtui::ui
