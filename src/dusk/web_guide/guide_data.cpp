#include "guide_data.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

namespace dusk::web_guide {
namespace {

// ---- the disc's formats, all big endian ----

/** Bytes with bounds: reading outside gives zero, so a damaged or modified file cannot crash the game. */
struct View {
    const uint8_t* data = nullptr;
    size_t size = 0;

    View() = default;
    View(const Bytes& bytes) : data(bytes.data()), size(bytes.size()) {}
    View(const uint8_t* d, size_t s) : data(d), size(s) {}

    View from(size_t at) const { return at < size ? View(data + at, size - at) : View(); }
    uint8_t u8(size_t at) const { return at < size ? data[at] : 0; }
    uint16_t u16(size_t at) const { return static_cast<uint16_t>(u8(at) << 8 | u8(at + 1)); }
    uint32_t u32(size_t at) const { return static_cast<uint32_t>(u16(at)) << 16 | u16(at + 2); }
    int16_t s16(size_t at) const { return static_cast<int16_t>(u16(at)); }
    float f32(size_t at) const {
        const float v = std::bit_cast<float>(u32(at));
        return std::isfinite(v) ? v : 0.0f;
    }
    std::string text(size_t at, size_t most) const {
        std::string s;
        for (size_t i = 0; i < most && u8(at + i) != 0; i++) {
            s += static_cast<char>(u8(at + i));
        }
        return s;
    }
};

/** Unpacks the first `most` bytes of a Yaz0 file; other files come back as they are. */
Bytes unpack(View in, size_t most = SIZE_MAX) {
    if (in.size < 16 || in.u32(0) != 0x59617A30) {
        return in.size == 0 ? Bytes{} : Bytes(in.data, in.data + std::min(in.size, most));
    }
    const size_t total = std::min<size_t>({in.u32(4), most, 64u << 20});
    Bytes out;
    out.reserve(total);
    size_t at = 16;
    while (out.size() < total && at < in.size) {
        const uint8_t codes = in.u8(at++);
        for (int bit = 7; bit >= 0 && out.size() < total && at < in.size; bit--) {
            if (codes >> bit & 1) {
                out.push_back(in.u8(at++));
                continue;
            }
            const uint16_t pair = in.u16(at);
            at += 2;
            const size_t back = (pair & 0xFFF) + 1;
            size_t count = pair >> 12;
            count = count == 0 ? in.u8(at++) + 0x12 : count + 2;
            if (back > out.size()) {
                return out;
            }
            while (count-- != 0 && out.size() < total) {
                out.push_back(out[out.size() - back]);
            }
        }
    }
    return out;
}

/** An archive of the disc. Only as much as needed is unpacked: most of a stage's is models. */
class Archive {
public:
    struct File {
        std::string name;
        size_t at, size;
    };

    explicit Archive(Bytes packed) : m_packed(std::move(packed)) {
        m_open = unpack(m_packed, 0x40);
        const size_t head = 0x20 + size_t(View(m_open).u32(0x0C));
        need(head);
        const View v(m_open);
        const size_t count = std::min<size_t>(v.u32(0x28), 0x10000), entries = 0x20 + size_t(v.u32(0x2C)),
                     names = 0x20 + size_t(v.u32(0x34));
        for (size_t i = 0; i < count; i++) {
            const View e = v.from(entries + i * 20);
            const uint32_t kind = e.u32(4);
            files.push_back(kind >> 24 & 2 ? File{} :
                                             File{v.text(names + (kind & 0xFFFFFF), 64), head + e.u32(8), e.u32(12)});
        }
    }

    Bytes get(const File& file) {
        need(file.at + file.size);
        const View v = View(m_open).from(file.at);
        return unpack(View(v.data, std::min(v.size, file.size)));
    }
    Bytes get(std::string_view name) {
        const auto it = std::ranges::find(files, name, &File::name);
        return it == files.end() ? Bytes{} : get(*it);
    }

    /** What is unpacked so far, the directory at least. */
    View open() const { return m_open; }

    std::vector<File> files;  // folders keep their place, without a name

private:
    void need(size_t size) {
        if (m_open.size() < size) {
            m_open = unpack(m_packed, size);
        }
    }

    Bytes m_packed, m_open;
};

struct Chunk {
    std::string tag;
    uint32_t count;
    size_t at;
};

std::vector<Chunk> chunks(View file) {
    std::vector<Chunk> list;
    const uint32_t count = std::min<uint32_t>(file.u32(0), 256);
    for (uint32_t i = 0; i < count; i++) {
        const View e = file.from(4 + size_t(i) * 12);
        if (e.u32(8) < file.size) {
            list.push_back({e.text(0, 4), std::min<uint32_t>(e.u32(4), 4096), e.u32(8)});
        }
    }
    return list;
}

// ---- JSON ----

void quote(std::string& out, std::string_view s) {
    out += '"';
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<uint8_t>(c) < 0x20) {
            out += ' ';
        } else {
            out += c;
        }
    }
    out += '"';
}

