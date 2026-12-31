#pragma once
// --- the loot mode's containers -------------------------------------------
// Ztalkah's ground loot: containers scattered over the map when the
// world opens, drawn by the clients that claimed the mode's extension.
// The server owns where they stand (and, in later milestones, what
// they hold); the whole standing set is sent at once, and again every
// five seconds, so a client that finishes loading mid-game gets it too.
//
// The kinds come from stalkah.toml, one [container.*] section each:
// the model the clients draw, the name the interface shows, the
// grounds the kind stands on (outside under open sky, inside under a
// cover with four blocks of air beneath it, or both), the share of
// the count the kind fills and the scale the clients draw it at.
// With no file at all, the two placeholders stand on their own
// defaults, and the world plays the same game.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "Feature.h"
#include "Server.h"
#include "Tuning.h"
#include "ServerWorld.h"

namespace host {
namespace feature {

// Where a kind stands: bits, so one kind may ask for both grounds
// at once - a crate takes the open sky and a covered floor both, a
// cabinet only the covered floor.
constexpr int kStandInside = 1;    // a cover with four blocks of air
constexpr int kStandOutside = 2;  // the open sky

// The kind's neighbour rules: furniture places its back against a
// wall, a crate keeps every wall at least two blocks away, and
// kinds that set neither stand wherever the grounds alone allow.
constexpr int kPlaceAny = 0;
constexpr int kPlaceFurniture = 1;
constexpr int kPlaceCrate = 2;

// One kind of container, as the [container.*] sections name them.
struct ContainerKind {
    std::string name;     // the name the interface shows
    std::string model;    // the kv6 the clients draw
    int stand = kStandOutside;  // the ground(s) the kind asks of the map
    int weight = 1;       // the share of the count this kind fills
    // The kind's own count, when the file names one: the exact
    // number of its boxes the mode stands, its weight no
    // longer drawn. -1 keeps the weight draw. Only a seen-only
    // kind counts - the looting kinds draw by weight alone.
    int count = -1;
    // The plane the kind's floor stands above, in the engine's
    // own z - the sky is 0 and the rock 63, so a floor above
    // 40 sits at a z under 40. Zero: no plane asked.
    int above = 0;
    // The plane the kind's floor stands under, the same z:
    // a floor below 40 sits at a z over 40. Zero: none.
    int below = 0;
    float scale = 0.25F;  // the draw scale, blocks per model voxel
    int vox_x = 0, vox_y = 0, vox_z = 0;  // the model's own voxels
    // The kind's shelf counts: how many weapon and equipment slots
    // a box of this kind fills when the world opens.
    int weapon_slots = 1;
    int equipment_slots = 2;
    // Random scraps left in each box of this kind when the world opens.
    // Zero/zero, the default, leaves no scraps. Scrap stacks use a 32-bit
    // wire count, capped here to one million; other item stacks are unchanged.
    int scrap_min = 0;
    int scrap_max = 0;
    // The highest loot tier this kind can draw, 1..5: guns,
    // backpacks and armor included. An armory weapon with no
    // tier at or below the cap stays out of this kind's shelves.
    int max_tier = 5;
    // The neighbour rule the kind asks for: a wall at its back
    // (furniture) or no wall within two blocks (crate).
    int place = kPlaceAny;
    // A breakable prop's own numbers: `hitbox` caps the cells
    // its box lends the map, in blocks (0: the model's own
    // height), and `hits` marks the box breakable - the first
    // of its blocks the map gives up fells it, and the count
    // buys that block its health. Zero hits: a box no shot or
    // blast ever fells.
    float hitbox = 0.0F;
    int hits = 0;
    // A decoration stands only to be seen: it lends the map no
    // cells and holds no shelves, no shot or blast ever fells
    // it, no aim ever finds it, and it leaves with the block it
    // stands on - the tufts the green blocks wear.
    bool decoration = false;

    // A kind that lends the map no cell of its own (collision =
    // false): no step stands on it and no shot stops at it, but
    // the aim still finds it and the shelves stay - the fallen
    // bodies the mode lays on its floors.
    bool collide = true;

    // The sink: how deep the kind sits in its own anchor,
    // in model voxels - the drawn grid's feet are not
    // always the mesh's own, the fallen lie a few voxels
    // above their grid's - and the draw drops the body
    // the share this names. Zero keeps the anchor's edge.
    float sink = 0.0F;

