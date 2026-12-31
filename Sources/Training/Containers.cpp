#include "Containers.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>

#include "ContainerFootprint.h"
#include "WeaponTiers.h"
#include "Armory.h"

namespace host {
namespace feature {

namespace {

uint8_t random_charm() {
    static std::mt19937 rng(std::random_device{}());
    static std::uniform_int_distribution<int> pick(1, proto::kLootCharmCount);
    return static_cast<uint8_t>(pick(rng));
}

// One weighted draw from a pool. Zero-weight entries never answer; an
// empty pool, or one whose weights are all zero, returns -1 so the caller
// can leave that shelf empty instead of silently drawing a disabled item.
template <typename T, typename Rng>
int weighted_pick(const std::vector<std::pair<T, int>>& pool, Rng& rng) {
    int total = 0;
    for (const auto& entry : pool)
        if (entry.second > 0) total += entry.second;
    if (total <= 0) return -1;
    int roll = std::uniform_int_distribution<int>(0, total - 1)(rng);
    for (size_t i = 0; i < pool.size(); ++i) {
        if (pool[i].second <= 0) continue;
        roll -= pool[i].second;
        if (roll < 0) return static_cast<int>(i);
    }
    return -1;
}

// The [loot_weights] key of one armory weapon/tier couple. Toml folds
// section and key names to lower case, so the table's display name is
// folded here too (all current names are plain ASCII).
std::string armory_weight_key(uint8_t code) {
    std::string key = "armory.";
    const char* name =
        training::armory::kWeapons[proto::loot_armory_code_index(code)].name;
    for (const char* p = name; *p != '\0'; ++p) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        key += c;
    }
    key += ".t";
    key += static_cast<char>('0' + proto::loot_armory_code_tier(code));
    return key;
}

// The [scrap_items] key of any craftable item. Tiered plain items use
// rifle.t1, backpack.t1, vest.t1 or helmet.t1; armory couples keep the same
// armory.<weapon>.t<tier> spelling as [loot_weights].
std::string scrap_key(uint8_t item) {
    std::string key;
    if (proto::loot_is_armory(item)) {
        key = "armory.";
        const char* name = training::armory::kWeapons[
            proto::loot_armory_index(item)].name;
        for (const char* p = name; *p != '\0'; ++p) {
            char c = *p;
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
            key += c;
        }
    } else if (proto::loot_is_gun(item)) {
        static const char* const kinds[3] = {"rifle", "smg", "shotgun"};
        key = kinds[proto::loot_gun_kind(item)];
    } else if (proto::loot_is_backpack(item)) {
        key = "backpack";
    } else if (proto::loot_is_vest(item)) {
        key = "vest";
    } else if (proto::loot_is_helmet(item)) {
        key = "helmet";
    } else {
        switch (item) {
        case proto::kLootSpade: return "spade";
        case proto::kLootBandage: return "bandage";
        case proto::kLootMedkit: return "medkit";
        case proto::kLootLightAmmo: return "light_ammo";
        case proto::kLootHeavyAmmo: return "heavy_ammo";
        case proto::kLootShotgunAmmo: return "shotgun_ammo";
        case proto::kLootGrenade: return "grenade";
        case proto::kLootSmokeGrenade: return "smoke_grenade";
        case proto::kLootMine: return "mine";
        case proto::kLootC4: return "c4";
        case proto::kLootRocketAmmo: return "rocket_ammo";
        case proto::kLootSilencer: return "silencer";
        default: return {};
        }
    }
    key += ".t";
    key += static_cast<char>('0' + proto::loot_tier(item));
    return key;
}

uint32_t scrap_number(double value) {
    if (!(value > 0.0)) return 0;
    const double cap = static_cast<double>(proto::kLootScrapStackMax);
    return static_cast<uint32_t>(value > cap ? cap : value);
}

// A stale [scrap_items] line must not make an armory tier craftable after
// its [armory.*] tiers list changes. Recycling stays available for copies
// already in the world; only the craft side is gated here.
bool scrap_craftable_tier(uint8_t item) {
    return !proto::loot_is_armory(item) ||
           training::armory::DrawnAt(proto::loot_armory_index(item),
                                     proto::loot_tier(item));
}

// Direct crafts use the same ammo counts as ordinary container stacks.
// Bandages are the explicit exception: two for the unchanged craft cost.
uint32_t craft_output_count(uint8_t item) {
    switch (item) {
    case proto::kLootLightAmmo: return 32;
    case proto::kLootHeavyAmmo: return 15;
    case proto::kLootShotgunAmmo: return 9;
    case proto::kLootBandage: return 2;
    default: return 1;
    }
}

// Clear radius around the starting zone centre: no container is
// placed this close, so the spawning ground is never blocked.
constexpr int kSpawnClear = 24;
// How many random cells a kind tries before giving up.
constexpr int kPlaceAttempts = 600;
// Seconds between full standing-set resends, the same pace as the
// sentries' state.
constexpr double kResend = 5.0;
// The plane the ground's own surface sits at, the engine's
// own z - the sky 0, the rock 63: the buildings stand
// above it, the metro and the sewers under.
constexpr int kGroundPlane = 40;
// The colour the prop blocks wear, said for the server's
// own nobody before the builds: the clients that draw the
// models hide the blocks, and an eye that missed the
// packet reads no more than a plain wall out of them.
constexpr uint32_t kPropBlockColour = 0x3C3C3Cu;
// The health a breakable's blocks stand at, read off the
// kind's own hits: a block's health rides its colour's
// high byte, the word every bullet writes down. One hit
// buys the first block one rifle round, two buy it two,
// three or more the terrain's own full stock.
constexpr uint32_t prop_block_health(int hits) {
    if (hits <= 1) return 50u;
    if (hits == 2) return 85u;
    return 127u;
}
// The grass rule's own margins, in colour levels: the least
// of red and green over the blue, and red's own drift from
// green - the map's grass is an olive, its red and green
// near level. The grey rock's own blue rides within eight
// of its red, its light and jitter together reaching
// eighteen: the bar stands over it.
constexpr int kGrassBlueGap = 20;
constexpr int kGrassRedDrift = 20;
// The rooms' own rules, read off the map's ceilings: a
// ceiling cell is a solid block with air right under it, a
// room a ceiling patch of one piece - walls reach the roof,
// doors and windows never do, so the patch's border reads
// the walls' own line. A room answers with floors four
// blocks wide in the air at the least, and nine of its ten
// border cells against a wall - a balcony's underside
// opens on its free side and answers none.
constexpr int kRoomMinFloor = 25;
constexpr int kRoomWallShare = 90;
// A corridor the walls' own line draws narrow: a patch
// any straight cut of four blocks or fewer, in either
// axis, is one, and a corridor stands no furniture.
constexpr int kRoomCorridorSide = 4;
// The rooms' own furniture, drawn by the size the
// ceiling's own flood counts: a small room under sixty
// cells asks the frames and the chairs its own size
// shares, a middle room sixty to a hundred thirty
// stands a wall piece, a frame four rolls in ten and a
// core box, a large room over a hundred thirty cells
// stands two wall pieces,
// a core box and a frame, then its own size shares of a
// second frame, a second core box and a chair. The chair
// a table brings adds a second three rolls in ten, a
// lone chair a second three rolls in ten in a small
// room and eight in a large one. One roll in twenty the
// room stands nothing at all, the room the map drew
// keeping its own quiet.
constexpr int kRoomEmptyShare = 5;
constexpr int kRoomSmallMax = 60;
constexpr int kRoomLargeMin = 131;
constexpr int kRoomFrameRise = 3;
constexpr int kRoomFrameShare = 40;
constexpr int kChairWithTable = 30;
constexpr int kChairSmallSecond = 30;
constexpr int kChairLargeSecond = 80;

// A gun's full magazine size: the clip its kind and tier carry, the
// rounds a fresh copy from a shelf starts with.
uint8_t gun_clip(uint8_t item) {
    if (proto::loot_is_armory(item)) {
        return static_cast<uint8_t>(
          training::armory::Spec(proto::loot_armory_index(item),
                                 proto::loot_tier(item))
            .clip);
    }
    const uint8_t kind = proto::loot_gun_kind(item);
    const uint8_t rung =
        training::tiers::loot_rung(proto::loot_tier(item));
    return static_cast<uint8_t>(
        training::tiers::kGuns[kind][rung].clip);
}

// Tests one cell of a column bitmap: bit z is the ground plane,
// lower bits are the cells above it; bits below zero do not
// exist, so the sky never fills.
bool fills_cell(uint64_t col, int bit) {
    return bit >= 0 && bit <= 63 && ((col >> bit) & 1ull) != 0ull;
}

// The cells a standing box occupies, with its quarter turn applied:
// a box turned by an odd number of quarter turns swaps its x and y
// voxel extents. The client derives the same swap from the same
// data, so both sides must compute it alike (ContainerFootprint.h,
// the one arithmetic both sides share).
training::ContainerFootprint standing_footprint(const ContainerKind& k,
                                                int x, int y, int z,
                                                uint8_t face) {
    const bool turned = (face & 1) != 0;
    // A furniture kind's back stands flush against the wall its
    // face names, so its footprint leans on that wall's own
    // face; every other kind keeps the box centred on its cell.
    const int back =
      k.place == kPlaceFurniture ? (face + 1) % 4 : -1;
    return training::container_footprint(
        turned ? k.vox_y : k.vox_x, turned ? k.vox_x : k.vox_y,
        k.vox_z, k.scale, x, y, z, k.hitbox, back);
}

// One floor cell a room lent: the ground plane it stands on.
struct RoomCell {
    uint16_t x = 0, y = 0;
    uint8_t z = 0;
};

// One room the map carries: the z plane its ceiling sits
// at, the count of the cells its ceiling covers, and the
// floor cells that lie under it on the room's own main
// floor - the level the most of its columns land on.
struct RoomPatch {
    int ceil_z = 0;
    int ceil_n = 0;
    std::vector<RoomCell> cells;
};

// The rooms the map carries, read off its ceilings. A
// ceiling cell is a solid block with air right under it, a
// room a ceiling patch of one piece: walls reach up to the
// roof and doors and windows never do, so the patch's
// border is the walls' own line, the one line a window
// never breaks. Every cell of the patch drops through its
// air to the floor under it - four blocks of headroom at
// the least - and the room asks every column to land
// clean on the one level: a floor that breaks, cluttered
// with blocks or split in storeys, is no floor the
// furniture trusts. A patch under twenty-five cells
// stands no furniture, and a patch a straight cut of
// four blocks or fewer, in either axis - a corridor,
// though the hall it joins widen - stands none either.
// A border cell counts for the room
// only against a wall, a neighbour solid at the ceiling's
// plane or a lower ceiling answering within the four below;
// nine of the ten the room asks, or it is no room - a
// balcony's underside opens on its free side and carries
// none.
std::vector<RoomPatch> detect_rooms(World& w) {
    std::vector<RoomPatch> rooms;
    // one bit a ceiling cell, the columns' own words
    std::vector<uint64_t> seen(512 * 512, 0);
    static constexpr int kDX[4] = {1, 0, -1, 0};
    static constexpr int kDY[4] = {0, 1, 0, -1};
    for (int x = 1; x <= 510; ++x)
        for (int y = 1; y <= 510; ++y) {
            const uint64_t col = w.phys_map.column(x, y);
            for (int zc = 1; zc <= 62; ++zc) {
                if (((col >> zc) & 1ull) == 0ull ||
                    ((col >> (zc + 1)) & 1ull) != 0ull)
                    continue;
                const size_t ci =
                  static_cast<size_t>(x) * 512 +
                  static_cast<size_t>(y);
                if (((seen[ci] >> zc) & 1ull) != 0ull)
                    continue;
                seen[ci] |= 1ull << zc;
                RoomPatch patch;
                patch.ceil_z = zc;
                std::vector<int> stack;
                stack.push_back(x * 512 + y);
                int walled = 0, open = 0;
                // the flood's own bounds, the sides its
                // span names, and every cell it covers,
                // its straight cuts to count
                int span_x0 = 511, span_x1 = 0;
                int span_y0 = 511, span_y1 = 0;
                std::vector<int> flood_cells;
                // The ceiling's own flood counts the room,
                // every cell it covers; the floors the
                // columns land on name the room's own main
                // level, the one the most of them touch.
                int ceil_n = 0;
                int floor_tally[64] = {};
                std::vector<RoomCell> landing;
                std::vector<char> landing_free;
                while (!stack.empty()) {
                    const int cell = stack.back();
                    stack.pop_back();
                    const int cx = cell / 512;
                    const int cy = cell % 512;
                    ++ceil_n;
                    flood_cells.push_back(cell);
                    if (cx < span_x0)
                        span_x0 = cx;
                    if (cx > span_x1)
                        span_x1 = cx;
                    if (cy < span_y0)
                        span_y0 = cy;
                    if (cy > span_y1)
                        span_y1 = cy;
                    // the floor under this ceiling cell
                    const uint64_t ccol =
                        w.phys_map.column(cx, cy);
                    int f = zc + 1;
                    while (f <= 61 &&
                           ((ccol >> f) & 1ull) == 0ull)
                        ++f;
                    const bool spawn_close =
                        std::abs(cx -
                                 training::kZtalkahSpawnX) <=
                          kSpawnClear &&
                        std::abs(cy -
                                 training::kZtalkahSpawnY) <=
                          kSpawnClear;
                    if (f <= 61 && f - zc - 1 >= 4) {
                        ++floor_tally[f];
                        landing.push_back(RoomCell{
                          static_cast<uint16_t>(cx),
                          static_cast<uint16_t>(cy),
                          static_cast<uint8_t>(f)});
                        landing_free.push_back(
                          spawn_close ? 0 : 1);
                    }
                    for (int d = 0; d < 4; ++d) {
                        const int nx = cx + kDX[d];
                        const int ny = cy + kDY[d];
                        // the map's own edge reads as a wall
                        if (nx < 1 || nx > 510 || ny < 1 ||
                            ny > 510) {
                            ++walled;
                            continue;
                        }
                        const uint64_t ncol =
                            w.phys_map.column(nx, ny);
                        if (((ncol >> zc) & 1ull) == 0ull) {
                            if ((ncol >> zc) & 0x1Full)
                                // a lower ceiling answers
                                // within the four below: a
                                // step between two floors
                                ++walled;
                            else
                                ++open;
                            continue;
                        }
                        if (((ncol >> (zc + 1)) & 1ull) !=
                            0ull) {
                            // solid through: a wall's own top
                            ++walled;
                            continue;
                        }
                        const size_t ni =
                          static_cast<size_t>(nx) * 512 +
                          static_cast<size_t>(ny);
                        if (((seen[ni] >> zc) & 1ull) != 0ull)
                            continue;
                        seen[ni] |= 1ull << zc;
                        stack.push_back(nx * 512 + ny);
                    }
                }
                // The level the clean columns name: the
                // floor the most of them land on. The room
                // asks the ceiling's own flood for its size
                // and the floors' own word back: every
                // column must land clean on the one level,
                // the whole of the ceiling's area answered -
                // a floor that breaks under its clutter or
                // splits in storeys stands no furniture,
                // and a straight cut of four blocks or
                // fewer names a corridor that stands none.
                int floor_star = 0, star_tally = 0;
                for (int fl = 1; fl <= 63; ++fl)
                    if (floor_tally[fl] > star_tally) {
                        floor_star = fl;
                        star_tally = floor_tally[fl];
                    }
                // The patch's own straight cuts, both axes:
                // a cut of four blocks or fewer names a
                // corridor - the hall it joins never waives
                // the corridor's own narrow word.
                bool side_ok = true;
                {
                    std::vector<int> cut_x(
                      span_x1 - span_x0 + 1, 0);
                    std::vector<int> cut_y(
                      span_y1 - span_y0 + 1, 0);
                    for (const int c : flood_cells) {
                        ++cut_x[c / 512 - span_x0];
                        ++cut_y[c % 512 - span_y0];
                    }
                    for (const int v : cut_x)
                        if (v <= kRoomCorridorSide)
                            side_ok = false;
                    for (const int v : cut_y)
                        if (v <= kRoomCorridorSide)
                            side_ok = false;
                }
                if (ceil_n >= kRoomMinFloor &&
                    star_tally == ceil_n && side_ok &&
                    walled * 100 >=
                      (walled + open) * kRoomWallShare) {
                    patch.ceil_n = ceil_n;
                    for (size_t li = 0; li < landing.size();
                         ++li)
                        if (landing[li].z == floor_star &&
                            landing_free[li] != 0)
                            patch.cells.push_back(
                              landing[li]);
                    rooms.push_back(std::move(patch));
                }
            }
        }
    return rooms;
}

}  // namespace

void Containers::load_tuning(const Toml& toml) {
    if (const Toml::Value* v = toml.find("containers", "count"))
        if (v->number >= 1 && v->number <= 1000)
            count = static_cast<int>(v->number);
    // The grounds' own counts: boxes under the open sky and
    // boxes under the ground plane, named each by its own
    // line. Neither named: a fifth of the count outside,
    // fifty under the ground.
    if (const Toml::Value* v = toml.find("containers", "outside"))
        if (v->number >= 0 && v->number <= 1000)
            outside = static_cast<int>(v->number);
    if (const Toml::Value* v = toml.find("containers", "underground"))
        if (v->number >= 0 && v->number <= 1000)
            underground = static_cast<int>(v->number);

    // Random shelf weights. Missing keys keep the old pools' probabilities;
    // zero disables an item, and values are capped to keep every sum small.
    loot_weights = LootWeights{};
    auto weight = [&toml](const char* key, int& target) {
        if (const Toml::Value* v = toml.find("loot_weights", key))
            if (v->number >= 0)
                target = v->number > 1000
                             ? 1000
                             : static_cast<int>(v->number);
    };
    weight("spade", loot_weights.spade);
    weight("rifle", loot_weights.rifle);
    weight("smg", loot_weights.smg);
    weight("shotgun", loot_weights.shotgun);
    weight("armory", loot_weights.armory);
    weight("backpack", loot_weights.backpack);
    weight("bandage", loot_weights.bandage);
    weight("medkit", loot_weights.medkit);
    weight("light_ammo", loot_weights.light_ammo);
    weight("heavy_ammo", loot_weights.heavy_ammo);
    weight("shotgun_ammo", loot_weights.shotgun_ammo);
    weight("grenade", loot_weights.grenade);
    weight("smoke_grenade", loot_weights.smoke_grenade);
    weight("mine", loot_weights.mine);
    weight("c4", loot_weights.c4);
    weight("rocket_ammo", loot_weights.rocket_ammo);
    weight("silencer", loot_weights.silencer);
    weight("helmet", loot_weights.helmet);
    weight("vest", loot_weights.vest);
    // Individual armory couples use keys such as armory.sv99.t4. They
    // default to one, which keeps the old uniform draw among eligible
    // couples. The category-wide `armory` key above is a different entry.
    for (const Toml::Entry& e : toml.section("loot_weights")) {
        if (e.first.rfind("armory.", 0) != 0 ||
            !(e.second.number >= 0))
            continue;
        const int value = e.second.number > 1000
                              ? 1000
                              : static_cast<int>(e.second.number);
        bool found = false;
        for (auto& item : loot_weights.armory_items) {
            if (item.first != e.first) continue;
            item.second = value;
            found = true;
            break;
        }
        if (!found)
            loot_weights.armory_items.push_back({e.first, value});
    }

    // Craft costs and recycle values are server-owned. Each line is
    // `key = craft_cost, recycle_per_unit`; a missing pair means zero.
    scrap_values.assign(256, ScrapValue{});
    for (int item = 1; item < proto::kLootScraps; ++item) {
        const std::string key = scrap_key(static_cast<uint8_t>(item));
        if (key.empty()) continue;
        const Toml::Value* v = toml.find("scrap_items", key);
        if (v == nullptr || v->numbers.empty()) continue;
        ScrapValue value;
        value.craft = scrap_number(v->numbers[0]);
        if (v->numbers.size() > 1)
            value.recycle = scrap_number(v->numbers[1]);
        scrap_values[static_cast<size_t>(item)] = value;
    }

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
                // outside (the file default), inside, or both: the
                // grounds this kind asks of the map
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
            else if (e.first == "count" && e.second.number >= 0)
                // The kind's own count: the exact number it
                // stands, its weight no longer drawn.
                k.count = e.second.number > 1000
                              ? 1000
                              : static_cast<int>(e.second.number);
            else if (e.first == "above" && e.second.number >= 0)
                // The plane the kind's floor stands above, in
                // the engine's own z: the sky is 0 and the
                // rock 63, so a floor above 40 sits at a z
                // under 40.
                k.above = e.second.number > 63
                              ? 63
                              : static_cast<int>(e.second.number);
            else if (e.first == "below" && e.second.number >= 0)
                // The plane the kind's floor stands under, the
                // same z: a floor below 40 sits at a z over 40,
                // the rooms the ground itself keeps.
                k.below = e.second.number > 63
                              ? 63
                              : static_cast<int>(e.second.number);
            else if (e.first == "weapons" && e.second.number >= 0)
                k.weapon_slots = e.second.number > 10
                                     ? 10
                                     : static_cast<int>(e.second.number);
            else if (e.first == "equipment" && e.second.number >= 0)
                k.equipment_slots = e.second.number > 16
                                        ? 16
                                        : static_cast<int>(e.second.number);
            else if (e.first == "scrap_min" && e.second.number >= 0)
                k.scrap_min = e.second.number > proto::kLootScrapStackMax
                                  ? static_cast<int>(proto::kLootScrapStackMax)
                                  : static_cast<int>(e.second.number);
            else if (e.first == "scrap_max" && e.second.number >= 0)
                k.scrap_max = e.second.number > proto::kLootScrapStackMax
                                  ? static_cast<int>(proto::kLootScrapStackMax)
                                  : static_cast<int>(e.second.number);
            else if (e.first == "max_tier" && e.second.number >= 1)
                // The highest tier this kind's shelves can draw;
                // absent keeps every tier available.
                k.max_tier = e.second.number > proto::kLootTierMax
                                 ? proto::kLootTierMax
                                 : static_cast<int>(e.second.number);
            else if (e.first == "placement") {
                // The kind's neighbour rule: furniture places its
                // back against a wall, a crate keeps every wall
                // clear, and any other value minds none.
                if (e.second.text == "furniture")
                    k.place = kPlaceFurniture;
                else if (e.second.text == "crate")
                    k.place = kPlaceCrate;
                else
                    k.place = kPlaceAny;
            }
            else if (e.first == "hitbox" && e.second.number > 0)
                k.hitbox = e.second.number > 8
                                ? 8
                                : static_cast<float>(e.second.number);
            else if (e.first == "hits" && e.second.number >= 0)
                k.hits = e.second.number > 255
                             ? 255
                             : static_cast<int>(e.second.number);
            else if (e.first == "decoration")
                k.decoration = e.second.text == "true" ||
                               e.second.text == "yes" ||
                               e.second.number >= 1.0;
            else if (e.first == "collision")
                // The fallen bodies' own word: false and the kind
                // lends the map no cell, walked over and shot
                // through, its shelves and its name intact.
                k.collide = !(e.second.text == "false" ||
                              e.second.text == "no" ||
                              e.second.number < 1.0);
                else if (e.first == "sink" && e.second.number > 0)
                	// The sink: how deep the body sits in its own
                	// anchor, in model voxels - the drawn grid's feet
                	// are not always the mesh's own, and the draw
                	// drops the body the share this names.
                	k.sink = e.second.number > 25.5
                	               ? 25.5F
                	               : static_cast<float>(e.second.number);
            else if (e.first == "shot" && e.second.number >= 0)
                // The shot box: the depth of the box a shot is
                // tested against, kept down from the mesh's own
                // top, in model voxels - the air under a table's
                // plate is not the table, and a bullet through
                // it flies on. Zero keeps the drawn box whole.
                k.shot = e.second.number > 255
                             ? 255.0F
                             : static_cast<float>(e.second.number);
        }
        // A kind with nothing to draw is no kind at all; the section
        // name's tail names the ones the file leaves unnamed.
        if (k.model.empty()) continue;
        if (k.name.empty()) k.name = sec.first.substr(10);
        if (k.weight < 1) k.weight = 1;
        // Default slot counts for the kinds the interface knows by
        // name: a file that sets no counts keeps the named box's
        // own shelves.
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
        // The props the interface knows by name answer the shot and
        // the burst the same way: a section that names no hits for
        // one keeps the prop's own count, so the tables and the
        // chairs never stand unbreakable by mistake.
        else if (k.name == "Wooden table") {
            if (k.hitbox <= 0.0F) k.hitbox = 1.0F;
            if (k.hits <= 0) k.hits = 2;
            if (k.shot <= 0.0F) k.shot = 4.0F;
        } else if (k.name == "Wooden chair") {
            if (k.hits <= 0) k.hits = 1;
            if (k.shot <= 0.0F) k.shot = 18.0F;
        } else if (k.name == "Armchair") {
            if (k.hits <= 0) k.hits = 2;
        }
        // A file that renames its props keeps their counts anyway:
        // the models themselves name the breakable ones, whatever
        // the interface shows, whatever the section says.
        if (k.hits <= 0) {
            if (k.model.find("WoodenTable.kv6") !=
                std::string::npos) {
                if (k.hitbox <= 0.0F) k.hitbox = 1.0F;
                k.hits = 2;
                if (k.shot <= 0.0F) k.shot = 4.0F;
            } else if (k.model.find("WoodenChair.kv6") !=
                       std::string::npos) {
                k.hits = 1;
                if (k.shot <= 0.0F) k.shot = 18.0F;
            } else if (k.model.find("PurpleArmchair.kv6") !=
                       std::string::npos) {
                k.hits = 2;
            }
        }
        if (k.scrap_max < k.scrap_min) k.scrap_max = k.scrap_min;
        kinds.push_back(std::move(k));
    }
}

