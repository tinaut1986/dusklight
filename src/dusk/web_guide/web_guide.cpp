#include "dusk/web_guide/web_guide.hpp"

#include "d/actor/d_a_npc.h"
#include "d/actor/d_a_player.h"
#include "d/d_com_inf_game.h"
#include "d/d_item_data.h"
#include "dusk/language.hpp"
#include "dusk/logging.h"
#include "dusk/main.h"
#include "dusk/settings.h"
#include "dusk/version.hpp"
#include "dusk/web_guide/guide_data.hpp"
#include "dusk/web_guide/local_address.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>
#include <borealis/net.hpp>
#include <borealis/version.h>
#include <dolphin/dvd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <thread>

namespace dusk::web_guide {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace net = borealis::net;

// Not 8080: Steam listens there on a Steam Deck with developer tools.
constexpr int kFirstPort = 8085;
constexpr int kPorts = 5;
constexpr size_t kMaxClients = 24;
constexpr size_t kMaxRequest = 16 * 1024;

struct Client {
    std::string request;
    bool answered = false;
    bool events = false;
    // What this browser was last told.
    std::string meta;
    std::string state;
    std::string position;
    Clock::time_point heard;
};

std::unique_ptr<net::Context> s_net;
net::SocketId s_listener = 0;
int s_port = 0;
Clock::time_point s_nextTry;
Clock::time_point s_nextPosition;
Clock::time_point s_nextState;
Clock::time_point s_lastPlaying;
std::map<net::SocketId, Client> s_clients;
std::string s_meta;
std::string s_state;
std::string s_position;

// The disc is read once, on a thread of its own, when the first browser comes.
std::thread s_reader;
std::atomic s_readerDone = false;
std::atomic s_readerStop = false;
std::unique_ptr<GuideData> s_read;  // the reader's until s_readerDone
std::unique_ptr<GuideData> s_data;
std::string s_language;  // the messages' folder s_data and s_read are of

std::optional<Bytes> read_disc(const std::string& path) {
    DVDFileInfo file{};
    if (s_readerStop || DVDConvertPathToEntrynum(path.c_str()) < 0 || !DVDOpen(path.c_str(), &file)) {
        return std::nullopt;
    }
    const s32 size = static_cast<s32>(file.length);
    const s32 padded = (size + 31) & ~31;  // the disc is read in blocks of 32 bytes
    Bytes bytes(static_cast<size_t>(padded) + 32);
    auto* start = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(bytes.data()) + 31) & ~uintptr_t{31});
    const s32 read = size > 0 ? DVDReadPrio(&file, start, padded, 0, 3) : 0;
    DVDClose(&file);
    if (read < size) {
        return std::nullopt;
    }
    std::memmove(bytes.data(), start, static_cast<size_t>(size));
    bytes.resize(static_cast<size_t>(size));
    return bytes;
}

std::string western_to_utf8(std::string_view text) {  // Windows-1252
    static constexpr std::array<uint16_t, 32> kHigh{0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6,
        0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};
    std::string out;
    for (const char c : text) {
        uint32_t u = static_cast<uint8_t>(c);
        if (u >= 0x80 && u < 0xA0) {
            u = kHigh[u - 0x80];
        }
        if (u == 0) {
            continue;
        }
        if (u < 0x80) {
            out += static_cast<char>(u);
        } else if (u < 0x800) {
            out += static_cast<char>(0xC0 | u >> 6);
            out += static_cast<char>(0x80 | (u & 63));
        } else {
            out += static_cast<char>(0xE0 | u >> 12);
            out += static_cast<char>(0x80 | (u >> 6 & 63));
            out += static_cast<char>(0x80 | (u & 63));
        }
    }
    return out;
}

std::string japanese_to_utf8(std::string_view text) {
    std::string out;
    if (char* s = SDL_iconv_string("UTF-8", "SHIFT_JIS", text.data(), text.size())) {
        out = s;
        SDL_free(s);
    }
    return out;  // empty where the system does not know the encoding: the page then has names of its own
}