    // The shot box: the depth of the box a shot is tested
    // against, kept down from the mesh's own top, in model
    // voxels - the air under a table's plate is not the
    // table, and a bullet through it flies on to whatever
    // stands behind. Zero keeps the drawn box whole.
    float shot = 0.0F;
};

// One container standing in the world.
struct StandingContainer {
    uint8_t kind = 0;      // an index into the kinds
    uint16_t x = 0, y = 0;
    uint8_t z = 0;        // the ground plane it rests on
    // The quarter turn the box stands at: how many quarter turns
    // its model is rotated by - a furniture's back is its +y side,
    // and the turn places that back against the wall the server
    // found. Kinds that mind no wall keep 0, the pose the model
    // was drawn in - a decoration's own turn is drawn by lot.
    uint8_t face = 0;
};

class Containers : public Feature {
public:
    explicit Containers(World& w) : w(w) {}

    const char* name() const override { return "containers"; }
    // The [containers], [container.*] and [loot_weights] sections of
    // stalkah.toml.
    void load_tuning(const Toml& toml);
    // The models' voxel sizes, as the game read them from the kv6
    // headers (the paks; the server reads no files itself), taken
    // when the world opens - after the defaults are in place, so
    // they cover them too.
    void load_sizes(std::vector<host::ModelSize> sizes) {
        model_sizes = std::move(sizes);
    }
    // A world opens: the containers take their places on the map
    // and lend it the cells their boxes occupy.
    void on_start(Host& h) override;
    // The whole standing set again every five seconds, so a client
    // that finishes loading mid-game, or joined late, gets its
    // containers too.
    void on_tick(Host& h) override;
    // A player slot gets a new occupant: the pockets restart empty,
    // and the packet says so.
    void on_join(Host& h, int player) override;
    // A chat line; /loot <box> <item> is this feature's command, sent
    // by both the pie menu tile and the loot window.
    bool on_chat(Host& h, int player, const std::string& text) override;
    // A timed action owns the player's inputs until the server finishes or
    // cancels it. The server still applies gravity, but no walk, jump, shot,
    // tool, block or grenade input gets through.
    void on_steer(Host& h, Player& p) override;

    // Whether this player is in a server-owned timed action.
    bool action_active(int player) const;
    // Position packets are refused throughout the action and afterwards until
    // the client is back near the server's own body. A modified client thus
    // cannot move while busy and teleport to that false position on completion.
    bool accept_position(int player, const Vec3& v);

    // The ground a box rests on can be dug from under it: the box
    // falls a block at a time until the map takes it again - the
    // bottom of a shaft, another box's roof - and the standing set
    // is sent anew. The server marks this after every map edit;
    // on_tick runs the pass once a tick at most, so a fast dig does
    // not re-walk the whole standing set per edited block.
    void settle();
    // Marks the settle pass for the next on_tick. Map edits arrive
    // per block - a minigun chews one a tick - and each of those
    // used to run the whole pass (and send the whole set) alone.
    void mark_settle();

    // A blast reaches the boxes' cells: every breakable box
    // the circle touches takes a hit, the fallen ones freed
    // on the spot.
    void break_in_blast(float x, float y, float z, float reach);

    // The kinds the file named (or the defaults), the containers
    // standing on the map, and how many the mode scatters.
    std::vector<ContainerKind> kinds;
    std::vector<StandingContainer> standing;
    int count = 400;
    // The grounds' own counts: how many loot boxes stand
    // outside under the open sky, and under the ground
    // plane the metro keeps. -1 keeps a fifth of `count`
    // outside; the underground keeps fifty when unnamed.
    int outside = -1;
    int underground = 50;

