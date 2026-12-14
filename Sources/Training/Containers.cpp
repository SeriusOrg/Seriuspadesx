#include "Containers.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "ContainerFootprint.h"
#include "WeaponTiers.h"

namespace host {
namespace feature {

namespace {

// The starting zone's wider keep: no container stands this close to the
// zone's centre, either side of it, so a rise never blocks the ground
// everyone rises from.
constexpr int kSpawnClear = 24;
// One kind asks the map this many cells before it gives the kind up.
constexpr int kPlaceAttempts = 600;
// The wire's whole word again every so often (seconds), the same pace
// the sentries' state keeps.
constexpr double kResend = 5.0;

// One gun's own magazine, full: the clip its kind and tier carry,
// the rounds a fresh copy from a shelf stands loaded with.
uint8_t gun_clip(uint8_t item) {
    const uint8_t kind = proto::loot_gun_kind(item);
    const uint8_t rung =
        training::tiers::loot_rung(proto::loot_tier(item));
    return static_cast<uint8_t>(
        training::tiers::kGuns[kind][rung].clip);
}

// One cell of a column, the map's own measure: bit z the ground
// plane, the bits below it the cells over it, and no bit below
// zero - the sky keeps none.
bool fills_cell(uint64_t col, int bit) {
    return bit >= 0 && bit <= 63 && ((col >> bit) & 1ull) != 0ull;
}

// The cells a standing box owns, its own turning said: a box that
// stands quarter-turned crosses its voxels, and the cells follow
// the crossing - the client draws the same crossing from the same
// word, and the two stay in step only by computing it alike
// (ContainerFootprint.h, the one arithmetic both sides share).
training::ContainerFootprint standing_footprint(const ContainerKind& k,
                                                int x, int y, int z,
                                                uint8_t face) {
    const bool turned = (face & 1) != 0;
    return training::container_footprint(
        turned ? k.vox_y : k.vox_x, turned ? k.vox_x : k.vox_y,
        k.vox_z, k.scale, x, y, z);
}

}  // namespace

void Containers::load_tuning(const Toml& toml) {
    if (const Toml::Value* v = toml.find("containers", "count"))
        if (v->number >= 1 && v->number <= 1000)
            count = static_cast<int>(v->number);
    kinds.clear();
    for (const auto& sec : toml.sections()) {
        if (sec.first.rfind("container.", 0) != 0) continue;
        ContainerKind k;
        for (const Toml::Entry& e : sec.second) {
            if (e.first == "name")
                k.name = e.second.text;
            else if (e.first == "model")
                k.model = e.second.text;
            else if (e.first == "category") {
                // outside (the file's own default), inside, or both:
                // the grounds this kind asks of the map
                if (e.second.text == "inside")
                    k.stand = kStandInside;
                else if (e.second.text == "both")
                    k.stand = kStandInside | kStandOutside;
                else
                    k.stand = kStandOutside;
            }
            else if (e.first == "scale" && e.second.number > 0)
                k.scale = e.second.number > 8
                              ? 8
                              : static_cast<float>(e.second.number);
            else if (e.first == "weight" && e.second.number >= 1)
                k.weight = e.second.number > 100
                               ? 100
                               : static_cast<int>(e.second.number);
            else if (e.first == "weapons" && e.second.number >= 0)
                k.weapon_slots = e.second.number > 10
                                     ? 10
                                     : static_cast<int>(e.second.number);
            else if (e.first == "equipment" && e.second.number >= 0)
                k.equipment_slots = e.second.number > 16
                                        ? 16
                                        : static_cast<int>(e.second.number);
            else if (e.first == "placement") {
                // The kind's own word for its neighbours: a
                // furniture stands its back on a wall, a crate
                // stands clear of every one around, and any other
                // word minds none.
                if (e.second.text == "furniture")
                    k.place = kPlaceFurniture;
                else if (e.second.text == "crate")
                    k.place = kPlaceCrate;
                else
                    k.place = kPlaceAny;
            }
        }
        // A kind with nothing to draw is no kind at all; the section's
        // own tail names the ones the file leaves unnamed.
        if (k.model.empty()) continue;
        if (k.name.empty()) k.name = sec.first.substr(10);
        if (k.weight < 1) k.weight = 1;
        // The tiers the interface knows by name, the words' own
        // defaults: a file that says no counts keeps the named box's
        // own shelves, whichever words its boxes came by.
        if (k.name == "Wooden crate") {
            k.weapon_slots = 1;
            k.equipment_slots = 2;
            k.place = kPlaceCrate;
        } else if (k.name == "Metal cabinet") {
            k.weapon_slots = 2;
            k.equipment_slots = 4;
            k.place = kPlaceFurniture;
        } else if (k.name == "Metal crate") {
            k.weapon_slots = 3;
            k.equipment_slots = 6;
            k.place = kPlaceCrate;
        }
        kinds.push_back(std::move(k));
    }
}

void Containers::on_start(Host& h) {
    if (kinds.empty()) {
        // No words, or none the file said: the two placeholders the
        // mode was built around stand anyway.
        ContainerKind crate;
        crate.name = "Wooden crate";
        crate.model = "Models/MapObjects/Containers/WoodenCrate.kv6";
        crate.stand = kStandInside | kStandOutside;
        crate.scale = 0.0714F;  // two blocks a side on Ghost Town
        crate.weight = 3;
        crate.place = kPlaceCrate;
        kinds.push_back(std::move(crate));
        ContainerKind cabinet;
        cabinet.name = "Metal cabinet";
        cabinet.model = "Models/MapObjects/Containers/MetalCabinet.kv6";
        cabinet.stand = kStandInside;
        cabinet.weight = 2;
        cabinet.place = kPlaceFurniture;
        kinds.push_back(std::move(cabinet));
    }
    // The game read each model's own header; a kind whose model the
    // files carried keeps the voxels it said. A kind whose model they
    // did not owns no cells below: the server gives no wall a client
    // will not draw.
    for (ContainerKind& k : kinds)
        for (const host::ModelSize& m : model_sizes)
            if (m.path == k.model) {
                k.vox_x = m.x;
                k.vox_y = m.y;
                k.vox_z = m.z;
                break;
            }
    standing.clear();
    int total = 0;
    for (const ContainerKind& k : kinds) total += k.weight;
    std::uniform_int_distribution<int> pick(0, total - 1);
    int rounds = count * 8;
    while (standing.size() < static_cast<size_t>(count) && rounds-- > 0) {
        // The kind the dice named; the map may still give it no ground,
        // and then any other kind's ground will do for this one.
        int roll = pick(w.rng);
        size_t chosen = kinds.size() - 1;
        for (size_t i = 0; i < kinds.size(); ++i) {
            roll -= kinds[i].weight;
            if (roll < 0) {
                chosen = i;
                break;
            }
        }
        StandingContainer s;
        if (place_kind(chosen, s)) {
            standing.push_back(s);
            continue;
        }
        // The map may give the kind no ground it asks of, and then
        // any other kind's own ground will do for this one - but
        // never a ground that kind itself never stands on: a cabinet
        // is never found under the open sky.
        for (size_t i = 0; i < kinds.size(); ++i) {
            if (i == chosen) continue;
            if (place_kind(i, s)) {
                standing.push_back(s);
                break;
            }
        }
    }
    // The boxes own their cells on the server's own map as well: the
    // server walks every player itself, and a box it does not know is
    // a box the player dies standing on - the fall the client never
    // showed, paid at the landing. The cells are the ones the client
    // walks its own copy of the player against (ContainerFootprint.h,
    // the one arithmetic both sides share).
    for (const StandingContainer& s : standing) {
        const ContainerKind& k = kinds[s.kind];
        if (k.vox_x < 1 || k.vox_y < 1 || k.vox_z < 1) continue;
        const training::ContainerFootprint f =
            standing_footprint(k, s.x, s.y, s.z, s.face);
        for (int cx = f.x0; cx <= f.x1; ++cx)
            for (int cy = f.y0; cy <= f.y1; ++cy)
                for (int cz = f.z_top; cz < static_cast<int>(s.z); ++cz)
                    w.phys_map.set_block(cx, cy, cz, true);
    }
    // The second milestone's loot table: every shelf the tier carries
    // fills when the world opens, the pools' own draw. A weapon shelf
    // draws from the hands' table - the spade, the three guns, the
    // bigger backpacks - and a case draws the pockets' own goods. A
    // world re-opened stands its boxes anew, and the pockets come
    // back empty with them, the rise's first backpack on every back.
    {
                // The pools, weights their own words: the spade outnumbers
        // the guns (a rise without one digs nothing), and the
        // backpacks ride the shelves least of all. A gun or a bag
        // the pool names wears its tier by a fair die - no rung
        // rarer than another, the bag's own first tier excepted,
        // for every rise already wears that one.
        enum ShelfKind {
            kShelfSpade, kShelfRifle, kShelfSMG, kShelfShotgun,
            kShelfBackpack
        };
        static constexpr uint8_t kWeaponPool[]{
            kShelfSpade, kShelfSpade, kShelfSpade,
            kShelfRifle, kShelfRifle,
            kShelfSMG, kShelfSMG,
            kShelfShotgun, kShelfShotgun,
            kShelfBackpack, kShelfBackpack};
        // The goods that pile lie as stacks of their own count: the
        // ammo in the numbers the shelves hand it over by (light
        // thirty-two, heavy fifteen, the shells nine), the bandages
        // one by one, each next one a fifth's own chance, four the
        // pile's own cap.
        static constexpr uint8_t kEquipmentPool[]{
            proto::kLootBandage, proto::kLootMedkit,
            proto::kLootLightAmmo, proto::kLootHeavyAmmo,
            proto::kLootShotgunAmmo};
        std::uniform_int_distribution<size_t> weapon_pick(
            0, sizeof kWeaponPool / sizeof kWeaponPool[0] - 1);
        std::uniform_int_distribution<int> gun_tier(
            1, proto::kLootTierMax);
        std::uniform_int_distribution<int> bag_tier(
            2, proto::kLootTierMax);
        // The armor stands among the goods' own draws: two draws
        // past the pool's own five, a vest then a helmet.
        std::uniform_int_distribution<size_t> equipment_pick(
            0, sizeof kEquipmentPool / sizeof kEquipmentPool[0] + 1);
        std::uniform_int_distribution<int> armor_tier(
            1, proto::kLootTierMax);
        holds.assign(standing.size(), {});
        for (size_t i = 0; i < standing.size(); ++i) {
            const ContainerKind& k = kinds[standing[i].kind];
            for (int s = 0; s < k.weapon_slots; ++s) {
                uint8_t id = proto::kLootSpade;
                switch (kWeaponPool[weapon_pick(w.rng)]) {
                case kShelfRifle:
                    id = proto::loot_gun_id(0, gun_tier(w.rng));
                    break;
                case kShelfSMG:
                    id = proto::loot_gun_id(1, gun_tier(w.rng));
                    break;
                case kShelfShotgun:
                    id = proto::loot_gun_id(2, gun_tier(w.rng));
                    break;
                case kShelfBackpack:
                    id = proto::loot_backpack_id(bag_tier(w.rng));
                    break;
                }
                // A gun the shelf draws stands loaded: the
                // magazine its kind and tier carry rides the
                // copy, the rounds the taking wears.
                holds[i].push_back({id, proto::loot_is_gun(id)
                                           ? gun_clip(id)
                                           : static_cast<uint8_t>(1)});
            }
            for (int s = 0; s < k.equipment_slots; ++s) {
                // The armor stands among the goods' own draws,
                // and its tier a fair die, the guns' and the bags'
                // own way. A fresh copy carries the durability
                // its tier stands, the hurts it will take in the
                // body's place.
                const size_t draw = equipment_pick(w.rng);
                uint8_t drawn;
                uint8_t count = 1;
                if (draw >= sizeof kEquipmentPool /
                                 sizeof kEquipmentPool[0]) {
                    const bool helmet = draw & 1;
                    const int tier = armor_tier(w.rng);
                    drawn = helmet
                                ? proto::loot_helmet_id(tier)
                                : proto::loot_vest_id(tier);
                    count = static_cast<uint8_t>(
                        proto::loot_armor_durability(tier));
                } else {
                    drawn = kEquipmentPool[draw];
                    if (drawn == proto::kLootLightAmmo)
                        count = 32;
                    else if (drawn == proto::kLootHeavyAmmo)
                        count = 15;
                    else if (drawn == proto::kLootShotgunAmmo)
                        count = 9;
                    else if (drawn == proto::kLootBandage) {
                        while (count < proto::loot_stack_max(drawn) &&
                               std::uniform_int_distribution<int>(1, 5)(
                                   w.rng) == 1)
                            ++count;
                    }
                }
                holds[i].push_back({drawn, count});
            }
        }
    }
    pockets.assign(kSlots, {});
    tiers.assign(kSlots, 1);
    worn_gun.assign(kSlots, 0);
    h.note("stalkah: " + std::to_string(standing.size()) + " of " +
           std::to_string(count) + " containers standing");
    resend_next = 0.0;
}

bool Containers::place_kind(size_t kind_index, StandingContainer& out) {
    // The grounds the kind asks of, in a coin's order when it asks
    // both: a crate takes the open sky and a covered floor with no
    // preference between them.
    int grounds[2];
    int n = 0;
    if (kinds[kind_index].stand & kStandInside)
        grounds[n++] = kStandInside;
    if (kinds[kind_index].stand & kStandOutside)
        grounds[n++] = kStandOutside;
    if (n == 2 && std::uniform_int_distribution<int>(0, 1)(w.rng) != 0) {
        const int t = grounds[0];
        grounds[0] = grounds[1];
        grounds[1] = t;
    }
    for (int g = 0; g < n; ++g)
        if (place_one(kind_index, grounds[g], out))
            return true;
    return false;
}

bool Containers::place_one(size_t kind_index, int ground,
                           StandingContainer& out) {
    const ContainerKind& kind = kinds[kind_index];
    std::uniform_int_distribution<int> anywhere(2, 509);
    for (int attempt = 0; attempt < kPlaceAttempts; ++attempt) {
        const int x = anywhere(w.rng);
        const int y = anywhere(w.rng);
        // the starting zone's own ground: no container stands in it
        if (std::abs(x - training::kZtalkahSpawnX) <= kSpawnClear &&
            std::abs(y - training::kZtalkahSpawnY) <= kSpawnClear)
            continue;
        // no two containers share a cell, or lean on one another's:
        // the wide kinds own cells a step off their own
        bool close = false;
        for (const StandingContainer& s : standing)
            if (std::abs(static_cast<int>(s.x) - x) <= 2 &&
                std::abs(static_cast<int>(s.y) - y) <= 2) {
                close = true;
                break;
            }
        if (close) continue;
        const uint64_t col = w.phys_map.column(x, y);
        if (!col) continue;
        // The map's own measure: z 0 the sky, 63 the bottom, a bit set
        // where the voxel is solid. Outside stands on the column's own
        // top; inside asks a cover with four blocks of air beneath it
        // and a floor under those - any such room the column carries,
        // taken by lot among them - and stands on the room's floor.
        int z = -1;
        if (ground == kStandInside) {
            // A floor with at least four blocks of air over it and a
            // cover somewhere above the air: the cabinet asks no
            // ceiling at any one height, only that the room have its
            // four and a roof. One column may carry a room a storey,
            // and the box takes its pick among them: every floor of
            // the building has a say, not the top one alone.
            int floors[64];
            int room_count = 0;
            for (int f = 6; f <= 61; ++f)
                if (((col >> f) & 1ull) != 0ull &&
                    ((col >> (f - 4)) & 0xFull) == 0ull &&
                    (col & ((1ull << (f - 5)) - 1ull)) != 0ull)
                    floors[room_count++] = f;
            if (room_count > 0)
                z = floors[std::uniform_int_distribution<int>(
                    0, room_count - 1)(w.rng)];
        } else {
            for (int b = 1; b <= 61; ++b)
                if ((col >> b) & 1ull) {
                    z = b;
                    break;
                }
        }
        if (z < 1) continue;
        // The kind's own word for its neighbours. The body's own
        // cells run from the ground plane's own (z - 1) down the
        // height the model stands - the same arithmetic the
        // footprint made, and a kind with no model keeps the two
        // cells it always asked - and a wall around is a column
        // that fills them: a furniture asks one at its back,
        // solid the body's own height, and a crate asks none
        // within two blocks of it.
        const training::ContainerFootprint body =
            standing_footprint(kind, x, y, z, 0);
        const int body_top = kind.vox_z >= 1 && kind.scale > 0.0F
                                ? std::min(body.z_top, z - 2)
                                : z - 2;
        uint8_t face = 0;
        if (kind.place == kPlaceFurniture) {
            static constexpr int kDX[4] = {1, 0, -1, 0};
            static constexpr int kDY[4] = {0, 1, 0, -1};
            int walls[4];
            int wall_count = 0;
            for (int d = 0; d < 4; ++d) {
                const uint64_t side =
                    w.phys_map.column(x + kDX[d], y + kDY[d]);
                bool solid = true;
                for (int b = z - 1; b >= body_top; --b)
                    if (!fills_cell(side, b)) {
                        solid = false;
                        break;
                    }
                if (solid) walls[wall_count++] = d;
            }
            if (wall_count == 0) continue;
            // The model's back is its +y side - the MetalCabinet's
            // own: its door looks down the model's -y - so the
            // quarter turn that seats the back on the wall d is
            // three counts behind it: +y comes to face d.
            face = static_cast<uint8_t>(
                (walls[std::uniform_int_distribution<int>(
                     0, wall_count - 1)(w.rng)] +
                 3) %
                4);
        } else if (kind.place == kPlaceCrate) {
            bool walled = false;
            for (int dx = -2; dx <= 2 && !walled; ++dx)
                for (int dy = -2; dy <= 2 && !walled; ++dy) {
                    if (dx == 0 && dy == 0) continue;
                    const uint64_t side =
                        w.phys_map.column(x + dx, y + dy);
                    for (int b = z - 1; b >= body_top; --b)
                        if (fills_cell(side, b)) {
                            walled = true;
                            break;
                        }
                }
            if (walled) continue;
        }
        out.kind = static_cast<uint8_t>(kind_index);
        out.x = static_cast<uint16_t>(x);
        out.y = static_cast<uint16_t>(y);
        out.z = static_cast<uint8_t>(z);
        out.face = face;
        return true;
    }
    return false;
}

void Containers::say() {
    if (kinds.empty()) return;
    proto::ContainerState word;
    for (const ContainerKind& k : kinds)
        word.models.push_back({k.name, k.model, k.scale});
    for (const StandingContainer& s : standing)
        word.standing.push_back({s.kind, s.x, s.y, s.z, s.face});
    ByteWriter bw;
    proto::write_containers(bw, word);
    for (auto& o : w.players)
        if (o && o->peer && !o->loading && o->playing()) w.send(*o, bw);
}

void Containers::say_contents() {
    proto::ContentsState word;
    for (size_t i = 0; i < holds.size() && i < standing.size(); ++i)
        if (!holds[i].empty())
            word.held.push_back({static_cast<uint16_t>(i), holds[i]});
    ByteWriter bw;
    proto::write_contents(bw, word);
    for (auto& o : w.players)
        if (o && o->peer && !o->loading && o->playing()) w.send(*o, bw);
}

void Containers::say_inventory(int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size())) return;
    auto& p = w.players[player];
    if (!p || !p->peer || p->loading || !p->playing()) return;
    // The worn copy's magazine rides the word: the pockets say
    // the rounds each gun keeps.
    sync_worn_clip(player);
    proto::InventoryState word;
    word.tier = tiers[player];
    word.items = pockets[player];
    ByteWriter bw;
    proto::write_inventory(bw, word);
    w.send(*p, bw);
}

