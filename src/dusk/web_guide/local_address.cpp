// Apart from the rest because the system's network headers do not go well with the game's.
#include "local_address.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace dusk::web_guide {

std::string local_address() {
    // Which of this machine's addresses the network sees; connecting a datagram socket sends nothing.
    std::string out;
    const auto s = ::socket(AF_INET, SOCK_DGRAM, 0);
#ifdef _WIN32
    if (s == INVALID_SOCKET) {
        return out;
    }
#else
    if (s < 0) {
        return out;
    }
#endif
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);
    sockaddr_in own{};
    socklen_t size = sizeof(own);
    char text[INET_ADDRSTRLEN] = {};
    if (::connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0 &&
        ::getsockname(s, reinterpret_cast<sockaddr*>(&own), &size) == 0 &&
        inet_ntop(AF_INET, &own.sin_addr, text, sizeof(text)) != nullptr)
    {
        out = text;
    }
#ifdef _WIN32
    ::closesocket(s);
#else
    ::close(s);
#endif
    return out;
}

}  // namespace dusk::web_guide
