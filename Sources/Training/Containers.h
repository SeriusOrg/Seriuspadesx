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

// The kind's own word for its neighbours: a furniture stands its
// back on a wall, a crate stands clear of every wall around - two
// blocks at the least - and the kinds that say neither stand
// wherever the grounds alone allow.
constexpr int kPlaceAny = 0;
constexpr int kPlaceFurniture = 1;
constexpr int kPlaceCrate = 2;

// One kind of container, as the [container.*] sections name them.
struct ContainerKind {
    std::string name;     // the name the interface shows
    std::string model;    // the kv6 the clients draw
    int stand = kStandOutside;  // the ground(s) the kind asks of the map
    int weight = 1;       // the share of the count this kind fills
    float scale = 0.25F;  // the draw scale, blocks per model voxel
    int vox_x = 0, vox_y = 0, vox_z = 0;  // the model's own voxels
    // The tier's own shelves: how many weapon slots and equipment
    // slots a box of this kind fills when the world opens, and how
    // many the exchange may lend back.
    int weapon_slots = 1;
    int equipment_slots = 2;
    // The neighbours the kind asks of: a wall at its back (the
    // furniture) or no wall within two blocks (the crate).
    int place = kPlaceAny;
};

// One container standing in the world.
struct StandingContainer {
    uint8_t kind = 0;      // an index into the kinds
    uint16_t x = 0, y = 0;
    uint8_t z = 0;        // the ground plane it rests on
    // The quarter turn the box stands at: the cardinal its model's
    // own +x side faces - 0 the +x itself, 1 the +y, 2 the -x,
    // 3 the -y - so a wall-hugging box says which wall it hugs.
    // The kinds that mind no wall wear 0, the pose the model was
    // drawn in.
    uint8_t face = 0;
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
    // A player slot gets a new occupant: the pockets come back empty,
    // and the word says so.
    void on_join(Host& h, int player) override;
    // A chat line; /loot <box> <item> is this feature's own word, the
    // pie menu's tile and the loot window both send it.
    bool on_chat(Host& h, int player, const std::string& text) override;

    // The ground a box rests on can be dug from under it: the box falls
    // a block at a time until the map takes it again - the bottom of a
    // shaft, another box's roof - and the wire says the standing set
    // anew. The server calls it after every edit the map took.
    void settle();

    // The kinds the file named (or the defaults), the containers
    // standing on the map, and how many the mode scatters.
    std::vector<ContainerKind> kinds;
    std::vector<StandingContainer> standing;
    int count = 400;

    // What each box holds, in the order it was put in, aligned with
    // `standing` by index. The shelves fill by the kind's own tier
    // when the world opens, the pools' own draw; the goods that pile
    // lie as one stack of their own count.
    std::vector<std::vector<proto::LootItem>> holds;
    // Each player's pockets, by slot (kSlots of them): what they looted
    // and have not spent. A slot's new occupant starts empty, the Shop's
    // account's way; a pile takes one pocket, however high it stands.
    std::vector<std::vector<proto::LootItem>> pockets;
    // Each player's backpack tier, 1 the rise's own: the weapon
    // slots and the cases the pockets carry, a looted backpack's
    // own word - (tier + 1) / 2 guns and twice the tier in cases.
    std::vector<uint8_t> tiers;
    // Each player's worn gun, the weapon slot's own rider: the
    // first gun their pockets keep, whatever the cases carry.
    // Zero is no gun worn.
    std::vector<uint8_t> worn_gun;
    // Whether this player's pockets hold the item: the SetTool gate's
    // own question, asked of the feature by the server.
    bool holds_item(int player, uint8_t item) const;
    // Whether this player wears a looted gun: the weapon tool's own
    // gate, the spade's question asked of the guns.
    bool holds_gun(int player) const;

private:
    // One cell found for one kind, on one of the grounds it asks
    // of; false when the map gave none this round.
    bool place_one(size_t kind_index, int ground, StandingContainer& out);
    // The kind's own grounds, in a coin's order when it asks both;
    // false when none of them gave the kind a cell.
    bool place_kind(size_t kind_index, StandingContainer& out);
    // The wire's whole word, to every player the mode can reach.
    void say();
    // The boxes' whole word (sub 1), to every player the mode can
    // reach, the standing set's own pace.
    void say_contents();
    // One player's pockets alone (sub 2), for nobody else's are theirs
    // to read.
    void say_inventory(int player);
    // The worn copy's own magazine, written into the pocket that
    // keeps it: every word the pockets say stands the rounds each
    // gun holds, and a swap or a handing back stores them first.
    void sync_worn_clip(int player);
    // One hurt the armor stands for the body: the vest the body's
    // own zone (a swing's among them), the helmet the head's,
    // the first copy the pockets keep the one the body wears,
    // the guns' own way. The armor's tier says the share it
    // stands and the durability its count carries; a copy worn
    // out leaves the pockets and the word follows. Returns the
    // hurt that still reaches the body.
    int absorb(int player, int amount, int zone);
    // One item out of one box and into one player's pockets: worn at
    // once when it is a hand's own (the spade, a gun), kept when it
    // fills a pocket, consumed when it is a bigger backpack. The
    // shelf's own word names the copy - two of a kind stand on two
    // slots, each its own - so `index` is the shelf's own. False
    // when the box holds no such slot.
    bool take(int player, int box, int index);
    // One item out of the pockets and back on one box's shelves: the
    // tier fills them once, at the opening, and a hand's own handing
    // back always finds its place, however full they stand. The worn
    // gun and the worn spade come off the hands when they leave. The
    // pockets' own word names the copy - two of a kind stand on two
    // slots - so `index` is the pocket's own. False when the
    // pockets hold no such slot.
    bool put(int player, int box, int index);
    // One item out of the pockets and gone for good: the ground's own
    // drop is a later word, and this one only says the thing is no
    // longer anyone's. The pocket's own word names the copy, two of
    // a kind apart. False when the pockets hold no such slot.
    bool drop(int player, int index);
    // One equipment out of its case and used: the goods' own effects
    // are a later word, this one empties the case. The armor is
    // worn, not used - its own word is the hurt it stands. False
    // when the pocket the word names holds no equipment to use.
    bool use(int player, int index);
    // One gun the pockets keep, worn: the weapon's own word to
    // everyone, and the pockets stand it first among their guns.
    // The pocket's own word names the copy - two of a kind are two
    // guns, each its own magazine - so `index` is the pocket's
    // own. False when the pocket the word names holds no gun.
    bool wear(int player, int index);

    // The pockets' guns turn, one a word: the next after the worn
    // one wears, and the last wraps to the first. False when the
    // pockets keep fewer than two.
    bool swap(int player);
    // Takes one item out of the pockets and stands the hands on what
    // they still hold: a gun first, the spade when no gun is kept,
    // bare fists when neither is. The pocket's own word names the
    // copy; the worn gun's magazine rides the copy that leaves.
    // False when the pockets hold no such slot.
    bool take_off(int player, int index);

    World& w;
    double resend_next = 0.0;  // when the word is said again
    std::vector<host::ModelSize> model_sizes;  // the game's own reading
};

}  // namespace feature
}  // namespace host