void Containers::sync_worn_clip(int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return;
    if (!w.players[player]) return;
    Player& p = *w.players[player];
    // The first gun the pockets keep is the one the body wears; the
    // rounds its hands hold - a trigger still held counted - ride
    // its own copy, whatever the cases carry.
    for (proto::LootItem& held : pockets[player])
        if (proto::loot_is_gun(held.id)) {
            const int clip = p.gun.get_ammo(w.world_time);
            held.count = static_cast<uint8_t>(
                std::max(0, std::min(255, clip)));
            break;
        }
}

int Containers::absorb(int player, int amount, int zone) {
    if (amount <= 0) return amount;
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return amount;
    if (!w.players[player]) return amount;
    // The armor's own word: a vest stands the body's own hurts, a
    // swing's among them, and a helmet the head's. The first copy
    // the pockets keep is the one the body wears, the guns' own
    // way; what the copy's durability cannot stand reaches the
    // body, and a copy worn out leaves the pockets.
    const bool want_vest = zone == kTorso || zone == kMelee;
    const bool want_helmet = zone == kHead;
    if (!want_vest && !want_helmet) return amount;
    auto& pk = pockets[player];
    for (size_t k = 0; k < pk.size(); ++k) {
        const uint8_t id = pk[k].id;
        if (want_vest ? !proto::loot_is_vest(id)
                      : !proto::loot_is_helmet(id))
            continue;
        const uint8_t tier = proto::loot_tier(id);
        // The share the tier stands, the hurt's own nearest
        // tenth: half the first, nine tenths the fifth.
        const int share =
            (amount * (4 + static_cast<int>(tier)) + 5) / 10;
        const int stood = std::min<int>(share, pk[k].count);
        if (stood <= 0) continue;
        pk[k].count = static_cast<uint8_t>(pk[k].count - stood);
        if (pk[k].count == 0)
            pk.erase(pk.begin() + k);
        say_inventory(player);
        return amount - stood;
    }
    return amount;
}