/** Appends the values, separated by commas. */
template <typename... T>
void values(std::string& out, T... v) {
    bool first = true;
    ((out += first ? "" : ",", out += std::to_string(v), first = false), ...);
}

int whole(float v) {
    return static_cast<int>(std::lround(std::clamp(v, -1.0e7f, 1.0e7f)));
}

// ---- what is read ----

enum PlaceKind { Hearts, Items, Rupees, Supplies, DungeonItems, Poes, Bugs, Skills };

struct Spot {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct Exit {
    std::string stage;
    int start, room;
};

struct Place {
    PlaceKind kind;
    uint8_t item;
    int stage, room;
    Spot at;
    int floor;
    Flag flag;
};

struct Room {
    int number = 0;
    int minFloor = 0, maxFloor = 0;
    // Where the map draws it, from where the game has it: turned, then moved (dMapInfo_n::correctionOriginPos).
    float moveX = 0.0f, moveZ = 0.0f;
    int turn = 0;

    Spot on_map(const Spot& at) const {
        const float angle = static_cast<float>(turn) * 3.14159265f / 32768.0f, s = std::sin(angle), c = std::cos(angle);
        return {at.x * c + at.z * s + moveX, at.y, at.z * c - at.x * s + moveZ};
    }
    std::string shape;  // the polygons, as JSON; empty when the game has no map of it
    std::vector<Exit> exits;
    std::map<int, Spot> starts;
};

struct Stage {
    std::string name;
    int index = 0;
    uint8_t table = 0;
    uint16_t title = 0;
    float gap = 0.0f, up = 0.0f, down = 0.0f;  // height of its floors and where one becomes the next
    std::map<int, Room> rooms;

    int floor_of(const Room& room, float y) const {  // dMapInfo_c::calcFloorNo
        if (gap <= 0.0f) {
            return 0;
        }
        int floor = static_cast<int>(std::floor(y / gap));
        const float base = static_cast<float>(floor) * gap;
        if (y >= 0.5f * (base + up + base + gap - down)) {
            floor++;
        }
        return std::clamp(floor, room.minFloor, std::max(room.minFloor, room.maxFloor));
    }
};

struct Dungeon {
    std::vector<const char*> stages;
};

const std::array<Dungeon, 9> kDungeons{{
    {{"D_MN05", "D_MN05A", "D_MN05B"}},
    {{"D_MN04", "D_MN04A", "D_MN04B"}},
    {{"D_MN01", "D_MN01A", "D_MN01B"}},
    {{"D_MN10", "D_MN10A", "D_MN10B"}},
    {{"D_MN11", "D_MN11A", "D_MN11B"}},
    {{"D_MN06", "D_MN06A", "D_MN06B"}},
    {{"D_MN07", "D_MN07A", "D_MN07B"}},
    {{"D_MN08", "D_MN08A", "D_MN08B", "D_MN08C", "D_MN08D"}},
    {{"D_MN09", "D_MN09A", "D_MN09B", "D_MN09C"}},
}};

const std::array kFields{"F_SP00", "F_SP103", "F_SP104", "F_SP108", "F_SP109", "F_SP110", "F_SP111", "F_SP112",
    "F_SP113", "F_SP114", "F_SP115", "F_SP116", "F_SP117", "F_SP118", "F_SP121", "F_SP122", "F_SP124", "F_SP125",
    "F_SP126", "F_SP127", "F_SP128"};

constexpr int kLinksHouse = 4, kLinksCellar = 7;  // of R_SP01, under it and without a way out of its own
constexpr int kMistCave = 14;               // of F_SP108, entered from room 5
constexpr Spot kMistCaveMove{-20338.0f, 0.0f, -26210.0f};  // from its entrance to where that is in the woods
constexpr uint8_t kLinksSavings = 0xED, kPurpleRupee = 0x05;

struct Inside {
    const char* stage;
    bool together;  // its rooms make one place; otherwise each is a house of its own
};

const std::array kInsides{Inside{"R_SP01", false}, Inside{"R_SP107", true}, Inside{"R_SP108", false},
    Inside{"R_SP109", false}, Inside{"R_SP110", true}, Inside{"R_SP209", true}, Inside{"R_SP128", false},
    Inside{"R_SP116", false}, Inside{"R_SP160", false}, Inside{"R_SP161", false}, Inside{"R_SP127", false},
    Inside{"D_SB10", true}, Inside{"D_SB02", true}, Inside{"D_SB04", true}, Inside{"D_SB03", true},
    Inside{"D_SB00", true}, Inside{"D_SB01", true}, Inside{"D_SB05", true}, Inside{"D_SB06", true},
    Inside{"D_SB07", true}, Inside{"D_SB08", true}, Inside{"D_SB09", true}};

constexpr uint8_t kHeartPiece = 0x21, kHeartContainer = 0x22, kPoeSoul = 0xE0, kSkill = 0xFF;

/** The bugs' objects and the item each gives; the female is the next one. */
const std::map<std::string, uint8_t, std::less<>> kBugs{{"kab_o", 0xC0}, {"I_Cho", 0xC2}, {"I_Kuw", 0xC4},
    {"I_Bat", 0xC6}, {"I_Nan", 0xC8}, {"I_Dan", 0xCA}, {"I_Kam", 0xCC}, {"I_Ten", 0xCE}, {"I_Kat", 0xD0},
    {"I_Tom", 0xD2}, {"I_Ari", 0xD4}, {"I_Kag", 0xD6}};

PlaceKind kind_of(uint8_t item) {
    if (item == kHeartPiece || item == kHeartContainer) {
        return Hearts;
    }
    if (item >= 0x01 && item <= 0x07) {
        return Rupees;
    }
    if ((item >= 0x0A && item <= 0x12) || (item >= 0x16 && item <= 0x1D) || item == 0x00 || item == 0x1F) {
        return Supplies;
    }
    if (item == 0x20 || (item >= 0x23 && item <= 0x27) || item == 0xEE || item == 0xF3 || item == 0xF6 ||
        (item >= 0xF9 && item <= 0xFD))
    {
        return DungeonItems;
    }
    return Items;
}

class Builder {
public:
    explicit Builder(const Source& source) : m_source(source) {}

