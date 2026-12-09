#pragma once

#include <span>

#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/color.hpp>

#include "jamtui/core/image.hpp"

namespace jamtui::ui {

// Custom FTXUI elements. Each one draws straight into the screen cells, which is much
// cheaper than building hundreds of small text() elements every animation frame.

// A picture drawn with "▀" half blocks: every terminal cell shows two pixels (foreground =
// upper, background = lower), so `columns` x `rows` cells show a columns x (2*rows) image.
// Needs a true-colour terminal for the best result (FTXUI falls back to the 256-colour palette).
[[nodiscard]] ftxui::Element pixelArt(const Image& image, int columns, int rows);

// Spectrum bars filling the given space, built from "▁▂▃▄▅▆▇█" (1/8-cell resolution).
// `levels` and `peaks` are 0..1, one per band; the bars are coloured bottom-to-top along
// the low -> mid -> high gradient, and each peak is a thin cap that falls slowly.
[[nodiscard]] ftxui::Element spectrumBars(std::span<const float> levels, std::span<const float> peaks,
                                          ftxui::Color low, ftxui::Color mid, ftxui::Color high,
                                          ftxui::Color baseline);

// Like ftxui::color, but applied AFTER the child is drawn, so it wins over colours the child
// sets itself (e.g. the Slider component, whose colour is fixed when it is created).
[[nodiscard]] ftxui::Element forceColor(ftxui::Element child, ftxui::Color color);

}  // namespace jamtui::ui
