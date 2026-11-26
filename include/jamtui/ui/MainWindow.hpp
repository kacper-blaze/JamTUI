#pragma once

#include <memory>
#include <string>

#include "jamtui/app/AppController.hpp"

namespace jamtui::ui {

// Full-screen FTXUI front end. It only reads Snapshot and calls AppController methods;
// it contains no playback logic.
class MainWindow {
public:
    explicit MainWindow(std::shared_ptr<AppController> controller);
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    // Blocks until the user quits (F10 / Ctrl+C). Runs `initialQuery`, or the first genre preset if empty.
    int run(const std::string& initialQuery);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace jamtui::ui