    GuideData run() {
        read_messages();
        for (const auto& name : kFields) {
            read_stage(name);
        }
        for (const auto& dungeon : kDungeons) {
            for (const auto& name : dungeon.stages) {
                read_stage(name);
            }
        }
        for (const auto& inside : kInsides) {
            read_stage(inside.stage);
        }

        for (const auto& place : m_places) {
            m_out.flags.push_back(place.flag);
        }
        std::string& out = m_out.json;
        out = "{\"world\":";
        write_world();
        out += ",\"dungeons\":";
        write_dungeons();
        out += ",\"insides\":";
        write_insides();
        out += ",\"stages\":[";
        for (size_t i = 0; i < m_stages.size(); i++) {
            const Stage& s = *m_stages[i];
            out += i != 0 ? ",[" : "[";
            quote(out, s.name);
            out += ',';
            values(out, whole(s.gap), whole(s.up), whole(s.down));
            out += ']';
        }
        out += "],\"places\":[";
        for (size_t i = 0; i < m_places.size(); i++) {
            const Place& p = m_places[i];
            out += i != 0 ? ",[" : "[";
            values(out, static_cast<int>(p.kind), int(p.item), p.stage, p.room, whole(p.at.x), whole(p.at.y),
                whole(p.at.z), p.floor);
            out += ']';
        }
        out += "],\"names\":{";
        bool first = true;
        for (int item = 0; item < 0xFF; item++) {
            const std::string name = message(0x165 + item);
            if (!name.empty()) {
                out += first ? "" : ",";
                first = false;
                quote(out, std::to_string(item));
                out += ':';
                quote(out, name);
            }
        }
        out += "}}";
        write_icons();
        return std::move(m_out);
    }

private:
    std::optional<Archive> archive(const std::string& path) {
        auto bytes = m_source.read(path);
        if (!bytes || bytes->size() < 0x40) {
            return std::nullopt;
        }
        return Archive(std::move(*bytes));
    }

    // ---- names ----

    void read_messages() {
        if (auto arc = archive(m_source.messages + "/bmgres.arc")) {
            m_text = arc->get("zel_00.bmg");
        }
        const View v(m_text);
        const size_t entry = v.u16(0x2A), strings = 0x20 + size_t(v.u32(0x24)) + 8;
        for (size_t i = 0; entry != 0 && i < v.u16(0x28); i++) {
            const View e = v.from(0x30 + i * entry);
            m_messages.emplace(e.u16(4), strings + e.u32(0));
        }
    }

