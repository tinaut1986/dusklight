#pragma once

#include <string>

/**
 * The web guide (docs/web-guide.md): a page this game serves to the browsers of the local network while the setting
 * is on. It only ever sends; nothing a browser asks for changes the game.
 */
namespace dusk::web_guide {

/** Call once a frame on the game's thread. Starts and stops the server with the setting. */
void update();

void shutdown();

/** What to write in the browser, such as "192.168.1.20:8085"; empty while it is not being served. */
std::string address();

}  // namespace dusk::web_guide
