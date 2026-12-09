#pragma once

#include <cstddef>
#include <span>
#include <string_view>

#include <ftxui/screen/color.hpp>

namespace jamtui::ui {

// Colour scheme of the whole interface. Switched at run time with `t`.
struct Theme {
    std::string_view name;
    bool paintBackground;  // false: keep the terminal's own background and text colours
    ftxui::Color background;
    ftxui::Color text;
    ftxui::Color dim;      // secondary text (labels, hints)
    ftxui::Color border;   // frame and separators
    ftxui::Color accent;   // title, selection, playing track, volume
    ftxui::Color onAccent; // text drawn on top of `accent`
    ftxui::Color progress; // progress bar
    ftxui::Color playing;
    ftxui::Color paused;
    ftxui::Color loading;
    ftxui::Color failed;
    // Spectrum gradient, bottom -> middle -> top of the bars.
    ftxui::Color spectrumLow;
    ftxui::Color spectrumMid;
    ftxui::Color spectrumHigh;
};

[[nodiscard]] std::span<const Theme> allThemes();
// Index of the theme called `name`, or 0 (the default theme) if there is none.
[[nodiscard]] std::size_t findTheme(std::string_view name);

}  // namespace jamtui::ui