    std::string message(int id) const {
        const auto it = m_messages.find(static_cast<uint16_t>(id));
        if (it == m_messages.end()) {
            return {};
        }
        const View v(m_text);
        std::string s;
        for (size_t at = it->second; v.u8(at) != 0 && s.size() < 200;) {
            if (v.u8(at) == 0x1A) {  // a control code, with its length
                at += std::max<uint8_t>(v.u8(at + 1), 2);
                continue;
            }
            s += static_cast<char>(v.u8(at++));
        }
        return m_source.toUtf8(s);
    }

    // ---- stages ----

    void read_stage(const std::string& name) {
        auto arc = archive("/res/Stage/" + name + "/STG_00.arc");
        if (!arc) {
            return;
        }
        auto owned = std::make_unique<Stage>();
        Stage& stage = *owned;
        stage.name = name;
        stage.index = static_cast<int>(m_stages.size());
        m_stages.push_back(std::move(owned));

        const Bytes info = arc->get("stage.dzs");
        const View v(info);
        const auto list = chunks(v);
        for (const auto& c : list) {
            if (c.tag == "STAG") {
                const View s = v.from(c.at);
                stage.table = s.u8(9) >> 1 & 0x1F;
                stage.title = s.u16(0x2A);
                stage.gap = s.s16(0x1A);
                stage.up = std::fabs(static_cast<float>(s.s16(0x1C)));
                stage.down = std::fabs(static_cast<float>(s.s16(0x1E)));
            }
        }
        for (const auto& file : arc->files) {  // the maps of the rooms
            int number = 0;
            if (std::sscanf(file.name.c_str(), "room%d.dzs", &number) == 1) {
                const Bytes bytes = arc->get(file);
                read_map(stage, number, bytes);
            }
        }
        std::vector<std::pair<int, Bytes>> rooms;
        for (int number = 0; number < 64; number++) {
            char path[64];
            std::snprintf(path, sizeof(path), "/res/Stage/%s/R%02d_00.arc", name.c_str(), number);
            if (auto room = archive(path)) {
                rooms.emplace_back(number, room->get("room.dzr"));
                stage.rooms[number].number = number;
            }
        }
        const int only = rooms.size() == 1 ? rooms[0].first : -1;
        if (name == "F_SP108") {
            stage.rooms[kMistCave].moveX = kMistCaveMove.x;
            stage.rooms[kMistCave].moveZ = kMistCaveMove.z;
        }
        read_objects(stage, only, v);
        for (const auto& [number, bytes] : rooms) {
            read_objects(stage, number, bytes);
        }
    }

    void read_map(Stage& stage, int number, View v) {
        Room& room = stage.rooms[number];
        room.number = number;
        for (const auto& c : chunks(v)) {
            if (c.tag == "FILI" && c.count != 0) {
                room.minFloor = static_cast<int8_t>(v.u8(c.at + 0x10));
                room.maxFloor = static_cast<int8_t>(v.u8(c.at + 0x11));
                room.moveX = v.f32(c.at + 0x14);
                room.moveZ = v.f32(c.at + 0x18);
                room.turn = static_cast<int16_t>(v.u16(c.at + 0x1C));
            } else if (c.tag == "MPAT" && c.count != 0) {
                room.shape = shape(v.from(c.at), stage.table);
            }
        }
    }

    /** dDrawPath_c::room_class: [points, [[floor, [[flag, wanted, [polygon...], [line...]]...]]...]]. */
    std::string shape(View v, uint8_t table) {
        std::string floors;
        size_t points = 0;
        const auto indices = [&](size_t at, int count) {
            for (int i = 0; i < count; i++) {
                const uint16_t index = v.u16(at + size_t(i) * 2);
                points = std::max<size_t>(points, index + size_t(1));
                floors += ',';
                floors += std::to_string(index);
            }
        };
        for (int f = 0; f < v.u8(0); f++) {
            const View floor = v.from(v.u32(4) + size_t(f) * 8);
            floors += f != 0 ? ",[" : "[";
            values(floors, int(static_cast<int8_t>(floor.u8(0))));
            floors += ",[";
            for (int g = 0; g < floor.u8(1); g++) {
                const View group = v.from(floor.u32(4) + size_t(g) * 0x14);
                floors += g != 0 ? ",[" : "[";
                // From 0x80 on the switches last only while the stage does: as if never pressed.
                const uint8_t number = group.u8(0);
                values(floors, number < 0x80 ? map_flag({Flag::Kind::Switch, table, number}) : -1,
                    number < 0x80 || number == 0xFF ? int(group.u8(1)) : 2 + (group.u8(1) != 0));
                floors += ",[";
                bool first = true;
                for (int i = 0; i < group.u8(4); i++) {
                    const View poly = v.from(group.u32(0x10) + size_t(i) * 8);
                    if ((poly.u8(0) & 0x40) == 0 && poly.u8(1) >= 3) {
                        floors += first ? "[" : ",[";
                        first = false;
                        values(floors, poly.u8(0) & 0x3F);
                        indices(poly.u32(4), poly.u8(1));
                        floors += ']';
                    }
                }
                floors += "],[";
                first = true;
                for (int i = 0; i < group.u8(2); i++) {
                    const View line = v.from(group.u32(8) + size_t(i) * 8);
                    if ((line.u8(0) & 0x40) == 0 && line.u8(1) != 0 && line.u8(1) < 3 && line.u8(2) >= 2) {
                        floors += first ? "[" : ",[";
                        first = false;
                        values(floors, int(line.u8(1)));
                        indices(line.u32(4), line.u8(2));
                        floors += ']';
                    }
                }
                floors += "]]";
            }
            floors += "]]";
        }
        std::string out = "[[";
        const View at = v.from(v.u32(8));
        for (size_t i = 0; i < points; i++) {
            out += i != 0 ? "," : "";
            values(out, whole(at.f32(i * 8)), whole(at.f32(i * 8 + 4)));
        }
        return out + "],[" + floors + "]]";
    }

