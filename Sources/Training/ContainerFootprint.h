#pragma once
// Where a container stands, in the map's own terms: the point its draw
// sits on and the cells its box owns. One arithmetic, shared by the
// server (which stands the boxes on its map and walks its players
// against them) and the client (which draws them and walks the same
// players against its own): the two simulate the same fall, and they
// stay in step only by computing the same cells from the same word.
#include <cmath>
#include <cstdint>

namespace training {

// The cells a standing box owns and the point its draw sits on. x0/x1
// and y0/y1 are inclusive; the cells sit from z_top up to the ground
// plane's own cell below (z - 1). x1 < x0: a box that covers no cell
// past the half owns none, and only the anchor stands.
struct ContainerFootprint {
    float anchor_x = 0.0F;  // the draw's own seat (x)
    float anchor_y = 0.0F;  // the draw's own seat (y)
    int x0 = 0, x1 = -1;    // the cells the box owns (x, inclusive)
    int y0 = 0, y1 = -1;    // the cells the box owns (y, inclusive)
    int z_top = 0;          // the topmost cell the box owns
};

// The box: vox_x * vox_y * vox_z voxels at `scale` blocks a voxel,
// resting on the ground plane z (z-down: the plane's own cell is z, the
// box's run z - 1 and up). x and y name the cell the word carried; the
// anchor moves within it.
inline ContainerFootprint container_footprint(int vox_x, int vox_y,
                                              int vox_z, float scale,
                                              int x, int y, int z) {
    ContainerFootprint out;
    if (vox_x < 1 || vox_y < 1 || vox_z < 1 || !(scale > 0.0F))
        return out;  // no box: no anchor, no cells
    const float w = static_cast<float>(vox_x) * scale;
    const float d = static_cast<float>(vox_y) * scale;
    const float h = static_cast<float>(vox_z) * scale;
    // The anchor sits on the cell's own centre when the box spans an
    // odd number of cells and on the seam between two when even, so
    // the box's edges run down the cell seams wherever they can: a
    // crate two blocks wide owns two whole cells, not a bite of three.
    int nx = static_cast<int>(std::lround(w));
    if (nx < 1) nx = 1;
    int ny = static_cast<int>(std::lround(d));
    if (ny < 1) ny = 1;
    out.anchor_x = static_cast<float>(x) + ((nx & 1) ? 0.5F : 0.0F);
    out.anchor_y = static_cast<float>(y) + ((ny & 1) ? 0.5F : 0.0F);
    // A cell joins the box only where the box covers more than half of
    // it: the half-covered seams belong to nobody, which is what keeps
    // a cabinet one cell wide however its anchor sits.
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
    span(out.anchor_x - w * 0.5F, out.anchor_x + w * 0.5F, out.x0, out.x1);
    span(out.anchor_y - d * 0.5F, out.anchor_y + d * 0.5F, out.y0, out.y1);
    // The height rounds the other way: the box's own top names the
    // topmost cell, however little of it the box fills.
    out.z_top =
      static_cast<int>(std::floor(static_cast<float>(z) - h + 0.01F));
    if (out.z_top > z - 1) out.z_top = z - 1;
    if (out.z_top < 0) out.z_top = 0;
    return out;
}

}  // namespace training
