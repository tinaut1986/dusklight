#pragma once

#include "JSystem/J2DGraph/J2DOrthoGraph.h"
#include "d/d_com_inf_game.h"
#include "dusk/settings.h"

#include <algorithm>

namespace dusk::ui_size {

// Fork: the game's own 2D was laid out for a television of its time. These settings make it smaller.

inline f32 hud() {
    return std::clamp(getSettings().game.hudScale.getValue(), 0.5f, 2.0f);
}

inline f32 dialog() {
    return std::clamp(getSettings().game.dialogScale.getValue(), 0.5f, 1.0f);
}

// While it lives, all that is drawn through the current 2D port is scaled towards a point of the
// screen: frames, text, icons and glows alike, whoever draws them.
class ScaledPort {
public:
    ScaledPort(f32 scale, f32 x, f32 y) {
        J2DGrafContext* port = dComIfGp_getCurrentGrafPort();
        if (scale == 1.0f || port == nullptr || port->getGrafType() != 1) {
            return;
        }
        mPort = static_cast<J2DOrthoGraph*>(port);
        mBounds = *mPort->getOrtho();
        JGeometry::TBox2<f32> bounds(
            x + (mBounds.i.x - x) / scale, y + (mBounds.i.y - y) / scale,
            x + (mBounds.f.x - x) / scale, y + (mBounds.f.y - y) / scale);
        mPort->setOrthoBounds(bounds);
        mPort->setPort();  // setup2D() does not load the projection
    }

    ~ScaledPort() {
        if (mPort != nullptr) {
            mPort->setOrthoBounds(mBounds);
            mPort->setPort();  // setup2D() does not load the projection
        }
    }

    ScaledPort(const ScaledPort&) = delete;
    ScaledPort& operator=(const ScaledPort&) = delete;

private:
    J2DOrthoGraph* mPort = nullptr;
    JGeometry::TBox2<f32> mBounds;
};

}  // namespace dusk::ui_size