    int map_flag(const Flag& flag) {
        auto it = std::ranges::find(m_mapFlags, flag);
        if (it == m_mapFlags.end()) {
            it = m_mapFlags.insert(it, flag);
        }
        return static_cast<int>(it - m_mapFlags.begin());
    }

    void read_objects(Stage& stage, int number, View v) {
        Room& room = stage.rooms[number];
        for (const auto& c : chunks(v)) {
            const std::string kind = c.tag.substr(0, 3);
            if (c.tag == "SCLS") {
                for (uint32_t i = 0; i < c.count; i++) {
                    const View e = v.from(c.at + size_t(i) * 13);
                    room.exits.push_back({e.text(0, 8), e.u8(8), static_cast<int8_t>(e.u8(9))});
                }
                continue;
            }
            const bool player = c.tag == "PLYR";
            if (!player && kind != "TRE" && kind != "ACT" && kind != "TGO") {
                continue;
            }
            if (stage.name == "R_SP01" && c.tag == "TRE8") {
                continue;  // a second chest in Link's cellar, of a version of the house the game does not play in
            }
            for (uint32_t i = 0; i < c.count; i++) {
                const View e = v.from(c.at + size_t(i) * 32);
                if (e.size < 32) {
                    break;
                }
                const Spot at{e.f32(12), e.f32(16), e.f32(20)};
                if (player) {
                    room.starts.emplace(e.u16(28) & 0xFF, at);
                } else {
                    read_object(stage, room, number, e, at);
                }
            }
        }
        if (number < 0) {
            stage.rooms.erase(number);  // the stage's own objects belong to no room
        }
    }

    void read_object(const Stage& stage, const Room& room, int number, View e, const Spot& at) {
        const std::string name = e.text(0, 8);
        const uint32_t params = e.u32(8);
        const uint8_t table = stage.table, second = params >> 8 & 0xFF;
        const auto add = [&](PlaceKind kind, uint8_t item, Flag flag) {
            if (item == kLinksSavings) {
                item = kPurpleRupee;
                kind = Rupees;
            }
            // The same thing is there once for each moment of the story.
            const bool known = std::ranges::any_of(m_places, [&](const Place& p) { return p.flag == flag; });
            if (!known) {
                m_places.push_back({kind, item, stage.index, number, room.on_map(at), stage.floor_of(room, at.y), flag});
            }
        };
        if (name.starts_with("tboxEL")) {
            return;  // barrels
        }
        if (name.starts_with("tbox") && name != "tbox_sw") {
            const uint8_t item = e.u16(28) >> 8;
            if (item != 0xFF) {
                add(kind_of(item), item, {Flag::Kind::Chest, table, static_cast<uint8_t>(params >> 6 & 0x3F)});
            }
        } else if (name == "itemKey") {
            add(DungeonItems, params & 0xFF, {Flag::Kind::Chest, table, static_cast<uint8_t>(second & 0x3F)});
        } else if (name == "item" || name == "htPiece" || name == "htCase") {
            if (second >= 0x80 && second < 0xA0) {  // the others are back every time
                add(kind_of(params & 0xFF), params & 0xFF, {Flag::Kind::Item, table, static_cast<uint8_t>(second - 0x80)});
            }
        } else if (name == "E_hp" || name == "E_po") {
            const bool boss = name == "E_po" && (params & 0xFF) > 3;  // the four of the Arbiter's Grounds have a soul
            if (second < 0x80 && !boss) {
                add(Poes, kPoeSoul, {Flag::Kind::Switch, table, second});
            }
        } else if (name == "GWolf") {
            // The wolf waits here once called; the last byte 1 marks where it is heard of instead.
            if (second >= 1 && second <= 7 && (params & 0xFF) != 1 && (params & 0xFF) != 2) {
                add(Skills, kSkill, {Flag::Kind::Skill, 0, static_cast<uint8_t>(second - 1)});
            }
        } else if (const auto bug = kBugs.find(name); bug != kBugs.end()) {
            if ((params & 0x0F) != 1 && stage.name != "R_SP160") {  // those are in Agitha's house, already given
                const uint8_t item = bug->second + (params >> 4 & 1);
                add(Bugs, item, {Flag::Kind::FirstGet, 0, item});
            }
        }
    }

