#pragma once

class J3DModel;
class J3DShape;

namespace dusk::shadow {

// Leaves a shape of this model out of the real shadows of the current frame. The shapes
// belong to the model data, which other actors share, so hide() cannot be used for this.
void hideShape(J3DModel* model, J3DShape* shape);

}  // namespace dusk::shadow
