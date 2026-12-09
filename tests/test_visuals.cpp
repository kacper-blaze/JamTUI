#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

#include "jamtui/core/config_text.hpp"
#include "jamtui/core/image.hpp"
#include "jamtui/core/spectrum.hpp"

using namespace jamtui;

namespace {

constexpr float kRate = 44'100.0f;

std::vector<float> sine(float hz, float amplitude, std::size_t count = kSpectrumWindow) {
    std::vector<float> out(count);
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = amplitude * std::sin(2.0f * std::numbers::pi_v<float> * hz * static_cast<float>(i) / kRate);
    }
    return out;
}

std::size_t loudestBand(const std::vector<float>& levels) {
    return static_cast<std::size_t>(std::ranges::max_element(levels) - levels.begin());
}

}  // namespace

// --- spectrum ---------------------------------------------------------------

TEST_CASE("spectrum of silence is all zeros", "[spectrum]") {
    const std::vector<float> silence(kSpectrumWindow, 0.0f);
    const auto levels = computeSpectrum(silence, 24, kRate);
    REQUIRE(levels.size() == 24);
    REQUIRE(std::ranges::all_of(levels, [](float v) { return v == 0.0f; }));
}

TEST_CASE("a pure tone lights up the band of its frequency", "[spectrum]") {
    const auto low = computeSpectrum(sine(100.0f, 0.8f), 24, kRate);
    const auto high = computeSpectrum(sine(8'000.0f, 0.8f), 24, kRate);

    REQUIRE(low[loudestBand(low)] > 0.8f);
    REQUIRE(high[loudestBand(high)] > 0.8f);
    REQUIRE(loudestBand(low) < 6);    // log bands from 50 Hz: 100 Hz is near the left edge
    REQUIRE(loudestBand(high) > 18);  // 8 kHz is near the right edge (16 kHz)
    REQUIRE(low.back() < 0.3f);       // and far away from the other end
    REQUIRE(high.front() < 0.3f);
}

TEST_CASE("a louder tone gives a taller bar", "[spectrum]") {
    const auto quiet = computeSpectrum(sine(1'000.0f, 0.01f), 16, kRate);
    const auto loud = computeSpectrum(sine(1'000.0f, 0.5f), 16, kRate);
    const auto band = loudestBand(loud);
    REQUIRE(loud[band] > quiet[band]);
    REQUIRE(quiet[band] > 0.0f);
}

TEST_CASE("spectrum handles odd sizes and degenerate input", "[spectrum]") {
    REQUIRE(computeSpectrum(sine(1'000.0f, 0.5f, 3000), 8, kRate).size() == 8);  // uses the last 2048
    REQUIRE(computeSpectrum({}, 8, kRate) == std::vector<float>(8, 0.0f));
    REQUIRE(computeSpectrum(sine(1'000.0f, 0.5f), 0, kRate).empty());
}

// --- image ------------------------------------------------------------------

TEST_CASE("resizeImage averages pixels when shrinking", "[image]") {
    const Image src{2, 2, {0, 0, 0, 100, 100, 100, 200, 200, 200, 100, 100, 100}};
    const auto out = resizeImage(src, 1, 1);
    REQUIRE(out.width == 1);
    REQUIRE(out.height == 1);
    REQUIRE(out.pixel(0, 0)[0] == 100);
}

TEST_CASE("resizeImage copies pixels when enlarging", "[image]") {
    const Image src{1, 2, {255, 0, 0, 0, 0, 255}};  // red above blue
    const auto out = resizeImage(src, 2, 4);
    REQUIRE(out.pixel(1, 0)[0] == 255);
    REQUIRE(out.pixel(1, 1)[0] == 255);
    REQUIRE(out.pixel(0, 3)[2] == 255);
    REQUIRE(out.pixel(0, 3)[0] == 0);
}

TEST_CASE("resizeImage of nothing is empty", "[image]") {
    REQUIRE(resizeImage(Image{}, 4, 4).empty());
    REQUIRE(resizeImage(Image{1, 1, {1, 2, 3}}, 0, 4).empty());
    REQUIRE(resizeImage(Image{2, 2, {1, 2, 3}}, 1, 1).empty());  // too few bytes for 2x2
}

// --- config file editing ----------------------------------------------------

TEST_CASE("setConfigValue replaces an existing key and keeps the rest", "[config]") {
    const std::string text = "# my settings\nclient-id = SECRET\ntheme = default\nvolume=40\n";
    REQUIRE(setConfigValue(text, "theme", "ocean") ==
            "# my settings\nclient-id = SECRET\ntheme = ocean\nvolume=40\n");
    REQUIRE(setConfigValue(text, "volume", "55") ==
            "# my settings\nclient-id = SECRET\ntheme = default\nvolume = 55\n");
}

TEST_CASE("setConfigValue appends a missing key", "[config]") {
    REQUIRE(setConfigValue("client-id = X", "theme", "matrix") == "client-id = X\ntheme = matrix\n");
    REQUIRE(setConfigValue("", "theme", "matrix") == "theme = matrix\n");
    // A commented-out line or a key that only starts the same is not the key.
    REQUIRE(setConfigValue("# theme = old\nthemes = x\n", "theme", "light") ==
            "# theme = old\nthemes = x\ntheme = light\n");
}