    const Stage* stage_named(std::string_view name) const {
        const auto it = std::ranges::find_if(m_stages, [&](const auto& s) { return s->name == name; });
        return it == m_stages.end() ? nullptr : it->get();
    }

    // ---- the page's lists ----

    void write_world() {
        std::string& out = m_out.json;
        out += '[';
        auto arc = archive("/res/FieldMap/Field0.arc");
        const Bytes bytes = arc ? arc->get("field.dat") : Bytes{};
        const View v(bytes);
        std::map<int, Spot> regions;
        for (int i = 0; i < v.u8(v.u32(8)); i++) {
            const View r = v.from(v.u32(8) + 4 + size_t(i) * 40);
            regions[r.u8(0)] = {r.f32(4), 0.0f, r.f32(8)};
        }
        bool first = true;
        for (int i = 0; i < v.u8(v.u32(4)); i++) {
            const View e = v.from(v.u32(4) + 4 + size_t(i) * 20);
            const std::string name = e.text(0, 8);
            const Stage* stage = stage_named(name);
            const int only = e.u8(8), region = e.u8(9);
            if (stage == nullptr) {
                continue;
            }
            const Spot origin{e.f32(12) + regions[region].x, 0.0f, e.f32(16) + regions[region].z};
            for (const auto& [number, room] : stage->rooms) {
                if (only != 0xFF && only != number) {
                    continue;
                }
                // The cave has no map; what the field's has under its number is not where it is.
                std::string map = name == "F_SP108" && number == kMistCave ? "[[],[]]" : field_shape(*arc, *stage, number);
                if (map.empty()) {
                    continue;
                }
                m_origins[{stage->index, number}] = origin;
                out += first ? "[" : ",[";
                first = false;
                values(out, stage->index, number, region, whole(origin.x), whole(origin.z), whole(room.moveX), whole(room.moveZ), room.turn);
                out += ',';
                quote(out, message(e.u16(10)));
                out += ',' + map + ']';
            }
        }
        out += ']';
    }

