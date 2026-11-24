#include "jamtui/core/track_filter.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <iterator>
#include <ranges>

namespace jamtui {

namespace rg = std::ranges;
namespace rv = std::views;

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) return true;
    const auto equal = [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    };
    return !rg::search(haystack, needle, equal).empty();
}

std::vector<Track> filterAndSort(std::span<const Track> tracks, std::string_view needle, SortKey key,
                                 bool descending) {
    const auto matches = [needle](const Track& t) {
        return containsIgnoreCase(t.title, needle) || containsIgnoreCase(t.artist, needle);
    };

    std::vector<Track> out;
    rg::copy(tracks | rv::filter(matches), std::back_inserter(out));

    const auto sortBy = [&](auto projection) {
        if (descending) {
            rg::stable_sort(out, rg::greater{}, projection);
        } else {
            rg::stable_sort(out, rg::less{}, projection);
        }
    };

    switch (key) {
        case SortKey::None: break;
        case SortKey::Artist: sortBy(std::identity{}); break;  // whole Track, via operator<=>
        case SortKey::Title: sortBy(&Track::title); break;
        case SortKey::Duration: sortBy(&Track::duration); break;
    }
    return out;
}

}  // namespace jamtui