bool Containers::holds_gun(int player) const {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    for (const proto::LootItem& held : pockets[player])
        if (proto::loot_is_gun(held.id)) return true;
    return false;
}

bool Containers::holds_item(int player, uint8_t item) const {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    for (const proto::LootItem& held : pockets[player])
        if (held.id == item) return true;
    return false;
}

bool Containers::on_chat(Host&, int player, const std::string& text) {
    // /loot <box> <item>: the pie menu's tile and the loot window both
    // send it, and a hand that types it works the same. The window's
    // own buttons add their words on top: " put" hands a thing to a
    // box, " drop" says a thing is gone for good, " use" empties a
    // pocket's own case. Anything else is not this feature's word.
    if (text.rfind("/loot", 0) != 0) return false;
    const char* args = text.c_str() + 5;
    char* end = nullptr;
    // The pocket and the shelf words name the slot a copy stands in -
    // two of a kind are two copies, each its own - so the numbers the
    // words carry are slots, not ids.
    if (std::strncmp(args, " put ", 5) == 0) {
        const long box = std::strtol(args + 5, &end, 10);
        const long slot = std::strtol(end, nullptr, 10);
        if (box >= 0 && box < static_cast<long>(standing.size()) &&
            slot >= 0 && slot < 256)
            put(player, static_cast<int>(box),
                static_cast<int>(slot));
        return true;
    }
    if (std::strncmp(args, " drop ", 6) == 0) {
        const long slot = std::strtol(args + 6, nullptr, 10);
        if (slot >= 0 && slot < 256)
            drop(player, static_cast<int>(slot));
        return true;
    }
    if (std::strncmp(args, " use ", 5) == 0) {
        const long slot = std::strtol(args + 5, nullptr, 10);
        if (slot >= 0 && slot < 256)
            use(player, static_cast<int>(slot));
        return true;
    }

    if (std::strncmp(args, " swap", 5) == 0) {
        swap(player);
        return true;
    }
    if (std::strncmp(args, " wear ", 6) == 0) {
        const long slot = std::strtol(args + 6, nullptr, 10);
        if (slot >= 0 && slot < 256)
            wear(player, static_cast<int>(slot));
        return true;
    }
    const long box = std::strtol(args, &end, 10);
    const long slot = std::strtol(end, nullptr, 10);
    // A word gone wrong is consumed all the same: it never runs down the
    // chat as a shout, and the take simply finds nothing to take.
    if (box >= 0 && box < static_cast<long>(standing.size()) && slot >= 0 &&
        slot < 256)
        take(player, static_cast<int>(box), static_cast<int>(slot));
    return true;
}

