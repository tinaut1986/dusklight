#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * What the web guide (docs/web-guide.md) knows of the game's world, read from the player's own disc: the map's
 * polygons, the places with something to find and the names in the game's language. It uses nothing of the game's code,
 * so it can run on a thread of its own and be tested alone (tools/web_guide/test_guide_data.cpp).
 */
namespace dusk::web_guide {

using Bytes = std::vector<uint8_t>;

struct Source {
    /** A file of the disc, whole. */
    std::function<std::optional<Bytes>(const std::string& path)> read;
    /** Text in the disc's encoding to UTF-8. */
    std::function<std::string(std::string_view text)> toUtf8;
    /** Index of an item's picture in itemicon.arc, negative for none. */
    std::function<int(uint8_t item)> itemTexture;
    /** Folder of the messages in the game's language, such as "/res/Msguk". */
    std::string messages;
};

/** One thing the save remembers. */
struct Flag {
    enum class Kind : uint8_t { Chest, Switch, Item, FirstGet, Skill };
    Kind kind;
    uint8_t table;  // the stage's place in the save; unused by FirstGet and Skill
    uint8_t number;

    bool operator==(const Flag&) const = default;
};

struct GuideData {
    /** The page's /data. The flags below are referred to by their index. */
    std::string json;
    std::vector<Flag> flags;
    /** The page's /icons: for each item u8 number, width, height, 0 and its RGBA pixels. */
    Bytes icons;
};

GuideData build_guide_data(const Source& source);

}  // namespace dusk::web_guide
