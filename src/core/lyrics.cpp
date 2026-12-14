#include "jamtui/core/lyrics.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <utility>

#include <nlohmann/json.hpp>

namespace jamtui {

namespace {

// "mm:ss", "mm:ss.xx" or "mm:ss.xxx" -> milliseconds; nullopt for anything else (metadata tags).
std::optional<std::chrono::milliseconds> parseTimeTag(std::string_view tag) {
    const auto colon = tag.find(':');
    if (colon == std::string_view::npos || colon == 0) return std::nullopt;
    long long minutes = 0;
    if (std::from_chars(tag.data(), tag.data() + colon, minutes).ec != std::errc{}) return std::nullopt;

    const std::string_view rest = tag.substr(colon + 1);
    const auto dot = rest.find_first_of(".:");
    const std::string_view secText = rest.substr(0, dot);
    long long seconds = 0;
    const auto [end, ec] = std::from_chars(secText.data(), secText.data() + secText.size(), seconds);
    if (ec != std::errc{} || end != secText.data() + secText.size()) return std::nullopt;

    long long millis = 0;
    if (dot != std::string_view::npos) {
        std::string_view frac = rest.substr(dot + 1);
        if (frac.empty() || frac.size() > 3 || !std::ranges::all_of(frac, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
            return std::nullopt;
        }
        std::from_chars(frac.data(), frac.data() + frac.size(), millis);
        for (auto n = frac.size(); n < 3; ++n) millis *= 10;  // ".5" = 500 ms, ".25" = 250 ms
    }
    return std::chrono::milliseconds{(minutes * 60 + seconds) * 1000 + millis};
}

std::string_view trimRight(std::string_view s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.remove_suffix(1);
    return s;
}

template <class F>
void forEachLine(std::string_view text, F&& f) {
    std::size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        f(trimRight(text.substr(start, end - start)));
        start = end + 1;
    }
}

}  // namespace

Lyrics parseLrc(std::string_view lrc) {
    Lyrics lyrics;
    lyrics.synced = true;
    forEachLine(lrc, [&](std::string_view line) {
        std::vector<std::chrono::milliseconds> times;
        while (line.starts_with('[')) {
            const auto close = line.find(']');
            if (close == std::string_view::npos) break;
            if (const auto time = parseTimeTag(line.substr(1, close - 1))) times.push_back(*time);
            line.remove_prefix(close + 1);
        }
        while (line.starts_with(' ')) line.remove_prefix(1);
        for (const auto time : times) lyrics.lines.push_back({time, std::string{line}});
    });
    std::ranges::stable_sort(lyrics.lines, {}, &LyricLine::time);
    return lyrics;
}

Lyrics parsePlainLyrics(std::string_view text) {
    Lyrics lyrics;
    forEachLine(text, [&](std::string_view line) { lyrics.lines.push_back({{}, std::string{line}}); });
    while (!lyrics.lines.empty() && lyrics.lines.back().text.empty()) lyrics.lines.pop_back();
    return lyrics;
}

std::optional<std::size_t> activeLine(const Lyrics& lyrics, std::chrono::milliseconds position) {
    if (!lyrics.synced || lyrics.lines.empty()) return std::nullopt;
    const auto after = std::ranges::upper_bound(lyrics.lines, position, {}, &LyricLine::time);
    if (after == lyrics.lines.begin()) return std::nullopt;  // before the first line
    return static_cast<std::size_t>(after - lyrics.lines.begin()) - 1;
}

Result<Lyrics> parseLrclibResponse(std::string_view text) {
    using json = nlohmann::json;
    json doc = json::parse(text.begin(), text.end(), nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded()) return fail(ErrorCode::Parse, "lrclib: response is not valid JSON");
    if (doc.is_array()) {
        if (doc.empty()) return fail(ErrorCode::Http, "brak tekstu w lrclib");
        doc = doc.front();
    }
    if (!doc.is_object()) return fail(ErrorCode::Parse, "lrclib: unexpected answer");
    if (doc.contains("statusCode")) return fail(ErrorCode::Http, "brak tekstu w lrclib");

    const auto field = [&](const char* key) {
        const auto it = doc.find(key);
        return it != doc.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    if (const auto synced = field("syncedLyrics"); !synced.empty()) {
        if (auto lyrics = parseLrc(synced); !lyrics.lines.empty()) return lyrics;
    }
    if (const auto plain = field("plainLyrics"); !plain.empty()) return parsePlainLyrics(plain);
    if (const auto it = doc.find("instrumental"); it != doc.end() && it->is_boolean() && it->get<bool>()) {
        Lyrics lyrics;
        lyrics.instrumental = true;
        return lyrics;
    }
    return fail(ErrorCode::Http, "brak tekstu w lrclib");
}

}  // namespace jamtui