    /** The archive has a folder for each stage, all with the same file names. */
    std::string field_shape(Archive& arc, const Stage& stage, int number) {
        if (m_fieldFiles.empty()) {
            const View v = arc.open();
            const size_t nodes = 0x20 + size_t(v.u32(0x24)), names = 0x20 + size_t(v.u32(0x34));
            for (uint32_t n = 0; n < v.u32(0x20); n++) {
                const View node = v.from(nodes + size_t(n) * 16);
                std::string folder = v.text(names + node.u32(4), 32);
                for (size_t f = node.u32(12), end = f + node.u16(10); f < end && f < arc.files.size(); f++) {
                    m_fieldFiles[folder + "/" + arc.files[f].name] = f;
                }
            }
        }
        std::string folder = stage.name;
        std::ranges::transform(folder, folder.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
        const auto it = m_fieldFiles.find(folder + "/room" + std::to_string(number) + ".dzs");
        if (it == m_fieldFiles.end()) {
            return {};
        }
        const Bytes bytes = arc.get(arc.files[it->second]);
        const View v(bytes);
        for (const auto& c : chunks(v)) {
            if (c.tag == "MPAT" && c.count != 0) {
                return shape(v.from(c.at), stage.table);
            }
        }
        return {};
    }

    /** Where in the world an inside is entered: the start point an exit of its rooms leads to, through others if needed. */
    std::string door(const Stage& stage, int number) const {
        std::vector<std::pair<const Stage*, int>> queue{{&stage, number}};
        for (size_t i = 0; i < queue.size() && queue.size() < 200; i++) {
            const auto [from, only] = queue[i];
            for (const auto& [n, room] : from->rooms) {
                if (only >= 0 && n != only) {
                    continue;
                }
                for (const auto& exit : room.exits) {
                    const Stage* to = stage_named(exit.stage);
                    if (to == nullptr || (stage.name == "R_SP107" && to->name == "F_SP104")) {
                        continue;  // the story sends him from the sewers to Ordon; they are under the castle
                    }
                    const auto origin = m_origins.find({to->index, exit.room});
                    const auto target = to->rooms.find(exit.room);
                    if (origin != m_origins.end() && target != to->rooms.end()) {
                        const auto start = target->second.starts.find(exit.start);
                        if (start != target->second.starts.end()) {
                            std::string out = "[";
                            values(out, whole(start->second.x + origin->second.x),
                                whole(start->second.z + origin->second.z), to->index, exit.room);
                            return out + "]";
                        }
                    }
                    if (std::ranges::find(queue, std::pair{to, exit.room}) == queue.end()) {
                        queue.emplace_back(to, exit.room);
                    }
                }
            }
        }
        return "null";
    }

    void write_rooms(const Stage& stage, int only, bool& first) {
        for (const auto& [number, room] : stage.rooms) {
            if ((only >= 0 && number != only) || room.shape.empty()) {
                continue;
            }
            m_out.json += first ? "[" : ",[";
            first = false;
            values(m_out.json, stage.index, number, room.minFloor, room.maxFloor, whole(room.moveX), whole(room.moveZ), room.turn);
            m_out.json += ',' + room.shape + ']';
        }
    }

    void write_dungeons() {
        std::string& out = m_out.json;
        out += '[';
        bool firstDungeon = true;
        for (const auto& dungeon : kDungeons) {
            const Stage* main = stage_named(dungeon.stages[0]);
            if (main == nullptr) {
                continue;
            }
            out += firstDungeon ? "[" : ",[";
            firstDungeon = false;
            values(out, int(main->table));
            out += ',';
            quote(out, message(main->title));
            out += ',' + door(*main, -1) + ",[";
            bool first = true;
            write_rooms(*main, -1, first);  // the map of the first stage has the bosses' rooms of the others too
            out += "]]";
        }
        out += ']';
    }

    void write_insides() {
        std::string& out = m_out.json;
        out += '[';
        bool firstInside = true;
        for (const auto& inside : kInsides) {
            const Stage* stage = stage_named(inside.stage);
            if (stage == nullptr) {
                continue;
            }
            std::vector<int> numbers;
            for (const auto& [number, room] : stage->rooms) {
                const bool cellar = stage->name == "R_SP01" && number == kLinksCellar;
                if (!inside.together && !cellar) {
                    numbers.push_back(number);
                }
            }
            if (inside.together) {
                numbers.push_back(-1);
            }
            for (const int number : numbers) {
                out += firstInside ? "[" : ",[";
                firstInside = false;
                values(out, stage->index, number);
                out += ',' + door(*stage, number) + ",[";
                bool first = true;
                write_rooms(*stage, number, first);
                if (stage->name == "R_SP01" && number == kLinksHouse) {
                    write_rooms(*stage, kLinksCellar, first);
                }
                out += "]]";
            }
        }
        out += "],\"mapFlags\":" + std::to_string(m_places.size());
        m_out.flags.insert(m_out.flags.end(), m_mapFlags.begin(), m_mapFlags.end());
    }

    // ---- pictures of the items ----

    struct Picture {
        int width = 0, height = 0;
        std::vector<std::array<uint8_t, 4>> pixels;
    };

    /** A ResTIMG in one of the two formats the icons use: IA4 and C8 with an IA8, RGB565 or RGB5A3 palette. */
    static Picture picture(View v) {
        const int format = v.u8(0), width = v.u16(2), height = v.u16(4);
        if ((format != 9 && format != 2) || width == 0 || height == 0 || width > 128 || height > 128) {
            return {};
        }
        Picture p{width, height, std::vector<std::array<uint8_t, 4>>(size_t(width) * height)};
        const auto five = [](int c) { return static_cast<uint8_t>(c << 3 | c >> 2); };
        const auto colour = [&](uint8_t texel) -> std::array<uint8_t, 4> {
            if (format == 2) {
                const auto grey = static_cast<uint8_t>((texel & 15) * 17);
                return {grey, grey, grey, static_cast<uint8_t>((texel >> 4) * 17)};
            }
            const uint16_t c = v.u16(v.u32(0x0C) + size_t(texel) * 2);
            if (v.u8(9) == 0) {
                const auto grey = static_cast<uint8_t>(c);
                return {grey, grey, grey, static_cast<uint8_t>(c >> 8)};
            }
            if (v.u8(9) == 1) {
                return {five(c >> 11), static_cast<uint8_t>((c >> 5 & 63) << 2 | (c >> 9 & 3)), five(c & 31), 255};
            }
            if (c & 0x8000) {
                return {five(c >> 10 & 31), five(c >> 5 & 31), five(c & 31), 255};
            }
            return {static_cast<uint8_t>((c >> 8 & 15) * 17), static_cast<uint8_t>((c >> 4 & 15) * 17),
                static_cast<uint8_t>((c & 15) * 17), static_cast<uint8_t>((c >> 12 & 7) * 255 / 7)};
        };
        const int across = (width + 7) / 8;  // blocks of 8x4 texels
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                const size_t at = v.u32(0x1C) + size_t(y / 4 * across + x / 8) * 32 + size_t(y % 4) * 8 + x % 8;
                p.pixels[size_t(y) * width + x] = colour(v.u8(at));
            }
        }
        return p;
    }

