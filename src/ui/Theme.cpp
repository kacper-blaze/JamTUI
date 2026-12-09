#include "Theme.hpp"

#include <array>
#include <string>
#include <vector>

#include "jamtui/ui/MainWindow.hpp"

namespace jamtui::ui {

namespace {

using ftxui::Color;

const std::array kThemes{
    // Terminal colours, as before: works everywhere, also without true colour.
    Theme{.name = "default",
          .paintBackground = false,
          .background = Color::Default,
          .text = Color::Default,
          .dim = Color::Default,  // Default = the `dim` text attribute
          .border = Color::Default,
          .accent = Color::Green,
          .onAccent = Color::Black,
          .progress = Color::Green,
          .playing = Color::Green,
          .paused = Color::Yellow,
          .loading = Color::Cyan,
          .failed = Color::Red,
          .spectrumLow = Color::Green,
          .spectrumMid = Color::Yellow,
          .spectrumHigh = Color::Red},
    Theme{.name = "synthwave",
          .paintBackground = true,
          .background = Color::RGB(26, 16, 46),
          .text = Color::RGB(240, 222, 255),
          .dim = Color::RGB(150, 120, 190),
          .border = Color::RGB(126, 80, 210),
          .accent = Color::RGB(255, 60, 172),
          .onAccent = Color::RGB(26, 16, 46),
          .progress = Color::RGB(0, 229, 255),
          .playing = Color::RGB(0, 229, 255),
          .paused = Color::RGB(255, 214, 0),
          .loading = Color::RGB(180, 140, 255),
          .failed = Color::RGB(255, 85, 85),
          .spectrumLow = Color::RGB(0, 229, 255),
          .spectrumMid = Color::RGB(255, 60, 172),
          .spectrumHigh = Color::RGB(255, 214, 0)},
    Theme{.name = "matrix",
          .paintBackground = true,
          .background = Color::RGB(0, 12, 2),
          .text = Color::RGB(0, 230, 65),
          .dim = Color::RGB(0, 120, 35),
          .border = Color::RGB(0, 140, 40),
          .accent = Color::RGB(170, 255, 170),
          .onAccent = Color::RGB(0, 12, 2),
          .progress = Color::RGB(0, 255, 65),
          .playing = Color::RGB(170, 255, 170),
          .paused = Color::RGB(200, 255, 120),
          .loading = Color::RGB(0, 200, 120),
          .failed = Color::RGB(255, 80, 80),
          .spectrumLow = Color::RGB(0, 90, 25),
          .spectrumMid = Color::RGB(0, 255, 65),
          .spectrumHigh = Color::RGB(220, 255, 220)},
    Theme{.name = "ocean",
          .paintBackground = true,
          .background = Color::RGB(8, 24, 40),
          .text = Color::RGB(200, 230, 245),
          .dim = Color::RGB(100, 140, 170),
          .border = Color::RGB(40, 100, 140),
          .accent = Color::RGB(0, 190, 230),
          .onAccent = Color::RGB(8, 24, 40),
          .progress = Color::RGB(72, 202, 228),
          .playing = Color::RGB(72, 202, 228),
          .paused = Color::RGB(255, 200, 90),
          .loading = Color::RGB(150, 200, 255),
          .failed = Color::RGB(255, 100, 100),
          .spectrumLow = Color::RGB(0, 90, 160),
          .spectrumMid = Color::RGB(72, 202, 228),
          .spectrumHigh = Color::RGB(200, 245, 255)},
    Theme{.name = "light",
          .paintBackground = true,
          .background = Color::RGB(250, 248, 240),
          .text = Color::RGB(40, 40, 48),
          .dim = Color::RGB(130, 130, 140),
          .border = Color::RGB(170, 165, 155),
          .accent = Color::RGB(0, 110, 200),
          .onAccent = Color::RGB(250, 248, 240),
          .progress = Color::RGB(0, 150, 136),
          .playing = Color::RGB(0, 140, 70),
          .paused = Color::RGB(200, 120, 0),
          .loading = Color::RGB(0, 110, 200),
          .failed = Color::RGB(200, 40, 40),
          .spectrumLow = Color::RGB(0, 150, 136),
          .spectrumMid = Color::RGB(255, 152, 0),
          .spectrumHigh = Color::RGB(229, 57, 53)},
};

}  // namespace

std::span<const Theme> allThemes() { return kThemes; }

std::size_t findTheme(std::string_view name) {
    for (std::size_t i = 0; i < kThemes.size(); ++i) {
        if (kThemes[i].name == name) return i;
    }
    return 0;
}

std::vector<std::string> themeNames() {
    std::vector<std::string> names;
    for (const auto& theme : kThemes) names.emplace_back(theme.name);
    return names;
}

}  // namespace jamtui::ui
