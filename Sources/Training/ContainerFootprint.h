#pragma once
// Placement geometry shared by the server and the client: the point a
// container model is drawn at and the map cells its box occupies. Both
// sides collide players against these cells (the server simulates the
// authoritative copy, the client its local prediction), so they must
// derive exactly the same cells from the same wire data.
#include <cmath>
#include <cstdint>

namespace training {

// The cells a standing box occupies and the point its model is drawn
// at. x0/x1 and y0/y1 are inclusive; the occupied cells run from z_top
// up to the cell just below the ground plane (z - 1). x1 < x0 means the
// box covers no cell past its halfway point, so it owns no cell and
// only the anchor is defined.
struct ContainerFootprint {
    float anchor_x = 0.0F;  // the model's draw anchor (x)
    float anchor_y = 0.0F;  // the model's draw anchor (y)
    int x0 = 0, x1 = -1;    // cells the box occupies (x, inclusive)
    int y0 = 0, y1 = -1;    // cells the box occupies (y, inclusive)
    int z_top = 0;          // the topmost cell the box occupies
};

// Computes the footprint of a box of vox_x * vox_y * vox_z voxels at
// `scale` blocks per voxel, resting on ground plane z (z grows down:
// the plane's own cell is z, the box occupies z - 1 and above). x and y
// are the cell carried on the wire; the anchor sits inside it.
// A positive `hitbox` caps the cells at that many blocks of
// height below the plane, however tall the model is: a table
// lends the map one block however high its top stands.
// `back` names the wall direction the box's back stands flush
// against (0: +x, 1: +y, 2: -x, 3: -y); -1, the default, keeps
// the box centred on its cell the way a crate stands.
inline ContainerFootprint container_footprint(int vox_x, int vox_y,
                                              int vox_z, float scale,
                                              int x, int y, int z,
                                              float hitbox = 0.0F,
                                              int back = -1) {
    ContainerFootprint out;
    if (vox_x < 1 || vox_y < 1 || vox_z < 1 || !(scale > 0.0F))
        return out;  // invalid box: no anchor, no cells
    const float w = static_cast<float>(vox_x) * scale;
    const float d = static_cast<float>(vox_y) * scale;
    const float h = static_cast<float>(vox_z) * scale;
    // The anchor sits on the cell's centre when the box spans an odd
    // number of cells, and on the seam between two cells when even, so
    // the box's edges line up with cell seams where possible: a crate
    // two blocks wide occupies two whole cells instead of spilling
    // into a third. A box with its back to a wall instead spans that
    // axis from the wall's own face into the room: the back edge sits
    // on the face, never inside the wall, however deep the model is.
    int nx = static_cast<int>(std::lround(w));
    if (nx < 1) nx = 1;
    int ny = static_cast<int>(std::lround(d));
    if (ny < 1) ny = 1;
    float lo_x, hi_x, lo_y, hi_y;
    if (back == 0 || back == 2) {
        lo_x = back == 0 ? static_cast<float>(x) + 1.0F - w
                         : static_cast<float>(x);
        hi_x = back == 0 ? static_cast<float>(x) + 1.0F
                         : static_cast<float>(x) + w;
    } else {
        out.anchor_x = static_cast<float>(x) + ((nx & 1) ? 0.5F : 0.0F);
        lo_x = out.anchor_x - w * 0.5F;
        hi_x = out.anchor_x + w * 0.5F;
    }
    if (back == 1 || back == 3) {
        lo_y = back == 1 ? static_cast<float>(y) + 1.0F - d
                         : static_cast<float>(y);
        hi_y = back == 1 ? static_cast<float>(y) + 1.0F
                         : static_cast<float>(y) + d;
    } else {
        out.anchor_y = static_cast<float>(y) + ((ny & 1) ? 0.5F : 0.0F);
        lo_y = out.anchor_y - d * 0.5F;
        hi_y = out.anchor_y + d * 0.5F;
    }
    if (back == 0 || back == 2) out.anchor_x = (lo_x + hi_x) * 0.5F;
    if (back == 1 || back == 3) out.anchor_y = (lo_y + hi_y) * 0.5F;
    // A cell belongs to the box only when the box covers more than
    // half of it; cells covered up to half belong to neither side.
    // This is what keeps a cabinet one cell wide wherever its anchor
    // sits.
    const auto span = [](float lo, float hi, int& c0, int& c1) {
        const auto cover = [lo, hi](int c) {
            return std::min(hi, static_cast<float>(c + 1)) -
                   std::max(lo, static_cast<float>(c));
        };
        c0 = static_cast<int>(std::floor(lo));
        c1 = static_cast<int>(std::floor(hi));
        while (c0 <= c1 && cover(c0) <= 0.5F) ++c0;
        while (c1 >= c0 && cover(c1) <= 0.5F) --c1;
    };
    span(lo_x, hi_x, out.x0, out.x1);
    span(lo_y, hi_y, out.y0, out.y1);
    // The height rounds up: the topmost cell counts as occupied even
    // when only a small part of it is filled.
    out.z_top =
      static_cast<int>(std::floor(static_cast<float>(z) - h + 0.01F));
    if (hitbox > 0.0F) {
        // A prop may lend the map fewer cells than its model
        // is tall: the cap stands the column on the box's own
        // height, the same rounding the full height gets.
        const int cap = static_cast<int>(
          std::floor(static_cast<float>(z) - hitbox + 0.01F));
        if (out.z_top < cap) out.z_top = cap;
    }
    if (out.z_top > z - 1) out.z_top = z - 1;
    if (out.z_top < 0) out.z_top = 0;
    return out;
}

}  // namespace training