void Containers::on_join(Host&, int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size())) return;
    // The slot's new occupant starts empty, the rise's own first
    // backpack on their back; the word says so when it can reach them,
    // and the five-seconds word would besides.
    pockets[player].clear();
    tiers[player] = 1;
    worn_gun[player] = 0;
    say_inventory(player);
}

bool Containers::take(int player, int box, int index) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    if (box < 0 || box >= static_cast<int>(holds.size())) return false;
    auto& box_items = holds[box];
    if (index < 0 || index >= static_cast<int>(box_items.size()))
        return false;
    // The shelf's own word names the copy: two of a kind stand
    // on two slots, each its own.
    auto it = box_items.begin() + index;
    const uint8_t item = it->id;
    if (item == 0) return false;
    // The item's own category says what the taking does: a spade is
    // worn, a gun is worn and the worn one goes back, a backpack is
    // consumed as the tier it carries, a case fills a pocket.
    if (item == proto::kLootSpade) {
        // A pair of hands wears one spade: a box's spare lends nothing
        // to a hand that already holds one, and the word says so
        // rather than letting one hand hoard spades.
        for (const proto::LootItem& held : pockets[player])
            if (held.id == proto::kLootSpade) {
                w.system_chat("The hands already hold a spade.",
                              p.id);
                return false;
            }
        box_items.erase(it);
        pockets[player].push_back({item, 1});
        // A looted spade is worn at once, the server's own word to
        // everyone: the hands were bare until the box gave them this,
        // and the client draws what the server carries.
        if (p.tool != kToolSpade) {
            if (p.tool == kToolWeapon) p.gun.set_shoot(false, w.world_time);
            p.tool = kToolSpade;
            ByteWriter tool;
            tool.write_u8(static_cast<uint8_t>(proto::PacketId::SetTool));
            tool.write_u8(static_cast<uint8_t>(p.id));
            tool.write_u8(static_cast<uint8_t>(kToolSpade));
            w.broadcast(tool, true);
        }
    } else if (proto::loot_is_gun(item)) {
        // A body wears one gun and the backpack's own tier says
        // how many it carries, the worn one counted; the
        // cases are their own count, and a spare gun rides none.
        uint8_t worn = 0;
        for (const proto::LootItem& held : pockets[player])
            if (proto::loot_is_gun(held.id)) {
                worn = held.id;
                break;
            }
        if (worn != 0) {
            int guns = 0;
            for (const proto::LootItem& held : pockets[player])
                if (proto::loot_is_gun(held.id))
                    ++guns;
            if (guns >= static_cast<int>(
                proto::loot_weapon_slots(tiers[player]))) {
            w.system_chat("The hands carry all the guns they can.",
                          p.id);
            return false;
            }
            // The gun leaves the shelf before the pockets keep
            // it: a push may move the shelf's own memory, and an
            // iterator the box no longer keeps is no place to
            // erase from.
            // The magazine the shelf stood the copy loaded with
            // rides it into the pockets: a spare keeps its own.
            const proto::LootItem entry = *it;
            box_items.erase(it);
            pockets[player].push_back(entry);
            // The word says the spare found room, for the
            // shelves alone may leave the reading unsure.
            w.system_chat("The backpack carries the spare gun.",
                          p.id);
            say_contents();
            say_inventory(player);
            return true;
        }
        const proto::LootItem entry = *it;
        box_items.erase(it);
        pockets[player].push_back(entry);
        worn_gun[player] = item;
        // The body wears the gun it looted, and the gun it fires is
        // the one the box gave: the weapon's own word to everyone.
        const int type =
            static_cast<int>(proto::loot_gun_kind(item));
        w.set_weapon(p, type);
        // The loot's own rung: five above the store's, the tier the
        // shelf drew for the gun. A fresh wear fills the reserve the
        // rung says; the magazine is the copy's own, the rounds the
        // shelf stood it loaded with.
        p.gun.tier = training::tiers::loot_rung(proto::loot_tier(item));
        p.gun.reset();
        p.gun.ammo =
            std::min<int>(std::max(0, static_cast<int>(entry.count)),
                     p.gun.spec().clip);
        {
            ByteWriter change;
            change.write_u8(
                static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
            change.write_u8(static_cast<uint8_t>(p.id));
            change.write_u8(static_cast<uint8_t>(type));
            w.broadcast(change, true);
        }
        w.send_gun_state(p);
        if (p.tool != kToolWeapon) {
            p.tool = kToolWeapon;
            ByteWriter tool;
            tool.write_u8(static_cast<uint8_t>(proto::PacketId::SetTool));
            tool.write_u8(static_cast<uint8_t>(p.id));
            tool.write_u8(static_cast<uint8_t>(kToolWeapon));
            w.broadcast(tool, true);
        }
    } else if (proto::loot_is_backpack(item)) {
        // A backpack is worn the moment it is looted, and the item is
        // the tier it carries: the pockets widen, and nothing lies
        // in a slot. A smaller bag than the one worn lends nothing.
        const uint8_t item_tier = proto::loot_tier(item);
        if (tiers[player] >= item_tier) {
            w.system_chat("The backpack worn already carries as much.",
                          p.id);
            return false;
        }
        tiers[player] = item_tier;
        box_items.erase(it);
    } else if (proto::loot_is_equipment(item)) {
        // The goods that pile lie in stacks a kind, as many as
        // the pockets keep: the pile pours into every stack of
        // its kind, each the room it has, and a fresh stack
        // stands in a free case for what is left. A thing that
        // piles not (the medkit, a case its whole own) takes a
        // case each, the pockets the backpack has say how many
        // cases fit.
        const uint8_t cap = proto::loot_stack_max(item);
        int cases = 0;
        for (const proto::LootItem& held : pockets[player])
            if (proto::loot_is_equipment(held.id)) ++cases;
        if (cap > 1) {
            for (proto::LootItem& held : pockets[player]) {
                if (held.id != item)
                    continue;
                const int move =
                    std::min<int>(it->count, cap - held.count);
                if (move > 0) {
                    held.count += move;
                    it->count -= move;
                }
                if (it->count == 0)
                    break;
            }
            if (it->count == 0) {
                box_items.erase(it);
            } else if (cases <
                       static_cast<int>(
                           proto::loot_item_slots(tiers[player]))) {
                // A free case takes a fresh stack, its own pile,
                // capped at what a stack carries; the rest stays
                // on the shelf for a later taking.
                const int move = std::min<int>(it->count, cap);
                pockets[player].push_back(
                    proto::LootItem{item, static_cast<uint8_t>(move)});
                it->count -= move;
                if (it->count == 0)
                    box_items.erase(it);
            } else {
                w.system_chat("The backpack is full.", p.id);
                return false;
            }
        } else {
            if (cases >= static_cast<int>(
                proto::loot_item_slots(tiers[player]))) {
                w.system_chat("The backpack is full.", p.id);
                return false;
            }
            pockets[player].push_back(*it);
            box_items.erase(it);
        }
    } else {
        // An id the table does not name is no item to take.
        return false;
    }
    say_contents();
    say_inventory(player);
    return true;
}