    // What each box holds, in the order it was put in, aligned with
    // `standing` by index. Shelves fill from the loot pools when
    // the world opens; stackable goods lie as one stack of their
    // own count.
    std::vector<std::vector<proto::LootItem>> holds;
    // Each standing box's remaining hits, aligned with
    // `standing` by index: a box whose kind never set a count
    // stands at 0, and the count names the boxes a bullet or
    // a blast can fell.
    std::vector<uint8_t> hits_left;
    // The cells the server's own nobody built for each box,
    // aligned with `standing` by index: the real, invisible
    // blocks a box stands its hitbox on - the word the sentry
    // pillars speak. A box that lends the map no cell keeps an
    // empty list.
    std::vector<std::vector<Cell>> box_cells;
    // Dynamic player bodies, aligned with `standing`. Zero means an ordinary
    // container; corpse_players selects the dead player's appearance.
    std::vector<uint32_t> corpse_ids;
    std::vector<uint8_t> corpse_players;
    // Each player's pockets, by slot (kSlots of them): what they
    // looted and have not spent. A slot's new occupant starts
    // empty, like the Shop account, and so does a risen body. Death moves
    // the pockets into a body container before the reset; a stack takes one slot,
    // however high it is.
    std::vector<std::vector<proto::LootItem>> pockets;
    // Each player's backpack tier, 1 by default: it sets the weapon
    // slots and cases the pockets carry - (tier + 1) / 2 guns and
    // twice the tier in cases.
    std::vector<uint8_t> tiers;
    // Each player's worn gun: the first gun their pockets keep,
    // whatever the cases carry. Zero means no gun worn.
    std::vector<uint8_t> worn_gun;
    // Each player's looted spade: the hands' own upgrade, worn the
    // moment it is looted. No pocket keeps one and no box takes one
    // back. Death moves it into the body container: a risen one stands bare,
    // until a box fills their hands again.
    std::vector<uint8_t> worn_spade;
    // Each player's worn armor, one helmet and one vest, each an id
    // and the durability the copy still stands, zero id meaning
    // none. Armor never touches the pockets: one copy is worn, no
    // copy is kept spare, and a copy taken from a box swaps with
    // the one worn, the old one landing on the box's shelves. A
    // risen body wears none: death moves the armor into the body container.
    std::vector<proto::LootItem> worn_helmet;
    std::vector<proto::LootItem> worn_vest;
    // Scrap purse: death moves it into the body container; reset clears it.
    std::vector<uint32_t> scraps;
    // Server-owned [scrap_items] table, indexed by item id. Each value is a
    // craft cost and a per-unit recycle value; guns and armor count as one.
    struct ScrapValue {
        uint32_t craft = 0;
        uint32_t recycle = 0;
    };
    std::vector<ScrapValue> scrap_values;
    // Whether this player wears a looted spade: the spade tool's
    // gate, asked by the server.
    bool holds_spade(int player) const;
    // Whether this player wears a looted gun: the weapon tool's gate.
    bool holds_gun(int player) const;
    // Whether the pockets keep a grenade of either kind, frag or
    // smoke tin: the grenade tool's gate, asked by the server.
    bool holds_bombs(int player) const;
    // A body rises with the bare respawn kit. on_death has already moved
    // the dead player's loot into a body container; this clears only the
    // living player's state. Called on every loot-mode respawn; a slot's
    // new occupant starts the same way.
    void reset_player(int player);
    // Captures everything the dead player carried into a dynamic body
    // container. Called after Kill Action and before the server gun reset.
    void on_death(int player, const Vec3& pos);
    // Absorbs one hit through the armor the player wears: the
    // vest covers the body's zones (melee swings included), the
    // helmet the head's. One copy of each is worn and none is kept
    // spare, so the worn copy is the one that stands in the body's
    // place. The tier sets the absorbed share and the count carries
    // the durability; a worn-out copy leaves the body bare and the
    // update is sent. Returns the damage that still reaches the body.
    int absorb(int player, int amount, int zone);
    // Charges a finished reload to the pockets: `rounds` leave
    // the ammo stacks of the worn gun's own kind, the first stack
    // to the last, the emptied ones gone for good, and the
    // inventory is sent. The reserve is the stacks, nothing else.
    void spend_ammo(int player, int rounds);
    // Re-reads the worn gun's reserve off the pockets' ammo stacks and
    // tells the owner when the count moved: the reload word calls this
    // before judging, so a stale count never refuses a shot.
    void resync_worn_reserve(int player) { sync_worn_reserve(player); }
    // Charges one thrown grenade to the pockets: the first stack
    // of its kind gives one up, and the inventory is sent. False
    // when no stack of the kind remains.
    bool spend_grenade(int player, uint8_t item);

private:
    // Finds one cell for one kind, on one of the grounds it asks
    // for. `deep` names the plane the floor must sit under, the
    // engine's own z - 0 asks none. False when the map gave no
    // cell this round.
    bool place_one(size_t kind_index, int ground,
                   StandingContainer& out, int deep = 0);
    // The kind's grounds, in random order when it asks for both;
    // false when none of them gave the kind a cell.
    bool place_kind(size_t kind_index, StandingContainer& out);
    // One kind at one named cell - a room's own floor cell -
    // the same word place_one gives a drawn cell: the
    // neighbour rules and the standing boxes' own space, the
    // plane the kind named. The loose pass waives the crate's
    // own shyness of walls, for the small rooms that wall
    // every cell in. A furniture kind names its own wall
    // with a direction of nought to three; any other
    // kind, or -1, draws the wall the way it always drew.
    // False when the cell answers none of the kind's
    // rules.
    bool place_at(size_t kind_index, int x, int y, int z,
                  bool loose, StandingContainer& out,
                  int wall_dir = -1);
    // The whole containers packet, to every player the mode can reach.
    void say();
    // The whole contents packet (sub 1), to every player the mode
    // can reach.
    void say_contents();
    // A burst of edits (a settle pass, a blast) batches its says:
    // while a batch is open, say() and say_contents() only note the
    // change, and the batch's end sends each at most once, throttled
    // so a long dig cannot flood the wire either.
    void begin_say_batch();
    void end_say_batch();
    // Fells one box for good: its cells return to the map, its
    // shelves go with it, and the standing set is sent.
    void break_box(int box);
    // Erases one standing entry and every aligned metadata vector together.
    void erase_container(int box);
    bool is_body(int box) const {
        return box >= 0 && box < static_cast<int>(corpse_ids.size()) &&
               corpse_ids[box] != 0;
    }
    // Player bodies leave only when their last item has been taken or scrapped.
    bool remove_empty_bodies();
    // The blocks a box lent the map follow it down: the cells
    // of its old stand go back, the ones its new stand takes
    // are built, and the wire says both.
    void move_cells(size_t box, int old_z);
    // One player's pockets alone (sub 2), sent to that player only.
    void say_inventory(int player);
    // The worn gun's magazine, written into the pocket that keeps
    // it: every inventory packet reports the rounds each gun
    // holds, and a swap or a put stores them first.
    void sync_worn_clip(int player);
    // The rounds the pockets hold of one ammo kind, the sum of
    // every stack of it, capped at 255: the worn gun's reserve.
    int stack_rounds(int player, uint8_t ammo) const;
    // The item id of the gun the body wears, worn_gun's own word first.
    uint8_t worn_gun_id(int player) const;
    // The worn gun's reserve, written onto the gun the hands
    // hold: the stacks of its own ammo kind summed, and the gun
    // state sent when they disagree. The reserve is the stacks,
    // so it never drifts from what the pockets say.
    void sync_worn_reserve(int player);
    // Moves one item out of a box into a player's pockets: worn at
    // once when it is a hand item (spade, gun), kept when it fills
    // a case, consumed when it is a bigger backpack. Armor is worn
    // the moment it is looted, swapping with the copy worn. Two copies of
    // a kind sit on two slots, each its own, so `index` is the
    // shelf slot. False when the box holds no such slot.
    bool take(int player, int box, int index);
    // Shared placement path for a real container (box >= 0) and the craft
    // output (box = -1, items supplied by craft). Keeping one path preserves
    // the existing gun, armor, backpack and stacking rules.
    bool take_from(std::vector<proto::LootItem>& items, int player, int box,
                   int index);
    // Scrap economy commands. Every value and capacity is checked again on
    // the server; the client only displays the last table it received.
    void add_scraps(int player, uint32_t amount);
    uint32_t scrap_stack_value(uint8_t item, uint32_t count) const;
    bool can_craft(int player, uint8_t item) const;
    bool recycle(int player, int index, uint8_t item, uint32_t count);
    bool recycle_impl(int player, int index, uint8_t item, uint32_t count,
                      bool validate_only);
    bool scrap_all(int player, int box);
    bool scrap_all_impl(int player, int box,
                        const std::vector<proto::LootItem>& expected,
                        uint32_t expected_gain, bool validate_only);
    bool craft(int player, uint8_t item);
    bool craft_impl(int player, uint8_t item, bool validate_only);
    // Negative slots name the carried backpack, worn vest and worn helmet.
    // Nonnegative slots name an exact pocket gun, as before.
    static constexpr int kUpgradeBackpack = -2;
    static constexpr int kUpgradeVest = -3;
    static constexpr int kUpgradeHelmet = -4;
    // Replaces one exact carried gun or equipment copy with its immediately
    // following tier. Guns keep their slot, flags and capped magazine; armor
    // keeps its remaining durability, capped to the new tier's maximum.
    bool upgrade(int player, int index, uint8_t item, uint32_t count,
                 bool silenced, uint8_t charm, uint8_t new_item);
    bool upgrade_impl(int player, int index, uint8_t item, uint32_t count,
                      bool silenced, uint8_t charm, uint8_t new_item,
                      bool validate_only);
    // Moves one item out of the pockets back onto a box's shelves:
    // shelves fill from the pools once at the opening, but a handed
    // back item always finds a place, however full they are. The
    // worn gun and spade come off the hands when they leave. Two
    // copies of a kind sit on two slots, so `index` is the pocket
    // slot. False when the pockets hold no such slot.
    bool put(int player, int box, int index);
    // Removes one item from the pockets for good: dropping onto the
    // ground is a later milestone, this only says the thing is no
    // longer anyone's. The pocket slot names the copy, two of a
    // kind apart. False when the pockets hold no such slot.
    bool drop(int player, int index);
    // Uses one equipment item from its case: the goods' effects
    // are a later milestone, this one empties the case. Armor is
    // worn, not used - its job is absorbing hits. False when the
    // named pocket slot holds no equipment.
    bool use(int player, int index);
    bool use_impl(int player, int index, bool validate_only);
    // Wears one gun kept in the pockets: broadcast to everyone, and
    // moved first among the pockets' guns. The pocket slot names
    // the copy - two of a kind are two guns, each with its own
    // magazine - so `index` is the pocket slot. False when the
    // named pocket slot holds no gun.
    // Fits one pocket silencer to the armory gun in the named pocket
    // slot. The flag stays on that instance; the silencer is consumed.
    bool mount(int player, int index);
    // Takes the silencer off the armory gun in the named pocket slot and
    // puts it back in a free case (or an existing stack with room). The
    // gun keeps its other instance flags, charms included. False when the
    // gun has no silencer or the backpack has no room for it.
    bool unmount(int player, int index);
    bool wear(int player, int index);

