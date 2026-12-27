// Runs the web guide's reader (src/dusk/web_guide/guide_data.cpp) alone, on files copied out of a disc.
//   g++ -std=c++20 -O2 -I src/dusk/web_guide tools/web_guide/test_guide_data.cpp src/dusk/web_guide/guide_data.cpp -o test_guide_data
//   ./test_guide_data <folder with the disc's "res"> <messages folder> <output folder> [item pictures: "item index" lines]
// It writes data.json, icons.bin and flags.txt, what serve.py needs to try the page without the game.
#include "guide_data.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>

int main(int argc, char** argv) {
    if (argc < 4) {
        std::puts("usage: test_guide_data <disc> <messages> <output> [item pictures]");
        return 1;
    }
    const std::string disc = argv[1], out = argv[3];
    std::map<int, int> pictures;
    if (argc > 4) {
        std::ifstream f(argv[4]);
        for (int item, index; f >> item >> index;) {
            pictures[item] = index;
        }
    }
    size_t files = 0, read = 0;
    dusk::web_guide::Source source;
    source.messages = argv[2];
    source.read = [&](const std::string& path) -> std::optional<dusk::web_guide::Bytes> {
        std::ifstream f(disc + path, std::ios::binary);
        if (!f) {
            return std::nullopt;
        }
        dusk::web_guide::Bytes b{std::istreambuf_iterator<char>(f), {}};
        files++;
        read += b.size();
        return b;
    };
    source.toUtf8 = [](std::string_view s) {
        std::string t;
        for (const char c : s) {
            const auto u = static_cast<unsigned char>(c);
            if (u < 0x80) {
                t += c;
            } else {
                t += static_cast<char>(0xC0 | u >> 6);
                t += static_cast<char>(0x80 | (u & 63));
            }
        }
        return t;
    };
    source.itemTexture = [&](uint8_t item) { return pictures.contains(item) ? pictures[item] : -1; };
    const auto data = dusk::web_guide::build_guide_data(source);
    std::ofstream(out + "/data.json", std::ios::binary) << data.json;
    std::ofstream(out + "/icons.bin", std::ios::binary).write(reinterpret_cast<const char*>(data.icons.data()), static_cast<std::streamsize>(data.icons.size()));
    std::ofstream flags(out + "/flags.txt");
    for (const auto& f : data.flags) {
        flags << int(f.kind) << ' ' << int(f.table) << ' ' << int(f.number) << '\n';
    }
    std::printf("%zu files, %zu bytes read; data %zu, icons %zu, flags %zu\n", files, read, data.json.size(), data.icons.size(), data.flags.size());
}