bool Containers::take_off(int player, int index) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    auto& pk = pockets[player];
    if (index < 0 || index >= static_cast<int>(pk.size()))
        return false;
    const uint8_t item = pk[index].id;
    // A gun the pockets keep leaves either the weapon's own
    // slot - when it is the one the body wears, the first gun
    // the pockets stand - or the case that carried it, and
    // only the first changes the hands. The magazine the hands
    // kept rides the copy that leaves: each gun its own.
    int worn_at = -1;
    for (size_t k = 0; k < pk.size(); ++k)
        if (proto::loot_is_gun(pk[k].id)) {
            worn_at = static_cast<int>(k);
            break;
        }
    const bool worn_leaves =
      proto::loot_is_gun(item) && worn_at == index;
    if (worn_leaves) {
        pk[index].count = static_cast<uint8_t>(std::max(
            0, std::min(255, p.gun.get_ammo(w.world_time))));
        worn_gun[player] = 0;
    }
    pk.erase(pk.begin() + index);
    // The hands hold what the pockets keep: a gun first, the spade
    // when no gun is kept, bare fists when neither is. The next gun
    // the pockets keep wears at once when the worn one leaves,
    // whatever tool the hands hold, for the body wears the first
    // gun the pockets stand: its own magazine with it - the rounds
    // its copy kept, the clip's own capacity the ceiling - and the
    // pouch the body carried, for the pouch rides the body, not
    // the gun.
    uint8_t has_spade = 0, next_gun = 0;
    int next_clip = 0;
    for (const proto::LootItem& held : pk) {
        if (held.id == proto::kLootSpade) has_spade = 1;
        if (proto::loot_is_gun(held.id) && next_gun == 0) {
            next_gun = held.id;
            next_clip = held.count;
        }
    }
    if (worn_leaves && next_gun != 0) {
        worn_gun[player] = next_gun;
        const int type =
            static_cast<int>(proto::loot_gun_kind(next_gun));
        const int reserve = std::max(0, p.gun.stock);
        w.set_weapon(p, type);
        p.gun.tier =
            training::tiers::loot_rung(proto::loot_tier(next_gun));
        p.gun.ammo = std::min<int>(std::max(0, next_clip),
                                   p.gun.spec().clip);
        p.gun.stock = std::min(reserve, 255);
        ByteWriter change;
        change.write_u8(
            static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
        change.write_u8(static_cast<uint8_t>(p.id));
        change.write_u8(static_cast<uint8_t>(type));
        w.broadcast(change, true);
        w.send_gun_state(p);
    }
    const bool was_the_tool =
      (item == proto::kLootSpade && p.tool == kToolSpade) ||
      (worn_leaves && p.tool == kToolWeapon);
    if (was_the_tool) {
        const int tool =
          next_gun ? kToolWeapon : (has_spade ? kToolSpade : kToolFists);
        if (p.tool == kToolWeapon) p.gun.set_shoot(false, w.world_time);
        p.tool = tool;
        ByteWriter word;
        word.write_u8(static_cast<uint8_t>(PacketId::SetTool));
        word.write_u8(static_cast<uint8_t>(p.id));
        word.write_u8(static_cast<uint8_t>(tool));
        w.broadcast(word, true);
    }
    return true;
}