void start_reader() {
    s_language = language::msg_folder();
    s_data.reset();
    s_readerDone = false;
    s_readerStop = false;
    Source source{
        .read = read_disc,
        .toUtf8 = version::isRegionJpn() ? japanese_to_utf8 : western_to_utf8,
        .itemTexture = [](uint8_t item) { return item == dItemNo_NONE_e ? -1 : static_cast<int>(dItem_data::getTexture(item)); },
        .messages = "/res/" + s_language,
    };
    s_reader = std::thread([source = std::move(source)] {
        try {
            s_read = std::make_unique<GuideData>(build_guide_data(source));
        } catch (const std::exception& e) {
            DuskLog.error("Web guide: reading the disc failed: {}", e.what());
        }
        s_readerDone = true;
    });
}

void stop_reader() {
    if (s_reader.joinable()) {
        s_readerStop = true;
        s_reader.join();
    }
    s_read.reset();
}

void update_reader() {
    if (s_reader.joinable()) {
        if (!s_readerDone) {
            return;
        }
        s_reader.join();
        s_data = std::move(s_read);
        s_nextState = {};
        if (s_data) {
            DuskLog.info("Web guide: disc read, {} bytes of data and {} of pictures", s_data->json.size(), s_data->icons.size());
        }
    }
    if (s_language != language::msg_folder() && (s_data || (s_language.empty() && !s_clients.empty()))) {
        start_reader();
    }
}

// ---- what the page is told ----

bool playing() {
    if (dComIfGp_getPlayer(0) == nullptr || dComIfGp_getStageStagInfo() == nullptr) {
        return false;
    }
    const char* stage = dComIfGp_getStartStageName();
    return stage != nullptr && stage[0] != '\0' && std::strcmp(stage, "F_SP102") != 0;  // the title screen's
}

void append_hex(std::string& out, const std::vector<uint8_t>& bytes) {
    static constexpr char kDigits[] = "0123456789abcdef";
    for (const uint8_t b : bytes) {
        out += kDigits[b >> 4];
        out += kDigits[b & 15];
    }
}

bool flag_set(const Flag& flag, int table) {
    if (flag.kind == Flag::Kind::FirstGet) {
        return dComIfGs_isItemFirstBit(flag.number) != 0;
    }
    if (flag.kind == Flag::Kind::Skill) {
        static constexpr std::array<u32, 7> kSkills{0x0153, 0x01EC, 0x01ED, 0x01EE, 0x01EF, 0x01F0, 0x01F1};
        return flag.number < kSkills.size() && daNpcT_chkEvtBit(kSkills[flag.number]) != 0;
    }
    if (flag.table >= dSv_save_c::STAGE_MAX) {
        return false;
    }
    // The stage he is in has its flags apart, and they go back to the save when he leaves it.
    auto& info = g_dComIfG_gameInfo.info;
    const dSv_memBit_c& bits =
        flag.table == table ? info.getMemory().getBit() : info.getSavedata().getSave(flag.table).getBit();
    switch (flag.kind) {
    case Flag::Kind::Chest:
        return flag.number < 64 && bits.isTbox(flag.number);
    case Flag::Kind::Switch:
        return flag.number < 128 && bits.isSwitch(flag.number);
    default:
        return flag.number < 32 && bits.isItem(flag.number);
    }
}

std::string make_state() {
    if (!playing() || !s_data) {
        return R"({"game":false})";
    }
    char text[256];
    std::snprintf(text, sizeof(text),
        R"({"game":true,"life":%d,"lifeMax":%d,"rupees":%d,"rupeesMax":%d,"poes":%d,"keys":%d,"arrows":[%d,%d],"items":[)",
        dComIfGs_getLife(), dComIfGs_getMaxLife(), dComIfGs_getRupee(), dComIfGs_getRupeeMax(),
        dComIfGs_getPohSpiritNum(), dComIfGs_getKeyNum(), dComIfGs_getArrowNum(), dComIfGs_getArrowMax());
    std::string out = text;
    bool first = true;
    for (int slot = 0; slot < 24; slot++) {
        if (const u8 item = dComIfGs_getItem(slot, false); item != dItemNo_NONE_e) {
            out += (first ? "" : ",") + std::to_string(item);
            first = false;
        }
    }
    std::vector<uint8_t> bits(32);
    for (int item = 0; item < 256; item++) {
        if (dComIfGs_isItemFirstBit(static_cast<u8>(item))) {
            bits[item >> 3] |= 1 << (item & 7);
        }
    }
    out += R"(],"first":")";
    append_hex(out, bits);
    const int table = dStage_stagInfo_GetSaveTbl(dComIfGp_getStageStagInfo());
    bits.assign((s_data->flags.size() + 7) / 8, 0);
    for (size_t i = 0; i < s_data->flags.size(); i++) {
        if (flag_set(s_data->flags[i], table)) {
            bits[i >> 3] |= 1 << (i & 7);
        }
    }
    out += R"(","bits":")";
    append_hex(out, bits);
    return out + "\"}";
}