void Containers::on_start(Host& h) {
    if (scrap_values.size() < 256) scrap_values.resize(256);
    if (kinds.empty()) {
        // No sections, or none the file defined: the two placeholder
        // kinds the mode was built around stand anyway.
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
    // One shared dynamic kind for player deaths. It never enters the random
    // placement pools: on_death appends its standing entries explicitly.
    if (body_kind < 0 || body_kind >= static_cast<int>(kinds.size())) {
        ContainerKind body;
        body.name = "Fallen player";
        body.model = "Models/Player/Rifle/Dead.kv6";
        body.stand = kStandOutside;
        body.weight = 0;
        body.collide = false;
        body_kind = static_cast<int>(kinds.size());
        kinds.push_back(std::move(body));
    }
    // The game read each model's kv6 header; a kind whose model was
    // found keeps the voxel sizes it reported. A kind whose model
    // was not found gets no collision cells: the server gives no
    // wall a client will not draw.
    for (ContainerKind& k : kinds)
        for (const host::ModelSize& m : model_sizes)
            if (m.path == k.model) {
                k.vox_x = m.x;
                k.vox_y = m.y;
                k.vox_z = m.z;
                break;
            }
    standing.clear();
    // The count the tuning names is the loot's own: only the kinds
    // with shelves spend it, and the seen-only props - the tables,
    // the armchairs, the tufts - stand on top of it, the share
    // their own weights name. The chairs never draw on their own:
    // every table that lands brings one or two along.
    std::vector<char> loot_kind(kinds.size(), 0);
    std::vector<char> scene_kind(kinds.size(), 0);
    std::vector<char> exact_kind(kinds.size(), 0);
    int scene_total = 0, all_total = 0;
    int chair_kind = -1, table_kind = -1;
    for (size_t i = 0; i < kinds.size(); ++i) {
        const ContainerKind& k = kinds[i];
        if (k.weapon_slots + k.equipment_slots > 0 || k.scrap_max > 0) {
            loot_kind[i] = 1;
            all_total += k.weight;
        } else if (k.count >= 0) {
            // The kind the file counts out stands its own
            // count, its weight no longer drawn.
            exact_kind[i] = 1;
        } else if (k.name != "Wooden chair" &&
                   k.name != "Wooden table" &&
                   k.name != "Armchair" &&
                   k.name != "Sofa" &&
                   k.name != "Camp bed" &&
                   k.name != "Wooden bed" &&
                   k.name != "Wooden shelf" &&
                   k.name.rfind("Frame ", 0) != 0) {
            // the rooms stand the tables, the chairs, the
            // armchairs and the frames themselves, each by
            // its own size's word: no scenery share draws
            // them
            scene_kind[i] = 1;
            scene_total += k.weight;
        }
        if (k.name == "Wooden chair")
            chair_kind = static_cast<int>(i);
        if (k.name == "Wooden table")
            table_kind = static_cast<int>(i);
    }
    // One kind of the mask, drawn by weight among those of it that
    // ask for the ground; -1 when none of them asks for it.
    const auto draw_kind = [&](const std::vector<char>& mask,
                               int ground) {
        int total = 0;
        for (size_t i = 0; i < kinds.size(); ++i)
            if (mask[i] != 0 && (kinds[i].stand & ground) != 0)
                total += kinds[i].weight;
        if (total <= 0) return -1;
        int roll =
          std::uniform_int_distribution<int>(0, total - 1)(w.rng);
        for (size_t i = 0; i < kinds.size(); ++i)
            if (mask[i] != 0 && (kinds[i].stand & ground) != 0) {
                roll -= kinds[i].weight;
                if (roll < 0) return static_cast<int>(i);
            }
        return -1;
    };
    // A table lands and its chairs come with it: one or two seats
    // on the table's own floor, each clear of the table's own
    // cells and of every box but the set it serves, the back of
    // each turned away from the table it serves.
    const auto bring_chairs = [&](const StandingContainer& table,
                                  int seats = -1) {
        if (chair_kind < 0 || table.z < 3) return;
        const ContainerKind& tk = kinds[table.kind];
        if (tk.vox_x < 1 || tk.vox_y < 1) return;
        const training::ContainerFootprint own = standing_footprint(
          tk, table.x, table.y, table.z, table.face);
        std::vector<int> kin;
        kin.push_back(static_cast<int>(standing.size()) - 1);
        std::uniform_int_distribution<int> step(-2, 2);
        if (seats < 0)
            seats = std::uniform_int_distribution<int>(
              1, 2)(w.rng);
        for (int seat = 0; seat < seats; ++seat)
            for (int attempt = 0; attempt < 8; ++attempt) {
                const int dx = step(w.rng);
                const int dy = step(w.rng);
                if (dx == 0 && dy == 0) continue;
                const int x = static_cast<int>(table.x) + dx;
                const int y = static_cast<int>(table.y) + dy;
                if (x < 2 || x > 509 || y < 2 || y > 509) continue;
                if (std::abs(x - training::kZtalkahSpawnX) <=
                        kSpawnClear &&
                    std::abs(y - training::kZtalkahSpawnY) <=
                        kSpawnClear)
                    continue;
                // the table's own cells stay the table's
                if (x >= own.x0 && x <= own.x1 && y >= own.y0 &&
                    y <= own.y1)
                    continue;
                bool close = false;
                for (size_t si = 0; si < standing.size() && !close;
                     ++si)
                    if (std::find(kin.begin(), kin.end(),
                                  static_cast<int>(si)) ==
                          kin.end() &&
                        std::abs(static_cast<int>(standing[si].x) -
                                 x) <= 2 &&
                        std::abs(static_cast<int>(standing[si].y) -
                                 y) <= 2)
                        close = true;
                if (close) continue;
                // the seat stands on the table's own floor: the
                // ground solid there, the air its body asks above
                const uint64_t col = w.phys_map.column(x, y);
                if (((col >> table.z) & 1ull) == 0ull) continue;
                if (((col >> (table.z - 2)) & 3ull) != 0ull)
                    continue;
                // the seat looks at its table: the back points
                // away from it, the wall rule's own turn
                const int dir = std::abs(dx) >= std::abs(dy)
                                  ? (dx > 0 ? 0 : 2)
                                  : (dy > 0 ? 1 : 3);
                StandingContainer s;
                s.kind = static_cast<uint8_t>(chair_kind);
                s.x = static_cast<uint16_t>(x);
                s.y = static_cast<uint16_t>(y);
                s.z = table.z;
                s.face = static_cast<uint8_t>((dir + 3) % 4);
                standing.push_back(s);
                kin.push_back(static_cast<int>(standing.size()) -
                              1);
                break;
            }
    };
    // One loot box on the ground it was named for: the kind
    // drawn among the lootable kinds that ask for the ground,
    // the map's own word final - and the other ground answers
    // the share it keeps when the asked one gave no cell.
    const auto place_loot = [&](int ground, StandingContainer& s) {
        int chosen = draw_kind(loot_kind, ground);
        if (chosen >= 0 &&
            place_one(static_cast<size_t>(chosen), ground, s))
            return true;
        for (size_t i = 0; i < kinds.size(); ++i) {
            if (loot_kind[i] == 0 || (kinds[i].stand & ground) == 0)
                continue;
            if (place_one(i, ground, s)) return true;
        }
        // the ground the count named gave the loot no cell:
        // the other ground answers the share it keeps
        const int other = ground == kStandInside ? kStandOutside
                                                 : kStandInside;
        chosen = draw_kind(loot_kind, other);
        if (chosen >= 0 &&
            place_one(static_cast<size_t>(chosen), other, s))
            return true;
        for (size_t i = 0; i < kinds.size(); ++i) {
            if (loot_kind[i] == 0 || (kinds[i].stand & other) == 0)
                continue;
            if (place_one(i, other, s)) return true;
        }
        return false;
    };
    // The open sky's own count: the rooms own the covers'
    // share now - one wall piece and one crate slot a room -
    // and the file's inside no longer asked. A file that
    // names no count keeps a fifth of the old default.
    int want_outside = outside;
    if (want_outside < 0)
        want_outside = std::max(0, count / 5);
    // The open sky draws its boxes by weight as before: the
    // rooms own the covers' share now, a crate slot a room.
    int loot_out = 0;
    {
        int rounds = want_outside * 8 + 64;
        while (loot_out < want_outside && rounds-- > 0) {
            StandingContainer s;
            if (place_loot(kStandOutside, s)) {
                standing.push_back(s);
                ++loot_out;
            }
        }
    }
    // The ground's own underside keeps the old simple word:
    // no room asked of the metro's corridors - a cover with
    // four blocks of air beneath it, and the floor under
    // the ground plane - the loot drawn by weight among the
    // kinds that stand inside, the cabinet and the crates.
    int loot_under = 0;
    {
        int rounds = underground * 8 + 64;
        while (loot_under < underground && rounds-- > 0) {
            StandingContainer s;
            int chosen = draw_kind(loot_kind, kStandInside);
            bool stood = false;
            if (chosen >= 0)
                stood = place_one(
                  static_cast<size_t>(chosen), kStandInside, s,
                  kGroundPlane);
            if (!stood)
                for (size_t i = 0; i < kinds.size(); ++i) {
                    if (loot_kind[i] == 0 ||
                        (kinds[i].stand & kStandInside) == 0 ||
                        (kinds[i].above > 0 &&
                         kinds[i].above <= kGroundPlane))
                        continue;
                    if (place_one(i, kStandInside, s,
                                  kGroundPlane)) {
                        stood = true;
                        break;
                    }
                }
            if (stood) {
                standing.push_back(s);
                ++loot_under;
            }
        }
    }
    // The rooms the map carries stand their own furniture,
    // each by the size its ceiling names. A small room,
    // under sixty cells, asks the frames and the
    // chairs, each its own share of the room's own size. A
    // middle room, sixty to a hundred thirty, stands
    // one wall piece of the middle pool - the commode, the
    // armchair and the shelf above the ground plane, the
    // cabinet in the rooms the ground keeps under it - a
    // frame four rolls in ten and a core box the room's
    // own size shares: a bed, its head at the wall, a
    // table with its chairs, a crate or the trash. A
    // large room, over a hundred thirty cells, stands
    // two wall pieces of the wide pool - the
    // sofas and the wardrobe join the middle pieces - a
    // core box and a frame, then the room's own size shares
    // of a second frame, a second core box and a chair, the
    // chair eight rolls in ten bringing its second seat
    // along. One roll in twenty the room keeps its own quiet.
    // A map that carries no room stands no inside box at
    // all, and a corridor - a patch a straight cut of
    // four blocks or fewer - stands none either.
    int rooms_floored = 0, pieces_stood = 0, slots_stood = 0;
    int frames_stood = 0;
    {
        const std::vector<RoomPatch> rooms = detect_rooms(w);
        // The pools the rooms draw from, named by their
        // kinds: the wall pieces the middle rooms stand,
        // the wider pieces the large rooms add, the frames
        // every class hangs, and the core boxes the middle
        // and the large rooms stand at their centre - the
        // beds, their head at the wall, the middle rooms
        // alone.
        std::vector<int> wall_mid(kinds.size(), 0);
        std::vector<int> wall_wide(kinds.size(), 0);
        std::vector<int> frames(kinds.size(), 0);
        std::vector<int> core_mid(kinds.size(), 0);
        std::vector<int> core_large(kinds.size(), 0);
        for (size_t i = 0; i < kinds.size(); ++i) {
            const std::string& kn = kinds[i].name;
            if (kn == "Wooden commode" ||
                kn == "Armchair" ||
                kn == "Wooden shelf" ||
                kn == "Metal cabinet") {
                wall_mid[i] = kinds[i].weight;
            } else if (kn == "Sofa" ||
                       kn == "Wooden wardrobe") {
                wall_wide[i] = kinds[i].weight;
            } else if (kn.rfind("Frame ", 0) == 0) {
                frames[i] = kinds[i].weight;
            }
            if (kn == "Camp bed" ||
                kn == "Wooden bed" ||
                kn == "Wooden table" ||
                kn == "Wooden crate" ||
                kn == "Metal crate" ||
                kn == "Trash box") {
                core_mid[i] = kinds[i].weight;
            }
            if (kn == "Wooden table" ||
                kn == "Wooden crate" ||
                kn == "Metal crate" ||
                kn == "Trash box")
                core_large[i] = kinds[i].weight;
        }
        for (size_t i = 0; i < kinds.size(); ++i)
            wall_wide[i] += wall_mid[i];
        std::uniform_int_distribution<int> roll100(0, 99);
        // One kind at one of the room's own cells, drawn by
        // lot: the map's own word final - the neighbour
        // rules, the boxes already standing - and a small
        // room that walls every cell in waives the crate's
        // own shyness on its second pass.
        const auto room_place = [&](const RoomPatch& room,
                                    size_t kind_index,
                                    StandingContainer& out) {
            std::uniform_int_distribution<size_t> pick(
              0, room.cells.size() - 1);
            for (int loose = 0; loose < 2; ++loose) {
                for (int attempt = 0; attempt < 40;
                     ++attempt) {
                    const RoomCell& spot =
                        room.cells[pick(w.rng)];
                    if (place_at(kind_index, spot.x, spot.y,
                                 spot.z, loose != 0, out))
                        return true;
                }
            }
            return false;
        };
        // One kind drawn by weight from its pool, -1 when
        // the pool carries no weight at all.
        const auto pool_draw = [&](const std::vector<int>& pool,
                                   int total) {
            if (total <= 0) return -1;
            int roll =
              std::uniform_int_distribution<int>(
                0, total - 1)(w.rng);
            for (size_t i = 0; i < kinds.size(); ++i) {
                roll -= pool[i];
                if (roll < 0)
                    return static_cast<int>(i);
            }
            return -1;
        };
        // One wall piece at the room's own cells.
        const auto stand_piece = [&](const RoomPatch& room,
                                     const std::vector<int>& pool,
                                     int total) {
            const int kind_index = pool_draw(pool, total);
            if (kind_index < 0) return;
            StandingContainer s;
            if (room_place(room,
                           static_cast<size_t>(kind_index),
                           s)) {
                standing.push_back(s);
                ++pieces_stood;
            }
        };
        // One core box at the room's centre: a table lands
        // with its chairs, one seat and a second three
        // rolls in ten. A bed leans its head against the
        // wall the furniture's own word turns it to.
        const auto stand_core = [&](const RoomPatch& room,
                                    const std::vector<int>& pool,
                                    int total) {
            const int kind_index = pool_draw(pool, total);
            if (kind_index < 0) return;
            StandingContainer s;
            if (!room_place(room,
                            static_cast<size_t>(kind_index),
                            s))
                return;
            standing.push_back(s);
            ++slots_stood;
            if (kind_index == table_kind)
                bring_chairs(standing.back(),
                  1 + (roll100(w.rng) <
                         kChairWithTable ? 1 : 0));
        };
        // One frame hung on the wall, three blocks above
        // the floor: the wall's own face at the frame's own
        // height names its quarter turn. The wall must run
        // clean three blocks either way - no door and no
        // window inside the three - and its own corner ends
        // the run: the turn is no opening, the frame stands
        // on wall either way of it.
        const auto stand_frame = [&](const RoomPatch& room,
                                     const std::vector<int>& pool,
                                     int total) {
            const int kind_index = pool_draw(pool, total);
            if (kind_index < 0) return;
            static constexpr int kFDX[4] = {1, 0, -1, 0};
            static constexpr int kFDY[4] = {0, 1, 0, -1};
            // The wall at d, run out three blocks either
            // way. A column answers with the pairs its
            // cells make: both pairs whole is wall, the
            // top pair alone is a door, the bottom pair
            // alone is a window - and neither pair filled
            // is the corner the wall turns at or a doorway
            // running wide: the run breaks there the same,
            // and a frame hangs mid-wall, clear of corners
            // and openings both.
            const auto wall_clear = [&](int x, int y,
                                        int f, int d) {
                const int top =
                  f - kRoomFrameRise - 1;
                const int bx = x + kFDX[d];
                const int by = y + kFDY[d];
                const int ax = kFDX[(d + 1) % 4];
                const int ay = kFDY[(d + 1) % 4];
                // One side of the run, out to three: wall
                // columns carry it on, and an opening, a
                // stub or the wall's own end breaks it -
                // the frame hangs mid-wall, clear of the
                // corners and the doorways both.
                const auto side_clear = [&](int side) {
                    for (int k = 1; k <= 3; ++k) {
                        const uint64_t col =
                          w.phys_map.column(
                            bx + ax * k * side,
                            by + ay * k * side);
                        const bool low =
                          fills_cell(col, f - 1) &&
                          fills_cell(col, f - 2);
                        const bool high =
                          fills_cell(
                            col, f - kRoomFrameRise) &&
                          fills_cell(col, top);
                        if (low && high)
                            continue;
                        if (high)
                            return false;
                        if (low)
                            return false;
                        if (fills_cell(col, f - 1))
                            return false;
                        if (fills_cell(col, top))
                            return false;
                        // Neither pair stands filled: the wall
                        // turned here or a doorway runs wide,
                        // and the frame hangs nowhere near
                        // either - the run must find wall the
                        // whole three columns out.
                        return false;
                    }
                    return true;
                };
                // The anchor's own column hangs the frame:
                // it stands solid the whole height of it.
                const uint64_t col =
                  w.phys_map.column(bx, by);
                for (int b = f - 1; b >= top; --b)
                    if (!fills_cell(col, b))
                        return false;
                return side_clear(1) &&
                       side_clear(-1);
            };
            std::uniform_int_distribution<size_t> pick(
              0, room.cells.size() - 1);
            for (int attempt = 0; attempt < 40;
                 ++attempt) {
                const RoomCell& spot =
                    room.cells[pick(w.rng)];
                int walls[4], wall_n = 0;
                for (int d = 0; d < 4; ++d)
                    if (wall_clear(spot.x, spot.y,
                                   spot.z, d))
                        walls[wall_n++] = d;
                if (wall_n == 0) continue;
                const int wall = walls[
                  std::uniform_int_distribution<int>(
                    0, wall_n - 1)(w.rng)];
                StandingContainer s;
                if (place_at(kind_index, spot.x, spot.y,
                             spot.z - kRoomFrameRise,
                             false, s, wall)) {
                    standing.push_back(s);
                    ++frames_stood;
                    return;
                }
            }
        };
        // A lone chair, its second the share names: the
        // seats look at one another, no table to serve.
        const auto stand_chair = [&](const RoomPatch& room,
                                     int second_share) {
            if (chair_kind < 0) return;
            StandingContainer s;
            if (!room_place(room,
                            static_cast<size_t>(chair_kind),
                            s))
                return;
            standing.push_back(s);
            ++slots_stood;
            if (roll100(w.rng) < second_share)
                bring_chairs(standing.back(), 1);
        };
        for (const RoomPatch& room : rooms) {
            if (room.cells.empty())
                continue;
            ++rooms_floored;
            // The room's own bare draw, before any piece
            // is stood: one roll in twenty the room keeps
            // its own quiet.
            if (roll100(w.rng) < kRoomEmptyShare)
                continue;
            // The pools the room's own floors answer: the
            // kinds whose plane its cells sit on - the
            // furniture above ground, the cabinet under it.
            int room_low = 64, room_high = 0;
            for (const RoomCell& rc : room.cells) {
                if (rc.z < room_low) room_low = rc.z;
                if (rc.z > room_high) room_high = rc.z;
            }
            int wall_mid_total = 0, wall_wide_total = 0;
            int frames_total = 0, core_mid_total = 0;
            int core_large_total = 0;
            std::vector<int> wall_mid_pool(kinds.size(), 0);
            std::vector<int> wall_wide_pool(kinds.size(), 0);
            std::vector<int> frames_pool(kinds.size(), 0);
            std::vector<int> core_mid_pool(kinds.size(), 0);
            std::vector<int> core_large_pool(kinds.size(), 0);
            for (size_t i = 0; i < kinds.size(); ++i) {
                const ContainerKind& k = kinds[i];
                if (k.above > 0 && room_low >= k.above)
                    continue;
                if (k.below > 0 && room_high <= k.below)
                    continue;
                wall_mid_pool[i] = wall_mid[i];
                wall_wide_pool[i] = wall_wide[i];
                frames_pool[i] = frames[i];
                core_mid_pool[i] = core_mid[i];
                core_large_pool[i] = core_large[i];
                wall_mid_total += wall_mid[i];
                wall_wide_total += wall_wide[i];
                frames_total += frames[i];
                core_mid_total += core_mid[i];
                core_large_total += core_large[i];
            }
            // the classes draw their own word, the room's
            // size the ceiling's own flood counted
            const int n = room.ceil_n;
            if (n < kRoomSmallMax) {
                // a small room: the frames and the chairs,
                // each its own share of the room's size
                if (roll100(w.rng) < n)
                    stand_frame(room, frames_pool,
                                frames_total);
                if (roll100(w.rng) < n)
                    stand_chair(room, kChairSmallSecond);
            } else if (n < kRoomLargeMin) {
                // a middle room: one wall piece, a frame
                // four rolls in ten, a core box the room's
                // own size shares
                stand_piece(room, wall_mid_pool,
                            wall_mid_total);
                if (roll100(w.rng) < kRoomFrameShare)
                    stand_frame(room, frames_pool,
                                frames_total);
                if (roll100(w.rng) < n)
                    stand_core(room, core_mid_pool,
                               core_mid_total);
            } else {
                // a large room: two wall pieces, a core box
                // and a frame, then the room's own size
                // shares of a second frame, a second core
                // box and a chair
                stand_piece(room, wall_wide_pool,
                            wall_wide_total);
                stand_piece(room, wall_wide_pool,
                            wall_wide_total);
                stand_core(room, core_large_pool,
                           core_large_total);
                stand_frame(room, frames_pool, frames_total);
                if (roll100(w.rng) < n)
                    stand_frame(room, frames_pool,
                                frames_total);
                if (roll100(w.rng) < n)
                    stand_core(room, core_large_pool,
                               core_large_total);
                if (roll100(w.rng) < n)
                    stand_chair(room, kChairLargeSecond);
            }
        }
    }
    const size_t loot_stood = standing.size();
    // The kinds the file counts out stand their own counts,
    // on the grounds their kinds ask for - the tables and
    // their kin - the map's own word final, a table that
    // lands bringing its chairs along.
    std::vector<int> exact_stood(kinds.size(), 0);
    for (size_t i = 0; i < kinds.size(); ++i) {
        if (exact_kind[i] == 0) continue;
        int rounds = kinds[i].count * 8 + 64;
        while (exact_stood[i] < kinds[i].count &&
               rounds-- > 0) {
            StandingContainer s;
            if (place_kind(i, s)) {
                standing.push_back(s);
                ++exact_stood[i];
                if (static_cast<int>(i) == table_kind)
                    bring_chairs(standing.back());
            }
        }
    }
    // The scenery the file leaves uncounted stands on top of
    // the loot, the share its weights name of it - the tufts -
    // each on the grounds its own kind asks for.
    if (scene_total > 0 && all_total > 0) {
        const int scene_count = static_cast<int>(
          static_cast<size_t>(loot_stood) *
          static_cast<size_t>(scene_total) /
          static_cast<size_t>(all_total));
        int placed_scene = 0;
        int scene_rounds = scene_count * 8 + 64;
        std::uniform_int_distribution<int> scene_pick(
          0, scene_total - 1);
        while (placed_scene < scene_count && scene_rounds-- > 0) {
            int roll = scene_pick(w.rng);
            size_t chosen = kinds.size();
            for (size_t i = 0; i < kinds.size(); ++i)
                if (scene_kind[i] != 0) {
                    roll -= kinds[i].weight;
                    if (roll < 0) {
                        chosen = i;
                        break;
                    }
                }
            StandingContainer s;
            if (chosen < kinds.size() && place_kind(chosen, s)) {
                standing.push_back(s);
                ++placed_scene;
                if (static_cast<int>(chosen) == table_kind)
                    bring_chairs(standing.back());
                continue;
            }
            // the drawn kind may find no cell of its own: the
            // other scenery takes the turn
            for (size_t i = 0; i < kinds.size(); ++i) {
                if (scene_kind[i] == 0 || i == chosen) continue;
                if (place_kind(i, s)) {
                    standing.push_back(s);
                    ++placed_scene;
                    if (static_cast<int>(i) == table_kind)
                        bring_chairs(standing.back());
                    break;
                }
            }
        }
    }
    // The boxes also stand on the map itself: every cell a
    // box lends is built as a real block by the server's
    // own nobody, the word the sentry pillars speak -
    // walked on, shot at, dug out and blasted apart like
    // any wall, and hidden by the clients that draw the
    // model in their place (GameMap::SetHidden). The cells
    // are the ones the client walks its own copy of the
    // player against (ContainerFootprint.h, the one
    // arithmetic both sides share).
    // The debug crate: one box at the map's centre, on the
    // surface, holding every weapon at its top tier and every
    // item of the mode. A kind named "Debug Crate" is never
    // drawn by the random placement (weight 0); this is the only
    // one that stands. If the centre itself is taken or unfit,
    // the nearest free cell around it takes the box.
    for (size_t i = 0; i < kinds.size(); ++i) {
        if (kinds[i].name != "Debug Crate") continue;
        bool stood = false;
        for (int ring = 0; ring <= 3 && !stood; ++ring)
            for (int dx = -ring; dx <= ring && !stood; ++dx)
                for (int dy = -ring; dy <= ring && !stood; ++dy) {
                    if (std::max(std::abs(dx), std::abs(dy)) != ring) continue;
                    const int x = 256 + dx, y = 256 + dy;
                    const uint64_t col = w.phys_map.column(x, y);
                    int z = -1;
                    for (int b = 1; b <= 61; ++b)
                        if ((col >> b) & 1ull) {
                            z = b;
                            break;
                        }
                    if (z < 1) continue;
                    StandingContainer s;
                    if (!place_at(i, x, y, z, true, s)) continue;
                    standing.push_back(s);
                    stood = true;
                    h.say("stalkah: Debug Crate standing at " +
                          std::to_string(x) + ", " + std::to_string(y) +
                          " z " + std::to_string(z));
                }
        if (!stood)
            h.say("stalkah: Debug Crate found no cell near the map's centre");
    }
    box_cells.assign(standing.size(), {});
    {
        std::vector<Cell> built;
        bool colour_said = false;
        for (size_t i = 0; i < standing.size(); ++i) {
            const StandingContainer& s = standing[i];
            const ContainerKind& k = kinds[s.kind];