bool Containers::wear(int player, int index) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    auto& pk = pockets[player];
    if (index < 0 || index >= static_cast<int>(pk.size()))
        return false;
    const uint8_t item = pk[index].id;
    if (!proto::loot_is_gun(item)) return false;
    // The magazine the hands kept rides the copy that stands down,
    // so a swap stores its own rounds and takes the next pair's.
    sync_worn_clip(player);
    // The gun stands first among the pockets' guns - the window's
    // own weapon slot reads the first one - wherever the pockets
    // kept it, and the body wears it: the weapon's own word to
    // everyone, the exchange's own way. The pocket's own word
    // names the copy: two of a kind are two guns, each its own.
    const proto::LootItem gun = pk[index];
    pk.erase(pk.begin() + index);
    size_t at = pk.size();
    for (size_t k = 0; k < pk.size(); ++k)
        if (proto::loot_is_gun(pk[k].id)) {
            at = k;
            break;
        }
    pk.insert(pk.begin() + at, gun);
    worn_gun[player] = item;
    const int type = static_cast<int>(proto::loot_gun_kind(item));
    // The pouch rides the body, not the gun: the reserve the hands
    // carried is the one the new pair keeps.
    const int reserve = std::max(0, p.gun.stock);
    w.set_weapon(p, type);
    // The worn copy's own loot rung, the tier its shelf drew for
    // it, and its own magazine: the rounds its pocket kept, the
    // clip's own capacity the ceiling.
    p.gun.tier = training::tiers::loot_rung(proto::loot_tier(item));
    p.gun.ammo =
        std::min<int>(std::max(0, static_cast<int>(gun.count)),
                 p.gun.spec().clip);
    p.gun.stock = std::min(reserve, 255);
    {
        ByteWriter change;
        change.write_u8(
            static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
        change.write_u8(static_cast<uint8_t>(p.id));
        change.write_u8(static_cast<uint8_t>(type));
        w.broadcast(change, true);
    }
    w.send_gun_state(p);
    if (p.tool != kToolWeapon) {
        p.tool = kToolWeapon;
        ByteWriter tool;
        tool.write_u8(static_cast<uint8_t>(proto::PacketId::SetTool));
        tool.write_u8(static_cast<uint8_t>(p.id));
        tool.write_u8(static_cast<uint8_t>(kToolWeapon));
        w.broadcast(tool, true);
    }
    say_inventory(player);
    return true;
}