std::string make_position() {
    if (!playing()) {
        return R"({"game":false})";
    }
    const fopAc_ac_c* player = dComIfGp_getPlayer(0);
    char text[200];
    std::snprintf(text, sizeof(text), R"({"game":true,"s":"%.8s","r":%d,"x":%.0f,"y":%.0f,"z":%.0f,"a":%d})",
        dComIfGp_getStartStageName(), dComIfGp_roomControl_getStayNo(), player->current.pos.x, player->current.pos.y,
        player->current.pos.z, player->shape_angle.y);
    return text;
}

std::string make_meta() {
    const char* code = language::msg_folder() + 3;  // "Msgsp"
    const std::string language = std::strcmp(code, "sp") == 0 ? "es" : std::strcmp(code, "us") == 0 || std::strcmp(code, "uk") == 0 ? "en" : code;
    const DVDDiskID& disc = version::getDiskID();
    std::string out = R"({"version":")" BOREALIS_APP_DESCRIBE R"(","disc":")";
    out.append(disc.gameName, 4);
    out += R"(","lang":")";
    out += language;
    out += "\"}";
    return out;
}

// ---- the server ----

net::SendResult send(net::SocketId id, std::string_view text) {
    return s_net->send(id, std::as_bytes(std::span{text.data(), text.size()}));
}

void reply(net::SocketId id, const char* status, const char* type, std::string_view body) {
    const std::string head = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + type +
                             "\r\nContent-Length: " + std::to_string(body.size()) +
                             "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
    send(id, head);
    send(id, body);
    s_net->close(id);  // once all of it has gone
}

/** The game's files are next to the program, which may be started from any folder (as ui/i18n.cpp does). */
std::string read_page() {
#ifdef DUSK_ASSET_DIR
    const char* base = DUSK_ASSET_DIR;
#else
    const char* base = SDL_GetBasePath();
#endif
    std::string path = base != nullptr ? base : "";
    if (!path.empty() && path.back() != '/' && path.back() != '\\') {
        path += '/';
    }
    path += "res/web/guide.html";
    size_t size = 0;
    void* data = SDL_LoadFile(path.c_str(), &size);
    if (data == nullptr) {
        return {};
    }
    std::string page(static_cast<const char*>(data), size);
    SDL_free(data);
    return page;
}

