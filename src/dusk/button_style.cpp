#include "dusk/button_style.hpp"

#include "JSystem/J2DGraph/J2DPicture.h"
#include "JSystem/J2DGraph/J2DScreen.h"
#include "JSystem/JUtility/JUTTexture.h"
#include "d/d_meter_HIO.h"
#include "dusk/settings.h"
#include "dusk/version.hpp"

namespace dusk::button_style {
namespace {

#include "deck_button_textures.inc"

const JUtility::TColor kClear(0, 0, 0, 0);
const JUtility::TColor kWhiteClear(255, 255, 255, 0);
const JUtility::TColor kDisc(150, 156, 166, 255);  // the lit part; the texture has the shading
const JUtility::TColor kLetter(235, 235, 230, 255);
const JUtility::TColor kIcon(200, 200, 200, 255);

const ResTIMG* timg(const u8* data) {
    return reinterpret_cast<const ResTIMG*>(data);
}

J2DPicture* picture(J2DScreen* screen, u64 tag) {
    J2DPane* pane = screen->search(tag);
    return pane != nullptr && pane->getTypeID() == 18 ? static_cast<J2DPicture*>(pane) : nullptr;
}

// Centres an unrotated w x h picture on (x, y), relative to its parent's origin. The
// origin of a pane can be its centre or a corner, and that depends on the disc.
void place(J2DPicture* pic, f32 x, f32 y, f32 w, f32 h) {
    pic->rotate(0.0f);
    pic->resize(w, h);
    // Not getBounds(): that one includes the position.
    const JGeometry::TBox2<f32>& bounds = pic->mBounds;
    pic->translate(x - (bounds.i.x + bounds.f.x) * 0.5f, y - (bounds.i.y + bounds.f.y) * 0.5f);
}

void hide(J2DScreen* screen, u64 tag) {
    // The game shows some of these panes again, so take their colour away instead.
    if (J2DPicture* pic = picture(screen, tag)) {
        pic->setCornerColor(kClear);
    }
}

struct Tint {
    u64 tag;
    const u8* texture;
};

struct Button {
    u64 base;
    f32 x, y, w, h;
    const u8* baseTexture;
    u64 text;
    f32 textW, textH;
    const u8* textTexture;
    u64 light;
};

void applyButton(J2DScreen* screen, const Button& b) {
    J2DPicture* base = picture(screen, b.base);
    if (base == nullptr) {
        return;
    }
    base->changeTexture(timg(b.baseTexture), 0);
    base->setBlackWhite(kClear, kDisc);
    base->setCornerColor(JUtility::TColor(255, 255, 255, 235));
    place(base, b.x, b.y, b.w, b.h);

    if (J2DPicture* text = picture(screen, b.text)) {
        text->changeTexture(timg(b.textTexture), 0);
        text->setBlackWhite(kWhiteClear, kLetter);
        place(text, b.x, b.y, b.textW, b.textH);
    }

    // The base has its own highlight.
    if (b.light != 0) {
        hide(screen, b.light);
    }
}

void applyTints(J2DScreen* screen) {
    static const Tint tints[] = {
        {MULTI_CHAR('a_btn'), kRoundBase},   {MULTI_CHAR('a_btn1'), kRoundBase},
        {MULTI_CHAR('b_btn'), kRoundBase},   {MULTI_CHAR('b_btn1'), kRoundBase},
        {MULTI_CHAR('abtn'), kRoundBase},    {MULTI_CHAR('b_text_a'), kTextA},
        {MULTI_CHAR('a_btn_t'), kTextA},     {MULTI_CHAR('b_text_b'), kTextB},
        {MULTI_CHAR('b_btn_t'), kTextB},     {MULTI_CHAR('b_btn_t1'), kTextB},
    };
    for (const Tint& tint : tints) {
        if (J2DPicture* pic = picture(screen, tint.tag)) {
            const bool letter = tint.texture != kRoundBase;
            pic->changeTexture(timg(tint.texture), 0);
            pic->setBlackWhite(letter ? kWhiteClear : kClear, letter ? kLetter : kDisc);
        }
    }
    for (u64 light : {MULTI_CHAR('a_btn_l'), MULTI_CHAR('a_btn_l1'), MULTI_CHAR('a_btn_l2'),
                      MULTI_CHAR('b_btn_l'), MULTI_CHAR('b_btn_l1')}) {
        hide(screen, light);
    }
}

// Replaces the ornament behind the buttons, which is drawn around the GameCube ones.
// (x, y) is the centre of the diamond.
void applyWires(J2DScreen* screen, const u8* texture, f32 x, f32 y) {
    constexpr f32 kSize = 104.0f;
    J2DPane* group = screen->search(MULTI_CHAR('uzu_n'));
    if (group == nullptr) {
        return;
    }
    x -= group->getTranslateX();
    y -= group->getTranslateY();
    struct Wire {
        u64 tag;
        f32 shadow;
    };
    static const Wire wires[] = {
        {MULTI_CHAR('wire'), 0.0f},      {MULTI_CHAR('wire_s'), 1.0f},
        {MULTI_CHAR('wire_s1'), 2.0f},   {MULTI_CHAR('s_wire'), 0.0f},
        {MULTI_CHAR('s_wire_s'), 1.0f},
    };
    for (const Wire& wire : wires) {
        if (J2DPicture* pic = picture(screen, wire.tag)) {
            pic->changeTexture(timg(texture), 0);
            place(pic, x + wire.shadow * 0.5f, y + wire.shadow, kSize, kSize);
        }
    }
}

// Leaves room at the right for the sword next to B when the HUD margin is 0.
constexpr f32 kMeterShiftX = -8.0f;

void moveTo(J2DScreen* screen, u64 tag, f32 x, f32 y, f32 scale = 1.0f) {
    if (J2DPane* pane = screen->search(tag)) {
        pane->translate(x + kMeterShiftX, y);
        if (scale != 1.0f) {
            pane->scale(scale, scale);
        }
    }
}

// Most menus have only A and B in the corner, in the GameCube arrangement (B below and to
// the left of A). Put them like on the Deck: A below and to the left of B.
void applyMenuPair(J2DScreen* screen) {
    constexpr f32 kCenterX = 4.0f;
    constexpr f32 kCenterY = 5.0f;
    constexpr f32 kDistance = 29.0f;
    if (screen->search(MULTI_CHAR('uzu_n')) == nullptr) {
        return;
    }
    applyWires(screen, kWirePair, kCenterX, kCenterY);
    const auto move = [screen](u64 tag, f32 x, f32 y) {
        if (J2DPane* pane = screen->search(tag)) {
            pane->translate(x, y);
        }
    };
    // The menus add about (-0.5, 1) to A and (-1, -1) to B (see mCollectScreen).
    const f32 aX = kCenterX + 0.5f, aY = kCenterY + kDistance - 1.0f;
    const f32 bX = kCenterX + kDistance + 1.0f, bY = kCenterY + 1.0f;

    // As big as the rings of the ornament.
    static const Button pair[] = {
        {MULTI_CHAR('a_btn'), 0, 0, 38, 38, kRoundBase, MULTI_CHAR('b_text_a'), 14, 20, kTextA,
         MULTI_CHAR('a_btn_l')},
        {MULTI_CHAR('b_btn'), 0, 0, 29, 29, kRoundBase, MULTI_CHAR('b_text_b'), 10, 16, kTextB,
         MULTI_CHAR('b_btn_l')},
        {MULTI_CHAR('b_btn1'), 0, 0, 29, 29, kRoundBase, MULTI_CHAR('b_text_b'), 10, 16, kTextB,
         MULTI_CHAR('b_btn_l1')},
    };
    for (const Button& button : pair) {
        applyButton(screen, button);
    }
    move(MULTI_CHAR('abtn_n'), aX, aY);
    move(MULTI_CHAR('abtn_n1'), aX, aY);
    move(MULTI_CHAR('bbtn_n'), bX, bY);
    move(MULTI_CHAR('bbtn_n1'), bX, bY);
    // The texts end at the edge of their button.
    move(MULTI_CHAR('a_text_n'), aX - 15.0f, aY - 8.0f);
    move(MULTI_CHAR('b_text_n'), bX - 18.0f, bY - 8.0f);
}

}  // namespace

bool isSteamDeck() {
    return getSettings().game.buttonStyle.getValue() == ButtonStyle::SteamDeck;
}

void applyToScreen(J2DScreen* screen) {
    if (!isSteamDeck() || screen == nullptr) {
        return;
    }

    static const Button buttons[] = {
        // Action prompt next to the A button (zelda_game_image_button_info)
        {MULTI_CHAR('r_btn_b'), 0, 0, 40, 20, kPillBase, MULTI_CHAR('r_btn_r'), 24, 17, kTextR2,
         MULTI_CHAR('r_btn_l')},
        {MULTI_CHAR('zbtn'), 0, 1, 38, 19, kPillBase, MULTI_CHAR('z_btn_t'), 23, 16, kTextR1,
         MULTI_CHAR('z_btnl')},
        {MULTI_CHAR('a_btn2'), 0, 0, 34, 34, kRoundBase, MULTI_CHAR('a_btn_t1'), 20, 20, kTextMenu,
         0},
        {MULTI_CHAR('x_btn'), 0, 0, 32, 32, kRoundBase, MULTI_CHAR('x_btn_t'), 13, 19, kTextX,
         MULTI_CHAR('x_btn_l')},
        {MULTI_CHAR('y_btn'), 0, 0, 32, 32, kRoundBase, MULTI_CHAR('y_btn_t'), 13, 18, kTextY,
         MULTI_CHAR('y_btn_l')},
        // Item wheel (zelda_item_select_icon_message_ver2)
        {MULTI_CHAR('gr_btn'), 0, -1, 40, 20, kPillBase, MULTI_CHAR('gr_r_t'), 24, 17, kTextR2,
         MULTI_CHAR('gr_btn_l')},
        {MULTI_CHAR('r_00'), 0, -1, 40, 20, kPillBase, MULTI_CHAR('r_01'), 24, 17, kTextR2,
         MULTI_CHAR('r_btn_l')},
        {MULTI_CHAR('l_btn'), 0, -1, 40, 20, kPillBase, MULTI_CHAR('l_txt'), 24, 17, kTextL2,
         MULTI_CHAR('l_btn_l')},
        {MULTI_CHAR('xbtn'), 0, 0, 30, 30, kRoundBase, MULTI_CHAR('xbtn_t'), 12, 18, kTextX,
         MULTI_CHAR('x_btn_l')},
        {MULTI_CHAR('ybtn'), 0, 0, 30, 30, kRoundBase, MULTI_CHAR('ybtn_t'), 12, 17, kTextY,
         MULTI_CHAR('y_btn_l')},
        // Options (zelda_option_base)
        {MULTI_CHAR('g_zbtn'), 0, 0, 34, 17, kPillBase, MULTI_CHAR('g_zbtn_t'), 20, 14, kTextR1,
         MULTI_CHAR('g_zbtn_l')},
        // Letters (zelda_letter_select_base)
        {MULTI_CHAR('g_rbtn'), 0, 0, 32, 16, kPillBase, MULTI_CHAR('g_btn_t'), 20, 14, kTextR2,
         0},
        // The L of this one is built from two blocks: use the first for the label.
        {MULTI_CHAR('g_lbtn'), 0, 0, 32, 16, kPillBase, MULTI_CHAR('g_lbtn1'), 20, 14, kTextL2,
         MULTI_CHAR('g_lbtn2')},
    };

    const bool map = screen->search(MULTI_CHAR('b_text_z')) != nullptr;
    if (map) {
        // The world map has the same Z base with another letter pane.
        applyButton(screen, {MULTI_CHAR('zbtn'), 1, 6, 34, 17, kPillBase, MULTI_CHAR('b_text_z'),
                             20, 14, kTextR1, MULTI_CHAR('z_btnl')});
    }
    for (const Button& button : buttons) {
        if (map && button.base == MULTI_CHAR('zbtn')) {
            continue;
        }
        applyButton(screen, button);
    }

    // Black outlines of the X and Y shapes in the item wheel; the round base has its own.
    hide(screen, MULTI_CHAR('xbtn_b'));
    hide(screen, MULTI_CHAR('ybtn_b'));

    if (J2DPicture* stick = picture(screen, MULTI_CHAR('c_btn'))) {
        // The dungeon map has a group with this name, which picture() leaves out.
        stick->changeTexture(timg(kRightStick), 0);
        stick->setBlackWhite(kClear, kIcon);
    }

    applyTints(screen);
    applyMenuPair(screen);
}

void applyToHIO() {
    // The sword goes upright to the right of B instead of lying below it.
    const bool deck = isSteamDeck();
    g_drawHIO.mButtonBItemPosX[1] = deck ? 31.0f : 17.0f;
    g_drawHIO.mButtonBItemPosY[1] = deck ? 4.0f : 25.0f;
    g_drawHIO.mButtonBItemRotation[1] = deck ? 0.0f : 76.0f;
}

void applyToMeter(J2DScreen* screen) {
    applyToHIO();
    if (!isSteamDeck() || screen == nullptr) {
        return;
    }

    static const Button buttons[] = {
        {MULTI_CHAR('y_btn'), 0, 0, 29, 29, kRoundBase, MULTI_CHAR('b_text_y'), 12, 16, kTextY,
         MULTI_CHAR('y_btn_l')},
        {MULTI_CHAR('x_btn'), 0, 0, 29, 29, kRoundBase, MULTI_CHAR('b_text_x'), 12, 17, kTextX,
         MULTI_CHAR('x_btn_l')},
        {MULTI_CHAR('zbtn'), -3, 3, 32, 16, kPillBase, MULTI_CHAR('z_btn_t'), 20, 14, kTextR1,
         MULTI_CHAR('z_btnl')},
        {MULTI_CHAR('b_btn'), 0, 0, 28, 28, kRoundBase, MULTI_CHAR('b_text_b'), 10, 16, kTextB,
         MULTI_CHAR('b_btn_l')},
    };
    for (const Button& button : buttons) {
        applyButton(screen, button);
    }
    // As see-through as on the disc: X and Y let the ornament show, A and B do not.
    static const struct {
        u64 tag;
        u8 alpha;
    } opacity[] = {{MULTI_CHAR('x_btn'), 187}, {MULTI_CHAR('y_btn'), 187},
                   {MULTI_CHAR('zbtn'), 187},
                   {MULTI_CHAR('a_btn'), 255}, {MULTI_CHAR('b_btn'), 255}};
    for (const auto& entry : opacity) {
        if (J2DPicture* pic = picture(screen, entry.tag)) {
            pic->setCornerColor(JUtility::TColor(255, 255, 255, entry.alpha));
        }
    }
    applyTints(screen);

    // Diamond around (8, 6): Y up, X left, B right, A down. The HUD code shifts some texts
    // with these Wii discs, to suit their own layout (see drawButtonXY and presentButtonA/B).
    const bool wii = version::isLessThanWiiJpn();
    applyWires(screen, kWireDiamond, 8.0f + kMeterShiftX, 6.0f);
    // The texts of A, X and Y are level with their button and end just before its ring.
    moveTo(screen, MULTI_CHAR('abtn_n'), 8.0f, 35.0f);
    moveTo(screen, MULTI_CHAR('a_text_n'), -20.5f, wii ? 21.0f : 27.0f);
    // The HUD code adds (-2.2, -1.3) to this one.
    moveTo(screen, MULTI_CHAR('bbtn_n'), 39.2f, 7.3f);
    moveTo(screen, MULTI_CHAR('item_b_n'), 34.0f, 5.0f);
    // Below B: between X and B there is no room for the text.
    moveTo(screen, MULTI_CHAR('b_text_n'), 80.0f, wii ? 17.0f : 21.0f);
    moveTo(screen, MULTI_CHAR('xbtn_n'), -21.0f, 6.0f);
    moveTo(screen, MULTI_CHAR('item_x_n'), -43.0f, 22.0f, 0.8f);
    moveTo(screen, MULTI_CHAR('x_text_n'), wii ? -64.5f : -66.5f, wii ? -33.0f : 5.0f);
    moveTo(screen, MULTI_CHAR('ybtn_n'), 8.0f, -23.0f);
    moveTo(screen, MULTI_CHAR('item_y_n'), -13.0f, -33.0f, 0.83f);
    moveTo(screen, MULTI_CHAR('y_text_n'), -17.5f, -24.5f);
    moveTo(screen, MULTI_CHAR('zbtn_n'), 60.0f, -32.0f);
    moveTo(screen, MULTI_CHAR('midona_n'), 57.0f, -53.0f);
    moveTo(screen, MULTI_CHAR('z_text_n'), 44.0f, -38.0f);
}

void applyToTextIcon(J2DPicture* pic, int index) {
    if (!isSteamDeck() || pic == nullptr) {
        return;
    }
    const u8* texture = nullptr;
    switch (index) {
    case 3:
        texture = kIconL2;
        break;
    case 4:
        texture = kIconR2;
        break;
    case 5:
        texture = kIconX;
        break;
    case 6:
        texture = kIconY;
        break;
    case 7:
        texture = kIconR1;
        break;
    default:
        return;
    }
    pic->changeTexture(timg(texture), 0);
    if (index == 7) {
        // Z is purple; R1 looks like the other shoulder buttons.
        pic->setBlackWhite(kClear, kIcon);
    }
}

}  // namespace dusk::button_style