bool Containers::swap(int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    // The pockets' guns in their own order; fewer than two is
    // nothing to turn. The worn one stands first among them, and
    // the hand takes the second spare when three ride the pockets,
    // the first when only two do: the spares keep their own order,
    // each turn hands the worn one back a place, and every gun
    // takes its turn at the hands.
    std::vector<int> guns;
    for (size_t k = 0; k < pockets[player].size(); ++k)
        if (proto::loot_is_gun(pockets[player][k].id))
            guns.push_back(static_cast<int>(k));
    if (guns.size() < 2) return false;
    wear(player, guns[guns.size() >= 3 ? 2 : 1]);
    return true;
}

bool Containers::put(int player, int box, int index) {
    if (box < 0 || box >= static_cast<int>(standing.size()))
        return false;
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (index < 0 ||
        index >= static_cast<int>(pockets[player].size()))
        return false;
    // The stack leaves the pockets whole, its own count riding it:
    // a pile handed back keeps the pile it stands in, however it
    // came by it - and a gun its own magazine. The pocket's own
    // word names the copy: two of a kind stand on two slots.
    const proto::LootItem entry = pockets[player][index];
    if (!take_off(player, index)) return false;
    // The tier fills a box's shelves once, at the opening; what a
    // hand hands back always finds its place, however full they
    // stand.
    holds[box].push_back(entry);
    say_contents();
    say_inventory(player);
    return true;
}