void answer(net::SocketId id, Client& client) {
    client.answered = true;
    const std::string_view line = std::string_view(client.request).substr(0, client.request.find("\r\n"));
    if (!line.starts_with("GET /")) {
        reply(id, "405 Method Not Allowed", "text/plain", "Only GET\n");
        return;
    }
    const std::string_view path = line.substr(4, line.find_first_of(" ?", 4) - 4);
    if (path == "/") {
        const std::string page = read_page();
        if (page.empty()) {
            DuskLog.error("Web guide: no page: {}", SDL_GetError());
            reply(id, "500 Internal Server Error", "text/plain", "The page is missing from the game's files\n");
            return;
        }
        reply(id, "200 OK", "text/html; charset=utf-8", page);
    } else if (path == "/data" || path == "/icons") {
        if (!s_data) {
            reply(id, "503 Service Unavailable", "text/plain", "Reading the disc\n");
        } else if (path == "/data") {
            reply(id, "200 OK", "application/json", s_data->json);
        } else {
            reply(id, "200 OK", "application/octet-stream", {reinterpret_cast<const char*>(s_data->icons.data()), s_data->icons.size()});
        }
    } else if (path == "/events") {
        client.events = true;
        client.heard = Clock::now();
        send(id, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: close\r\n\r\nretry: 2000\n\n");
    } else {
        reply(id, "404 Not Found", "text/plain", "Not found\n");
    }
}

/** False when the browser no longer takes what it is sent. */
bool tell(net::SocketId id, Client& client, const char* name, const std::string& now, std::string& last) {
    if (now.empty() || now == last) {
        return true;
    }
    last = now;
    client.heard = Clock::now();
    return send(id, std::string("event: ") + name + "\ndata: " + now + "\n\n") == net::SendResult::Ok;
}

void open_server(Clock::time_point now) {
    if (now < s_nextTry) {
        return;
    }
    s_nextTry = now + 3s;
    s_net = std::make_unique<net::Context>();
    net::ListenOptions options;
    options.accepted.maxSendQueueBytes = 8 * 1024 * 1024;  // the pictures go in one piece
    options.accepted.closeTimeout = 60s;
    for (int i = 0; i < kPorts; i++) {
        const auto result = s_net->listen("tcp://0.0.0.0:" + std::to_string(kFirstPort + i), options);
        if (result.id != 0 && result.error == net::Error::None) {
            s_listener = result.id;
            s_port = kFirstPort + i;
            DuskLog.info("Web guide: listening on port {}", s_port);
            return;
        }
        DuskLog.warn("Web guide: port {} is not free: {}", kFirstPort + i, result.message);
    }
    s_net.reset();
}

void close_server() {
    s_clients.clear();
    s_net.reset();
    s_listener = 0;
    s_port = 0;
    s_nextTry = {};
}

void poll_server() {
    net::Event event;
    while (s_net->poll(event)) {
        switch (event.kind) {
        case net::Event::Kind::Accepted:
            if (s_clients.size() >= kMaxClients) {
                s_net->close(event.accepted);
            } else {
                s_clients[event.accepted].heard = Clock::now();
            }
            break;
        case net::Event::Kind::StreamData: {
            const auto it = s_clients.find(event.id);
            if (it == s_clients.end() || it->second.answered) {
                break;
            }
            Client& client = it->second;
            client.request.append(reinterpret_cast<const char*>(event.data.data()), event.data.size());
            if (client.request.find("\r\n\r\n") != std::string::npos) {
                answer(it->first, client);
            } else if (client.request.size() > kMaxRequest) {
                client.answered = true;
                s_net->close(it->first);
            }
            break;
        }
        case net::Event::Kind::Closed:
            s_clients.erase(event.id);
            if (event.id == s_listener) {
                close_server();
                s_nextTry = Clock::now() + 3s;
                return;
            }
            break;
        default:
            break;
        }
    }
}

void tell_all(Clock::time_point now) {
    if (std::ranges::none_of(s_clients, [](const auto& c) { return c.second.events; })) {
        s_nextState = {};
        s_nextPosition = {};
    } else {
        // Between two areas there is no player for a moment; the page keeps what it had.
        const bool loading = !playing() && now - s_lastPlaying < 5s;
        if (playing()) {
            s_lastPlaying = now;
        }
        if (now >= s_nextState && !loading) {
            s_nextState = now + 1s;
            s_meta = make_meta();
            s_state = make_state();
        }
        if (now >= s_nextPosition && !loading) {
            s_nextPosition = now + 250ms;
            s_position = make_position();
        }
    }
    for (auto& [id, client] : s_clients) {
        if (!client.events) {
            if (!client.answered && now - client.heard > 15s) {  // it came and asked for nothing
                client.answered = true;
                s_net->close(id);
            }
            continue;
        }
        bool ok = tell(id, client, "meta", s_meta, client.meta) && tell(id, client, "state", s_state, client.state) &&
                  tell(id, client, "position", s_position, client.position);
        if (ok && now - client.heard > 15s) {  // so that both ends notice a lost connection
            client.heard = now;
            ok = send(id, ":\n\n") == net::SendResult::Ok;
        }
        if (!ok) {
            client.events = false;
            s_net->close(id);
        }
    }
}

}  // namespace

void update() {
    if (!IsGameLaunched || !getSettings().game.webGuide) {
        if (s_net) {
            close_server();
        }
        return;
    }
    const auto now = Clock::now();
    if (!s_net) {
        open_server(now);
    }
    if (s_net) {
        poll_server();
    }
    update_reader();
    if (s_net) {
        tell_all(now);
    }
}

void shutdown() {
    close_server();
    stop_reader();
    s_data.reset();
    s_language.clear();
}

std::string address() {
    static std::string text;
    static Clock::time_point next;
    if (s_port == 0) {
        next = {};
        return {};
    }
    if (const auto now = Clock::now(); now >= next) {
        next = now + 2s;
        const std::string ip = local_address();
        text = ip + ":" + std::to_string(s_port);
    }
    return text;
}

}  // namespace dusk::web_guide
