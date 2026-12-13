#pragma once
// --- the loot mode's containers -------------------------------------------
// Ztalkah's ground loot: containers scattered over the map when the
// world opens, drawn by the clients that claimed the mode's extension.
// The server owns where they stand (and, in later milestones, what they
// hold); the wire says the whole standing set at once, and again every
// five seconds, so a client that finishes loading mid-game hears it too.
//
// The kinds are stalkah.toml's words, one [container.*] section each:
// the model the clients draw, the name the interface will say, the
// grounds the kind stands on (outside under open sky, inside under a
// cover with four blocks of air beneath it, or both), the share of
// the count the kind fills and the scale the clients draw it at. No
// file at all: the two placeholders stand on their own defaults, and
// the world plays the same game.
#include <cstdint>
#include <string>
#include <vector>

#include "Feature.h"
#include "Server.h"
#include "Tuning.h"
#include "ServerWorld.h"

namespace host {
namespace feature {

// Where a kind stands: bits, so one kind may ask both grounds at
// once - a crate takes the open sky and a covered floor both, a
// cabinet only the covered floor.
constexpr int kStandInside = 1;    // a cover with four blocks of air
constexpr int kStandOutside = 2;  // the open sky

// One kind of container, as the [container.*] sections name them.
struct ContainerKind {
    std::string name;     // the name the interface shows
    std::string model;    // the kv6 the clients draw
    int stand = kStandOutside;  // the ground(s) the kind asks of the map
    int weight = 1;       // the share of the count this kind fills
    float scale = 0.25F;  // the draw scale, blocks per model voxel
    int vox_x = 0, vox_y = 0, vox_z = 0;  // the model's own voxels
};

// One container standing in the world.
struct StandingContainer {
    uint8_t kind = 0;      // an index into the kinds
    uint16_t x = 0, y = 0;
    uint8_t z = 0;        // the ground plane it rests on
};

class Containers : public Feature {
public:
    explicit Containers(World& w) : w(w) {}

    const char* name() const override { return "containers"; }
    // The [containers] and [container.*] sections of stalkah.toml.
    void load_tuning(const Toml& toml);
    // The models' own voxel sizes, as the game read them from the kv6
    // headers (the paks; the server reads no files), taken when the
    // world opens - after the defaults stand in, so they name them too.
    void load_sizes(std::vector<host::ModelSize> sizes) {
        model_sizes = std::move(sizes);
    }
    // A world opens: the containers take their places on the map,
    // and lend it the cells their boxes own.
    void on_start(Host& h) override;
    // The whole standing word again every five seconds, so a client
    // that finishes loading mid-game, or joined late, is paid its
    // containers too.
    void on_tick(Host& h) override;

    // The kinds the file named (or the defaults), the containers
    // standing on the map, and how many the mode scatters.
    std::vector<ContainerKind> kinds;
    std::vector<StandingContainer> standing;
    int count = 400;

private:
    // One cell found for one kind, on one of the grounds it asks
    // of; false when the map gave none this round.
    bool place_one(size_t kind_index, int ground, StandingContainer& out);
    // The kind's own grounds, in a coin's order when it asks both;
    // false when none of them gave the kind a cell.
    bool place_kind(size_t kind_index, StandingContainer& out);
    // The wire's whole word, to every player the mode can reach.
    void say();

    World& w;
    double resend_next = 0.0;  // when the word is said again
    std::vector<host::ModelSize> model_sizes;  // the game's own reading
};

}  // namespace feature
}  // namespace host