    // Takes the worn armor off and lands it on a box's shelves,
    // with the durability it still stands: the drag from an armor
    // slot to the box panel sends this. False when none is worn.
    bool unwear(int player, int box, bool helmet);

    // Cycles the pockets' guns: the next one after the worn one is
    // worn, wrapping from the last to the first. False when the
    // pockets keep fewer than two.
    bool swap(int player);
    // Takes one item out of the pockets and sets the hands on what
    // they still hold: a gun first, the spade when no gun is kept,
    // bare fists when neither is. The pocket slot names the copy;
    // the worn gun's magazine is stored into the copy that leaves.
    // False when the pockets hold no such slot.
    bool take_off(int player, int index);

    // Random shelf weights from [loot_weights]. Zero disables an entry.
    // The scalar defaults reproduce the old repeated pools: three spades,
    // five armory draws and two backpacks on weapon shelves, and one draw
    // each for the nine plain goods, helmet and vest on equipment shelves.
    // Standard class guns, rockets and silencers start at zero because the
    // old random pools never drew them. Armory weapon/tier couples default
    // to one apiece; their explicit keys are armory.<weapon>.t<tier>.
    struct LootWeights {
        int spade = 3;
        int rifle = 0;
        int smg = 0;
        int shotgun = 0;
        int armory = 5;
        int backpack = 2;
        int bandage = 1;
        int medkit = 1;
        int light_ammo = 1;
        int heavy_ammo = 1;
        int shotgun_ammo = 1;
        int grenade = 1;
        int smoke_grenade = 1;
        int mine = 1;
        int c4 = 1;
        int rocket_ammo = 0;
        int silencer = 0;
        int helmet = 1;
        int vest = 1;
        std::vector<std::pair<std::string, int>> armory_items;
    };
    LootWeights loot_weights;