bool Containers::drop(int player, int index) {
    if (!take_off(player, index)) return false;
    // The ground's own drop is a later word; this one only says
    // the thing is gone from the pockets, for good.
    say_inventory(player);
    return true;
}

bool Containers::use(int player, int index) {
    // Only a pocket's own goods are used: the guns and the spade
    // are worn, not used. The goods' own effects are a later
    // word; this one empties the case. The pocket's own word
    // names the stack.
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (index < 0 ||
        index >= static_cast<int>(pockets[player].size()))
        return false;
    if (!proto::loot_is_equipment(pockets[player][index].id))
        return false;
    // The armor is worn, not used: its own word is the hurt it
    // stands, and no pocket's case empties it by a use.
    if (proto::loot_is_armor(pockets[player][index].id)) {
        if (w.players[player])
            w.system_chat("The armor is worn, not used.",
                          w.players[player]->id);
        return false;
    }
    if (!take_off(player, index)) return false;
    say_inventory(player);
    return true;
}

void Containers::on_tick(Host&) {
    if (w.world_time < resend_next) return;
    resend_next = w.world_time + kResend;
    say();
    say_contents();
    for (auto& o : w.players)
        if (o && o->peer) say_inventory(o->id);
}


void Containers::settle() {
    // A box stands while any cell of its ground plane holds; dug from
    // under, it falls a block at a time until something takes it again
    // - the bottom of a shaft, another box's roof, whatever the map
    // keeps lower - and only the map's own air is on the way. A pass
    // that moved a box asks for another: a box that rode a box down
    // has not fallen yet, and its own turn comes the pass after. The
    // shaft a box lands in keeps it: a crate can be buried by its own
    // fall, and the digger who wants it back digs it out.
    bool fell = false;
    bool moved_any = true;
    while (moved_any) {
        moved_any = false;
        for (StandingContainer& s : standing) {
            const ContainerKind& k = kinds[s.kind];
            if (k.vox_x < 1 || k.vox_y < 1 || k.vox_z < 1) continue;
            const int old_z = s.z;
            while (s.z < SolidMap::SIZE_Z - 2) {
                const training::ContainerFootprint f =
                    standing_footprint(k, s.x, s.y, s.z, s.face);
                bool held = false;
                for (int cx = f.x0; cx <= f.x1 && !held; ++cx)
                    for (int cy = f.y0; cy <= f.y1 && !held; ++cy)
                        if (w.phys_map.solid(cx, cy, s.z)) held = true;
                if (held) break;
                ++s.z;
            }
            if (s.z == old_z) continue;
            // The cells the box owned at its old seat go back to the
            // map, and the ones it owns at its new seat are taken - a
            // cell the map itself keeps solid stays the map's own,
            // whichever way the box moved through it.
            const training::ContainerFootprint was =
                standing_footprint(k, s.x, s.y, old_z, s.face);
            for (int cx = was.x0; cx <= was.x1; ++cx)
                for (int cy = was.y0; cy <= was.y1; ++cy)
                    for (int cz = was.z_top; cz < old_z; ++cz)
                        if (!w.map.solid(cx, cy, cz))
                            w.phys_map.set_block(cx, cy, cz, false);
            const training::ContainerFootprint rests =
                standing_footprint(k, s.x, s.y, s.z, s.face);
            for (int cx = rests.x0; cx <= rests.x1; ++cx)
                for (int cy = rests.y0; cy <= rests.y1; ++cy)
                    for (int cz = rests.z_top; cz < s.z; ++cz)
                        if (!w.map.solid(cx, cy, cz))
                            w.phys_map.set_block(cx, cy, cz, true);
            moved_any = true;
            fell = true;
        }
    }
    if (fell) say();
}

}  // namespace feature
}  // namespace host
