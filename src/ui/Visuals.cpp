#include "Visuals.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>

namespace jamtui::ui {

namespace {

using ftxui::Color;
using ftxui::Screen;

class PixelArt final : public ftxui::Node {
public:
    PixelArt(Image image, int columns, int rows) : image_(std::move(image)), columns_(columns), rows_(rows) {}

    void ComputeRequirement() override {
        requirement_.min_x = columns_;
        requirement_.min_y = rows_;
    }

    void Render(Screen& screen) override {
        if (image_.empty()) return;
        for (int row = 0; row < rows_; ++row) {
            const int y = box_.y_min + row;
            if (y > box_.y_max) break;
            for (int col = 0; col < columns_; ++col) {
                const int x = box_.x_min + col;
                if (x > box_.x_max) break;
                const auto top = image_.pixel(col, 2 * row);
                const auto bottom = image_.pixel(col, 2 * row + 1);
                auto& cell = screen.PixelAt(x, y);
                cell.character = "▀";
                cell.foreground_color = Color::RGB(top[0], top[1], top[2]);
                cell.background_color = Color::RGB(bottom[0], bottom[1], bottom[2]);
            }
        }
    }

private:
    Image image_;
    int columns_;
    int rows_;
};

class SpectrumBars final : public ftxui::Node {
public:
    SpectrumBars(std::vector<float> levels, std::vector<float> peaks, Color low, Color mid, Color high, Color baseline)
        : levels_(std::move(levels)), peaks_(std::move(peaks)), low_(low), mid_(mid), high_(high), baseline_(baseline) {}

    void ComputeRequirement() override {
        requirement_.min_x = 8;
        requirement_.min_y = 1;
        requirement_.flex_grow_x = 1;
        requirement_.flex_grow_y = 1;
        requirement_.flex_shrink_x = 1;
        requirement_.flex_shrink_y = 1;
    }

    void Render(Screen& screen) override {
        static constexpr std::array<const char*, 9> kEighths{" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
        const int width = box_.x_max - box_.x_min + 1;
        const int height = box_.y_max - box_.y_min + 1;
        if (levels_.empty() || width <= 0 || height <= 0) return;

        // Each bar is `barWidth` cells plus a one-cell gap; fewer bars than bands if space is short.
        const int bands = static_cast<int>(levels_.size());
        const int bars = std::clamp(width / 3, 1, bands);
        const int barWidth = std::max(1, width / bars - 1);
        const int used = bars * (barWidth + 1) - 1;
        const int left = box_.x_min + std::max(0, (width - used) / 2);

        for (int bar = 0; bar < bars; ++bar) {
            // A bar covers bands [first, last): show the loudest of them.
            const int first = bar * bands / bars;
            const int last = std::max(first + 1, (bar + 1) * bands / bars);
            float level = 0.0f;
            float peak = 0.0f;
            for (int b = first; b < last; ++b) {
                level = std::max(level, levels_[static_cast<std::size_t>(b)]);
                if (static_cast<std::size_t>(b) < peaks_.size()) peak = std::max(peak, peaks_[static_cast<std::size_t>(b)]);
            }
            const int eighths = static_cast<int>(level * static_cast<float>(height * 8) + 0.5f);
            const int peakRow = std::min(height - 1, static_cast<int>(peak * static_cast<float>(height)));

            for (int row = 0; row < height; ++row) {  // row 0 = bottom
                const int fill = std::clamp(eighths - row * 8, 0, 8);
                const float t = height > 1 ? static_cast<float>(row) / static_cast<float>(height - 1) : 0.0f;
                const Color shade = t < 0.5f ? Color::Interpolate(t * 2.0f, low_, mid_)
                                             : Color::Interpolate((t - 0.5f) * 2.0f, mid_, high_);
                const char* glyph = kEighths[static_cast<std::size_t>(fill)];
                Color colour = shade;
                if (fill == 0 && row == 0) {
                    glyph = "▁";  // a quiet baseline under silent bars
                    colour = baseline_;
                } else if (fill == 0 && row == peakRow && peak > 0.02f) {
                    glyph = "▔";  // the falling peak cap
                    colour = high_;
                }
                for (int dx = 0; dx < barWidth; ++dx) {
                    const int x = left + bar * (barWidth + 1) + dx;
                    if (x > box_.x_max) break;
                    auto& cell = screen.PixelAt(x, box_.y_max - row);
                    cell.character = glyph;
                    cell.foreground_color = colour;
                }
            }
        }
    }

private:
    std::vector<float> levels_;
    std::vector<float> peaks_;
    Color low_;
    Color mid_;
    Color high_;
    Color baseline_;
};

class ForceColor final : public ftxui::Node {
public:
    ForceColor(ftxui::Element child, Color color) : Node({std::move(child)}), color_(color) {}

    void ComputeRequirement() override {
        children_[0]->ComputeRequirement();
        requirement_ = children_[0]->requirement();
    }
    void SetBox(ftxui::Box box) override {
        Node::SetBox(box);
        children_[0]->SetBox(box);
    }
    void Render(Screen& screen) override {
        Node::Render(screen);  // the child first...
        for (int y = box_.y_min; y <= box_.y_max; ++y) {
            for (int x = box_.x_min; x <= box_.x_max; ++x) screen.PixelAt(x, y).foreground_color = color_;  // ...then us
        }
    }

private:
    Color color_;
};

}  // namespace

ftxui::Element pixelArt(const Image& image, int columns, int rows) {
    return std::make_shared<PixelArt>(resizeImage(image, columns, rows * 2), columns, rows);
}

ftxui::Element spectrumBars(std::span<const float> levels, std::span<const float> peaks, Color low, Color mid,
                            Color high, Color baseline) {
    return std::make_shared<SpectrumBars>(std::vector<float>(levels.begin(), levels.end()),
                                          std::vector<float>(peaks.begin(), peaks.end()), low, mid, high, baseline);
}

ftxui::Element forceColor(ftxui::Element child, Color color) {
    return std::make_shared<ForceColor>(std::move(child), color);
}

}  // namespace jamtui::ui
