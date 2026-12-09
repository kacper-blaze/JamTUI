#include <catch2/catch_test_macros.hpp>

#include <string>

#include "jamtui/core/parsing.hpp"

using namespace jamtui;
using namespace std::chrono_literals;

namespace {

const std::string kJamendoOk = R"({
  "headers": {"status": "success", "code": 0, "error_message": "", "results_count": 3},
  "results": [
    {"id": "887202", "name": "Song One", "artist_name": "Band A", "duration": 289,
     "audio": "https://prod-1.storage.jamendo.com/?trackid=887202&format=mp31", "audiodownload_allowed": true,
     "album_image": "https://usercontent.jamendo.com?type=album&id=1&width=300"},
    {"id": "887203", "name": "Song Two", "artist_name": "Band B", "duration": "301",
     "audio": "https://prod-1.storage.jamendo.com/?trackid=887203&format=mp31"},
    {"id": "887204", "name": "No Audio", "artist_name": "Band C", "duration": 100, "audio": ""}
  ]
})";

const std::string kDeezerOk = R"({
  "data": [
    {"id": 3135556, "title": "Harder", "duration": 224, "preview": "https://cdn.example/a.mp3",
     "artist": {"id": 27, "name": "Daft Punk"}, "album": {"cover_medium": "https://cdn.example/250x250.jpg"}},
    {"id": 3135557, "title": "No Preview", "duration": 200, "preview": "", "artist": {"name": "X"}}
  ],
  "total": 2
})";

}  // namespace

TEST_CASE("Jamendo: valid response, empty-audio entries skipped", "[parsing][jamendo]") {
    const auto result = parseJamendoTracks(kJamendoOk);
    REQUIRE(result.has_value());
    REQUIRE(result->size() == 2);
    REQUIRE((*result)[0].title == "Song One");
    REQUIRE((*result)[0].artist == "Band A");
    REQUIRE((*result)[0].duration == 289s);
    REQUIRE((*result)[0].cover_url == "https://usercontent.jamendo.com?type=album&id=1&width=300");
    REQUIRE((*result)[1].cover_url.empty());  // no album_image: no cover, still playable
}

TEST_CASE("Jamendo: duration given as a string is accepted", "[parsing][jamendo]") {
    const auto result = parseJamendoTracks(kJamendoOk);
    REQUIRE(result.has_value());
    REQUIRE((*result)[1].duration == 301s);
}

TEST_CASE("Jamendo: API-level failure becomes an Http error with its message", "[parsing][jamendo]") {
    const auto result = parseJamendoTracks(
        R"({"headers":{"status":"failed","code":5,"error_message":"Invalid client_id"},"results":[]})");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error().code == ErrorCode::Http);
    REQUIRE(result.error().message.find("Invalid client_id") != std::string::npos);
}

TEST_CASE("Jamendo: broken JSON becomes a Parse error", "[parsing][jamendo]") {
    const auto result = parseJamendoTracks("{ this is not json");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error().code == ErrorCode::Parse);
}

TEST_CASE("Jamendo: missing results array is a Parse error", "[parsing][jamendo]") {
    const auto result = parseJamendoTracks(R"({"headers":{"status":"success"}})");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error().code == ErrorCode::Parse);
}

TEST_CASE("Deezer: valid response, entries without preview skipped", "[parsing][deezer]") {
    const auto result = parseDeezerTracks(kDeezerOk);
    REQUIRE(result.has_value());
    REQUIRE(result->size() == 1);
    REQUIRE((*result)[0].artist == "Daft Punk");
    REQUIRE((*result)[0].id == "3135556");  // numeric id converted to string
    REQUIRE((*result)[0].duration == 30s);  // 224 s song, but only the 30 s preview plays
    REQUIRE((*result)[0].cover_url == "https://cdn.example/250x250.jpg");
}

TEST_CASE("Deezer: error object is reported", "[parsing][deezer]") {
    const auto result = parseDeezerTracks(R"({"error":{"type":"Exception","message":"Quota limit exceeded","code":4}})");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error().code == ErrorCode::Http);
    REQUIRE(result.error().message.find("Quota") != std::string::npos);
}

TEST_CASE("Deezer: empty body is a Parse error", "[parsing][deezer]") {
    REQUIRE(parseDeezerTracks("").error().code == ErrorCode::Parse);
}
