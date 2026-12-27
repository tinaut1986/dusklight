#pragma once

class J2DPicture;
class J2DScreen;

namespace dusk::button_style {

// Fork: draws the game's own button art as Steam Deck buttons (game.buttonStyle).
// Every function does nothing when the GameCube style is selected.

bool isSteamDeck();

// Restyles the button pictures of a layout that has just been loaded. Call it before
// the CPaneMgr objects are created, because they remember the initial placement.
void applyToScreen(J2DScreen* screen);

// Same for the gameplay HUD, which also moves the buttons into the Deck's diamond.
void applyToMeter(J2DScreen* screen);

// Placement of the sword next to B, in g_drawHIO. Call it whenever that is reset.
void applyToHIO();

// Restyles one of the icons drawn inside message text (COutFont_c pane index).
void applyToTextIcon(J2DPicture* picture, int index);

}  // namespace dusk::button_style