    // One server-owned timed action per player slot. The snapshot is checked
    // again on completion, so a changed stack, purse or worn gun is never
    // consumed under an old confirmation.
    struct TimedAction {
        bool active = false;
        uint8_t kind = 0;  // 1 craft, 2 upgrade, 3 heal, 4 recycle, 5 scrap all
        uint8_t item = 0;
        int index = -1;
        int box = -1;
        uint32_t count = 0;
        std::vector<proto::LootItem> box_items;
        bool silenced = false;
        uint8_t charm = 0;
        uint8_t new_item = 0;
        double ends_at = 0.0;
        uint32_t serial = 0;
        // Remains set after the action until a truthful position packet
        // arrives near the server's body.
        bool await_position = false;
    };
    std::vector<TimedAction> actions;
    bool begin_action(int player, uint8_t kind, uint8_t item, double seconds);
    void cancel_action(int player, bool say = true);
    void finish_action(int player);
    void say_action(int player) const;
    bool action_slot(int player) const {
        return player >= 0 && player < static_cast<int>(actions.size());
    }

    World& w;
    int body_kind = -1;
    uint32_t next_corpse_id = 1;
    double resend_next = 0.0;  // when the standing set is sent again
    // settle() re-enters through touched() as it moves the
    // blocks: the pass already running owns the work.
    bool settling = false;
    bool settle_pending = false;  // a map edit asked for a settle
    int say_batch = 0;  // open say batches
    bool say_pending = false;  // the standing set changed, unsent
    bool contents_pending = false;  // the shelves changed, unsent
    double next_change_say = 0.0;  // throttle for batched change says
    std::vector<host::ModelSize> model_sizes;  // voxel sizes as read by the game
};

}  // namespace feature
}  // namespace host