    /** Some pictures are grey, for the game to colour: from one colour to another, with a second picture on top. */
    struct Tint {
        uint8_t first, last;
        std::array<uint8_t, 3> dark, light;
        const char* over;
    };

    void write_icons() {
        static constexpr const char* rupee = "im_zelda_item_icon_rupy_l_13.bti";
        static const std::array tints{Tint{0x01, 0x01, {0, 0x60, 0}, {0x60, 0xFF, 0}, rupee},
            Tint{0x02, 0x02, {0, 0, 0xC0}, {0, 0xFF, 0xFF}, rupee},
            Tint{0x03, 0x03, {0xA0, 0x60, 0}, {0xFF, 0xFF, 0}, rupee},
            Tint{0x04, 0x04, {0xA0, 0, 0}, {0xFF, 0x80, 0x80}, rupee},
            Tint{0x05, 0x05, {0x40, 0, 0x60}, {0xBE, 0x40, 0xFF}, rupee},
            Tint{0x06, 0x06, {0xE0, 0, 0}, {0xFF, 0xC0, 0}, rupee},
            Tint{0x07, 0x07, {0x40, 0x40, 0x40}, {0xC0, 0xC0, 0xC0}, rupee}};
        auto arc = archive("/res/Layout/itemicon.arc");
        if (!arc) {
            return;
        }
        for (int item = 0; item < 0xFF; item++) {
            const int index = m_source.itemTexture(static_cast<uint8_t>(item));
            if (index < 0 || static_cast<size_t>(index) >= arc->files.size() || arc->files[index].name.empty()) {
                continue;
            }
            const bool filler = arc->files[index].name == "im_zelda_item_icon_rupy_13.bti" && (item < 0x01 || item > 0x07);
            if (filler) {
                continue;  // items without a picture have the rupee's
            }
            const Bytes bytes = arc->get(arc->files[index]);
            Picture p = picture(bytes);
            if (p.pixels.empty()) {
                continue;
            }
            const auto tint = std::ranges::find_if(tints, [&](const Tint& t) { return item >= t.first && item <= t.last; });
            if (tint != tints.end()) {
                const Bytes top = arc->get(tint->over);
                const Picture over = picture(top);
                for (size_t i = 0; i < p.pixels.size(); i++) {
                    auto& c = p.pixels[i];
                    for (int k = 0; k < 3; k++) {
                        c[k] = static_cast<uint8_t>((tint->dark[k] * (255 - c[k]) + tint->light[k] * c[k]) / 255);
                    }
                    if (over.pixels.size() == p.pixels.size()) {
                        const auto& o = over.pixels[i];
                        for (int k = 0; k < 3; k++) {
                            c[k] = static_cast<uint8_t>((c[k] * (255 - o[3]) + o[k] * o[3]) / 255);
                        }
                        c[3] = std::max(c[3], o[3]);
                    }
                }
            }
            m_out.icons.insert(m_out.icons.end(),
                {static_cast<uint8_t>(item), static_cast<uint8_t>(p.width), static_cast<uint8_t>(p.height), 0});
            for (const auto& c : p.pixels) {
                m_out.icons.insert(m_out.icons.end(), c.begin(), c.end());
            }
        }
    }

    const Source& m_source;
    GuideData m_out;
    Bytes m_text;
    std::map<uint16_t, size_t> m_messages;
    std::vector<std::unique_ptr<Stage>> m_stages;
    std::vector<Place> m_places;
    std::vector<Flag> m_mapFlags;
    std::map<std::pair<int, int>, Spot> m_origins;
    std::map<std::string, size_t> m_fieldFiles;
};

}  // namespace

GuideData build_guide_data(const Source& source) {
    return Builder(source).run();
}

}  // namespace dusk::web_guide
