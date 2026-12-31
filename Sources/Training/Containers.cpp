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
            // A decoration lends the map no cells: nothing
            // stands on a tuft, nothing ever collides with
            // one. Neither does a collision = false kind: a
            // fallen body lies where it fell, walked over
            // and shot through.
            if (k.decoration || !k.collide) continue;
            if (k.vox_x < 1 || k.vox_y < 1 || k.vox_z < 1)
                continue;
            const training::ContainerFootprint f =
                standing_footprint(k, s.x, s.y, s.z, s.face);
            for (int cx = f.x0; cx <= f.x1; ++cx)
                for (int cy = f.y0; cy <= f.y1; ++cy)
                    for (int cz = f.z_top;
                         cz < static_cast<int>(s.z); ++cz) {
                        if (cz >= SolidMap::SIZE_Z - 2) continue;
                        if (!colour_said) {
                            colour_said = true;
                            w.turret_colour_said(
                              kPropBlockColour);
                        }
                        // The block's own health rides its
                        // colour's high byte, the word every
                        // bullet writes down: the kind's hits
                        // buy the first block that many rifle
                        // rounds before it gives and the box
                        // falls whole.
                        const uint32_t health =
                          k.hits > 0 ? prop_block_health(k.hits)
                                     : 0x7Fu;
                        if (w.map.build_point(
                              cx, cy, cz,
                              (health << 24) | kPropBlockColour, true)) {
                            built.push_back(
                              Cell{cx, cy, cz});
                            box_cells[i].push_back(
                              Cell{cx, cy, cz});
                            w.turret_block_built(cx, cy, cz);
                        }
                    }
        }
        w.touched(built, true);
    }
    // The second milestone's loot table: every shelf the kind carries
    // fills when the world opens, drawn from the pools. A weapon
    // shelf draws from the hands' table - the spade, the armory's
    // own guns, the bigger backpacks - and a case draws the pocket
    // goods. A
    // world re-opened refills its boxes, and the pockets restart
    // empty with them, the starting backpack on every back.
    {
        // The weapon shelves draw categories by weight. At the defaults
        // the total is ten, with the same 3/5/2 shares as the old repeated
        // pool: three spades, five armory draws and two backpacks. Class
        // guns stay at zero until the file gives them a weight. A gun or
        // bag still gets its tier from a fair die within the container's
        // cap; the bag's first tier is excepted when higher tiers exist.
        enum ShelfKind {
            kShelfSpade, kShelfRifle, kShelfSMG, kShelfShotgun,
            kShelfBackpack, kShelfArmory
        };
        const std::vector<std::pair<ShelfKind, int>> weaponPool{
            {kShelfSpade, loot_weights.spade},
            {kShelfRifle, loot_weights.rifle},
            {kShelfSMG, loot_weights.smg},
            {kShelfShotgun, loot_weights.shotgun},
            {kShelfArmory, loot_weights.armory},
            {kShelfBackpack, loot_weights.backpack}};

        // Equipment uses the same weighted draw. Armor entries carry their
        // own marker so their tier and durability still come from fair dice.
        // The default order keeps the old eleven equal draws: nine plain
        // goods, then helmet and vest. Rockets and silencers start at zero;
        // the launcher's own five rockets remain a separate guaranteed drop.
        struct EquipmentDraw {
            uint8_t item;
            bool armor;
            bool helmet;
        };
        const std::vector<std::pair<EquipmentDraw, int>> equipmentPool{
            {{proto::kLootBandage, false, false}, loot_weights.bandage},
            {{proto::kLootMedkit, false, false}, loot_weights.medkit},
            {{proto::kLootLightAmmo, false, false}, loot_weights.light_ammo},
            {{proto::kLootHeavyAmmo, false, false}, loot_weights.heavy_ammo},
            {{proto::kLootShotgunAmmo, false, false}, loot_weights.shotgun_ammo},
            {{proto::kLootGrenade, false, false}, loot_weights.grenade},
            {{proto::kLootSmokeGrenade, false, false}, loot_weights.smoke_grenade},
            {{proto::kLootMine, false, false}, loot_weights.mine},
            {{proto::kLootC4, false, false}, loot_weights.c4},
            {{proto::kLootRocketAmmo, false, false}, loot_weights.rocket_ammo},
            {{proto::kLootSilencer, false, false}, loot_weights.silencer},
            {{proto::kLootHelmetBase, true, true}, loot_weights.helmet},
            {{proto::kLootVestBase, true, false}, loot_weights.vest}};
        // Stackable goods keep their own counts: light ammo thirty-two,
        // heavy fifteen, shells nine; bandages can grow to four and bombs
        // to two on a shelf, with the same one-in-five rolls as before.
        // The tuning rides ahead of the first fill: the host reads the file
        // before the server thread stands. Headless tests with no file keep
        // these defaults.
        // The armory's draws remain one per eligible weapon/tier couple.
        // Each couple has its own weight, one by default, so the old uniform
        // draw is preserved until the file names a different value.
        static const std::vector<uint8_t> armoryDraws = [] {
            std::vector<uint8_t> draws;
            for (int w = 0; w < training::armory::kWeaponCount; ++w)
                for (int t = 1; t <= proto::kLootTierMax; ++t)
                    if (training::armory::DrawnAt(w, t))
                        draws.push_back(proto::loot_armory_code(
                          static_cast<uint8_t>(w),
                          static_cast<uint8_t>(t)));
            return draws;
        }();
        const auto armoryWeight = [this](uint8_t code) {
            const std::string key = armory_weight_key(code);
            for (const auto& item : loot_weights.armory_items)
                if (item.first == key) return item.second;
            return 1;
        };
        holds.assign(standing.size(), {});
        corpse_ids.assign(standing.size(), 0);
        corpse_players.assign(standing.size(), 255);
        next_corpse_id = 1;
        // A breakable's hits stand with its shelves: the file's
        // count per kind, zero for the boxes nobody breaks.
        hits_left.assign(standing.size(), 0);
        for (size_t i = 0; i < standing.size(); ++i)
            hits_left[i] = static_cast<uint8_t>(
              kinds[standing[i].kind].hits);
        for (size_t i = 0; i < standing.size(); ++i) {
            const ContainerKind& k = kinds[standing[i].kind];
            // Each kind caps every tiered draw from its own shelves.
            // The distributions keep their old bounds at the default
            // cap of five, and an armory entry with no eligible tier
            // simply leaves this kind's draw table.
            const int maxTier = std::max(1, std::min(k.max_tier,
              static_cast<int>(proto::kLootTierMax)));
            std::uniform_int_distribution<int> gun_tier(1, maxTier);
            std::uniform_int_distribution<int> bag_tier(
                std::min(2, maxTier), maxTier);
            std::uniform_int_distribution<int> armor_tier(1, maxTier);
            std::vector<std::pair<uint8_t, int>> kindArmoryDraws;
            for (const uint8_t code : armoryDraws)
                if (proto::loot_armory_code_tier(code) <= maxTier)
                    kindArmoryDraws.push_back({code, armoryWeight(code)});
            // Scraps are independent of the weapon/equipment shelf draws and
            // also work on the Debug Crate. Zero/zero leaves no stack.
            if (k.scrap_max > 0) {
                const int amount = std::uniform_int_distribution<int>(
                    k.scrap_min, k.scrap_max)(w.rng);
                if (amount > 0)
                    holds[i].push_back({proto::kLootScraps,
                                        static_cast<uint32_t>(amount)});
            }
            if (k.name == "Debug Crate") {
                // Every armory weapon at the top tier its table
                // allows at or below the cap, the three class guns
                // at the cap, and every item of the mode, the stacks
                // at their caps. An armory weapon with no eligible
                // tier stays out.
                for (int wp = 0; wp < training::armory::kWeaponCount; ++wp) {
                    int top = 0;
                    for (int tier = 1; tier <= maxTier; ++tier)
                        if (training::armory::DrawnAt(wp, tier)) top = tier;
                    if (top == 0) continue;
                    const uint8_t id = proto::loot_armory_id(
                        static_cast<uint8_t>(wp), static_cast<uint8_t>(top));
                    holds[i].push_back({id, gun_clip(id)});
                }
                for (uint8_t kind = 0; kind < 3; ++kind) {
                    const uint8_t id = proto::loot_gun_id(
                        kind, static_cast<uint8_t>(maxTier));
                    holds[i].push_back({id, gun_clip(id)});
                }
                holds[i].push_back({proto::kLootSpade, 1});
                for (uint8_t tier = 1; tier <= maxTier; ++tier)
                    holds[i].push_back({proto::loot_backpack_id(tier), 1});
                for (uint8_t tier = 1; tier <= maxTier; ++tier) {
                    const uint8_t wear = static_cast<uint8_t>(
                        proto::loot_armor_durability(tier));
                    holds[i].push_back({proto::loot_vest_id(tier), wear});
                    holds[i].push_back({proto::loot_helmet_id(tier), wear});
                }
                holds[i].push_back({proto::kLootBandage,
                                    proto::loot_stack_max(proto::kLootBandage)});
                holds[i].push_back({proto::kLootMedkit, 1});
                holds[i].push_back({proto::kLootLightAmmo,
                                    proto::loot_stack_max(proto::kLootLightAmmo)});
                holds[i].push_back({proto::kLootHeavyAmmo,
                                    proto::loot_stack_max(proto::kLootHeavyAmmo)});
                holds[i].push_back({proto::kLootShotgunAmmo,
                                    proto::loot_stack_max(proto::kLootShotgunAmmo)});
                holds[i].push_back({proto::kLootGrenade,
                                    proto::loot_stack_max(proto::kLootGrenade)});
                holds[i].push_back({proto::kLootSmokeGrenade,
                                    proto::loot_stack_max(proto::kLootSmokeGrenade)});
                holds[i].push_back({proto::kLootMine,
                                    proto::loot_stack_max(proto::kLootMine)});
                holds[i].push_back({proto::kLootC4,
                                    proto::loot_stack_max(proto::kLootC4)});
                holds[i].push_back({proto::kLootRocketAmmo,
                                    proto::loot_stack_max(proto::kLootRocketAmmo)});
                // One silencer for each compatible weapon.
                for (int s = 0; s < 6; ++s)
                    holds[i].push_back({proto::kLootSilencer, 1});
                continue;
            }
            for (int s = 0; s < k.weapon_slots; ++s) {
                const int weaponDraw = weighted_pick(weaponPool, w.rng);
                // A pool whose weights are all zero leaves this shelf empty.
                if (weaponDraw < 0) continue;
                uint8_t id = proto::kLootSpade;
                switch (weaponPool[weaponDraw].first) {
                case kShelfRifle:
                    id = proto::loot_gun_id(0, gun_tier(w.rng));
                    break;
                case kShelfSMG:
                    id = proto::loot_gun_id(1, gun_tier(w.rng));
                    break;
                case kShelfShotgun:
                    id = proto::loot_gun_id(2, gun_tier(w.rng));
                    break;
                case kShelfArmory:
                    if (!kindArmoryDraws.empty()) {
                        const int armoryDraw =
                            weighted_pick(kindArmoryDraws, w.rng);
                        // The category can be enabled while every one of
                        // its eligible couples is disabled: draw nothing.
                        if (armoryDraw < 0) continue;
                        const uint8_t code =
                            kindArmoryDraws[armoryDraw].first;
                        id = proto::loot_armory_id(
                          proto::loot_armory_code_index(code),
                          proto::loot_armory_code_tier(code));
                    } else {
                        // No couple is eligible at this container's cap:
                        // keep the old class-rifle fallback.
                        id = proto::loot_gun_id(0, gun_tier(w.rng));
                    }
                    break;
                case kShelfBackpack:
                    id = proto::loot_backpack_id(bag_tier(w.rng));
                    break;
                }
                // A gun drawn from the shelf starts loaded: the
                // magazine its kind and tier carry rides the copy
                // as its count.
                holds[i].push_back({id, proto::loot_is_gun(id)
                                           ? gun_clip(id)
                                           : static_cast<uint8_t>(1)});
            }
            for (int s = 0; s < k.equipment_slots; ++s) {
                // Armor joins the goods draws, its tier from a
                // fair die, as with guns and bags. A fresh copy
                // carries the durability of its tier, the hits it
                // will take in the body's place.
                const int equipmentDraw =
                    weighted_pick(equipmentPool, w.rng);
                if (equipmentDraw < 0) continue;
                const EquipmentDraw& draw =
                    equipmentPool[equipmentDraw].first;
                uint8_t drawn;
                uint8_t count = 1;
                if (draw.armor) {
                    const int tier = armor_tier(w.rng);
                    drawn = draw.helmet
                                ? proto::loot_helmet_id(tier)
                                : proto::loot_vest_id(tier);
                    count = static_cast<uint8_t>(
                        proto::loot_armor_durability(tier));
                } else {
                    drawn = draw.item;
                    if (drawn == proto::kLootLightAmmo ||
                        drawn == proto::kLootHeavyAmmo ||
                        drawn == proto::kLootShotgunAmmo)
                        count = static_cast<uint8_t>(craft_output_count(drawn));
                    else if (drawn == proto::kLootGrenade ||
                             drawn == proto::kLootSmokeGrenade ||
                             drawn == proto::kLootMine ||
                             drawn == proto::kLootC4) {
                        // one the bomb, one more a fifth of
                        // the time
                        if (std::uniform_int_distribution<int>(1, 5)(
                              w.rng) == 1)
                            ++count;
                    }
                    else if (drawn == proto::kLootBandage) {
                        while (count < proto::loot_stack_max(drawn) &&
                               std::uniform_int_distribution<int>(1, 5)(
                                   w.rng) == 1)
                            ++count;
                    }
                }
                holds[i].push_back({drawn, count});
            }
            // The launcher's own rounds: a box that holds
            // the RPG carries its rockets, five slots of
            // one apiece, in addition to any random rocket draws the
            // weights may enable.
            bool launcher = false;
            for (const proto::LootItem& held : holds[i])
                if (proto::loot_is_armory(held.id) &&
                    training::armory::kWeapons[
                      proto::loot_armory_index(held.id)].rocket) {
                    launcher = true;
                    break;
                }
            if (launcher)
                for (int s = 0; s < 5; ++s)
                    holds[i].push_back({proto::kLootRocketAmmo,
                                        1});
        }
    }
    pockets.assign(kSlots, {});
    tiers.assign(kSlots, 1);
    worn_gun.assign(kSlots, 0);
    worn_spade.assign(kSlots, 0);
    worn_helmet.assign(kSlots, {});
    worn_vest.assign(kSlots, {});
    scraps.assign(kSlots, 0);
    actions.assign(kSlots, {});
    // The note names the breakable too: a file that leaves
    // the props no hits at all says so here, loud and plain.
    int breakable = 0;
    for (int left : hits_left)
        if (left > 0) ++breakable;
    h.note("stalkah: " + std::to_string(rooms_floored) +
           " rooms, " + std::to_string(pieces_stood) +
           " wall pieces, " + std::to_string(slots_stood) +
           " room slots, " + std::to_string(frames_stood) +
           " frames, " + std::to_string(loot_out) +
           " of " + std::to_string(want_outside) +
           " outside, " + std::to_string(loot_under) +
           " of " + std::to_string(underground) +
           " under ground, " + std::to_string(breakable) +
           " breakable standing");
    // The same book said aloud, for the eye that tests the
    // props without the log's own page.
    int unsized = 0;
    for (const StandingContainer& st : standing)
        if (kinds[st.kind].vox_x < 1 ||
            kinds[st.kind].vox_y < 1 ||
            kinds[st.kind].vox_z < 1)
            ++unsized;
    h.say("stalkah: " + std::to_string(breakable) +
          " breakable standing, " +
          std::to_string(unsized) + " unsized");
    // The rooms' own book said aloud: what the map's floors
    // carried, one line the eye that walks them reads.
    h.say("stalkah: " + std::to_string(rooms_floored) +
          " rooms, " + std::to_string(pieces_stood) +
          " wall pieces, " + std::to_string(slots_stood) +
          " room slots, " + std::to_string(frames_stood) +
          " frames, " + std::to_string(loot_under) +
          " under ground");
    // Each breakable kind's own numbers, said aloud one line
    // apiece: the hits and the shot cut it was given, and the
    // voxels its own model reported - what the server stands
    // is said where the eye that tests it reads.
    for (const ContainerKind& k : kinds)
        if (k.hits > 0)
            h.say("stalkah: " + k.name + " " +
                  std::to_string(k.hits) + " hits, shot " +
                  std::to_string(static_cast<int>(k.shot + 0.5F)) +
                  ", vox " + std::to_string(k.vox_x) + "x" +
                  std::to_string(k.vox_y) + "x" +
                  std::to_string(k.vox_z));
    // The counted kinds say their own counts aloud, what
    // stood of what the file asked - the eye that walks
    // the floors reads them where the props stand.
    for (size_t i = 0; i < kinds.size(); ++i)
        if (exact_kind[i] != 0)
            h.say("stalkah: " + kinds[i].name + " " +
                  std::to_string(exact_stood[i]) + " of " +
                  std::to_string(kinds[i].count) + " standing");
    resend_next = 0.0;
}

bool Containers::place_kind(size_t kind_index, StandingContainer& out) {
    // The grounds the kind asks for, in random order when it asks
    // for both: a crate takes the open sky and a covered floor
    // with no preference between them.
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
                           StandingContainer& out, int deep) {
    const ContainerKind& kind = kinds[kind_index];
    std::uniform_int_distribution<int> anywhere(2, 509);
    for (int attempt = 0; attempt < kPlaceAttempts; ++attempt) {
        const int x = anywhere(w.rng);
        const int y = anywhere(w.rng);
        // the starting zone's ground: no container is placed in it
        if (std::abs(x - training::kZtalkahSpawnX) <= kSpawnClear &&
            std::abs(y - training::kZtalkahSpawnY) <= kSpawnClear)
            continue;
        // no two containers share a cell, or lean on one another's:
        // wide kinds own cells a step off their own. A decoration
        // owns no cell and leans on none: its own kind crowds to
        // the neighbours' blocks - only the very cell another
        // tuft holds is refused - and its step from the boxes
        // kept.
        bool close = false;
        for (const StandingContainer& s : standing) {
            const int step = kind.decoration &&
                               kinds[s.kind].decoration
                                 ? 0
                                 : 2;
            if (std::abs(static_cast<int>(s.x) - x) <= step &&
                std::abs(static_cast<int>(s.y) - y) <= step) {
                close = true;
                break;
            }
        }
        if (close) continue;
        const uint64_t col = w.phys_map.column(x, y);
        if (!col) continue;
        // The map's own measure: z 0 the sky, 63 the bottom, a bit
        // set where the voxel is solid. Outside stands on the
        // column's top; inside asks for a cover with four blocks of
        // air beneath it and a floor under those - any such room
        // the column carries, chosen by lot among them - and stands
        // on the room's floor.
        int z = -1;
        if (ground == kStandInside) {
            // A floor with at least four blocks of air over it and
            // a cover somewhere above the air: the cabinet asks for
            // no ceiling at any particular height, only that the
            // room have its four and a roof. One column may carry
            // a room per storey, and the box takes its pick among
            // them: every floor of the building has a say, not the
            // top one alone.
            int floors[64];
            int room_count = 0;
            // A kind that names a plane keeps to the floors
            // above it: the engine counts z downward, the
            // sky 0, so a floor above 40 sits at a z under
            // 40 - and a floor under a plane, the kind's own
            // or the pass's own word, sits at a z over it.
            for (int f = 6; f <= 61; ++f)
                if (((col >> f) & 1ull) != 0ull &&
                    ((col >> (f - 4)) & 0xFull) == 0ull &&
                    (col & ((1ull << (f - 5)) - 1ull)) != 0ull &&
                    (kind.above <= 0 || f < kind.above) &&
                    (kind.below <= 0 || f > kind.below) &&
                    (deep <= 0 || f > deep))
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
        // The open sky's own floor may break the plane the
        // kind named: the outside stands on the surface
        // alone.
        if (kind.above > 0 && z >= kind.above) continue;
        // And the ground's underside answers the same word
        // the other way: a floor below the plane sits at a
        // z over it.
        if (kind.below > 0 && z <= kind.below) continue;
        // The decoration's own ground rule: it stands on the
        // map's own grass - an olive the eye reads green, its
        // red and green near level and both clearly over its
        // blue. A gray keeps its channels level and a dirt's
        // red runs far ahead, and neither answers.
        if (kind.decoration) {
            const uint32_t tint = w.map.color(x, y, z);
            const int cr = (tint >> 16) & 0xFF, cg = (tint >> 8) & 0xFF,
                      cb = tint & 0xFF;
            const int lo = cr < cg ? cr : cg;
            if (!(lo - cb > kGrassBlueGap &&
                  cr - cg <= kGrassRedDrift &&
                  cg - cr <= kGrassRedDrift))
                continue;
        }
        // The kind's neighbour rule. The body's cells run from the
        // ground plane's own cell (z - 1) up the height the model
        // stands - the same arithmetic the footprint makes, and a
        // kind with no model keeps the two cells it always asked -
        // and a wall around is a column that fills them: furniture
        // asks for one at its back, solid for the body's own
        // height, and a crate asks for none within two blocks.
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
            // The model's back is its +y side (the MetalCabinet's
            // own: its door looks down the model's -y), so the
            // quarter turn that places the back against wall
            // direction d is three counts behind it: +y comes to
            // face d.
            face = static_cast<uint8_t>(
                (walls[std::uniform_int_distribution<int>(
                     0, wall_count - 1)(w.rng)] +
                 3) %
                4);
            // The flush box reaches from the wall's face into the
            // room as far as its depth: every cell its footprint
            // owns must carry air the body's own height, or the
            // model stands its front or its side into another
            // wall.
            const training::ContainerFootprint reach =
              standing_footprint(kind, x, y, z, face);
            bool wedged = false;
            for (int bx = reach.x0; bx <= reach.x1 && !wedged; ++bx)
                for (int by = reach.y0; by <= reach.y1; ++by) {
                    const uint64_t reach_col =
                      w.phys_map.column(bx, by);
                    for (int b = z - 1; b >= body_top; --b)
                        if (fills_cell(reach_col, b)) {
                            wedged = true;
                            break;
                        }
                    if (wedged) break;
                }
            if (wedged) continue;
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
        // A decoration stands at no wall a face would name: its
        // quarter turn is drawn by lot - each sprite faces
        // one of the four ways.
        if (kind.decoration)
            face = static_cast<uint8_t>(
              std::uniform_int_distribution<int>(0, 3)(w.rng));
        out.kind = static_cast<uint8_t>(kind_index);
        out.x = static_cast<uint16_t>(x);
        out.y = static_cast<uint16_t>(y);
        out.z = static_cast<uint8_t>(z);
        out.face = face;
        return true;
    }
    return false;
}

// One kind at one named cell - a room's own floor cell - the
// same word place_one gives a drawn cell: the neighbour
// rules, the boxes already standing, the plane the kind
// named. The loose pass waives the crate's own shyness of
// walls, for the small rooms that wall every cell in.
bool Containers::place_at(size_t kind_index, int x, int y,
                          int z, bool loose,
                          StandingContainer& out,
                          int wall_dir) {
    const ContainerKind& kind = kinds[kind_index];
    if (z < 1) return false;
    // The plane the kind named: the engine counts z
    // downward, so a floor above it sits at a z under it.
    if (kind.above > 0 && z >= kind.above) return false;
    // The plane the other way: a floor below it sits at a z
    // over it.
    if (kind.below > 0 && z <= kind.below) return false;
    // No two containers share a cell, or lean on one
    // another's: wide kinds own cells a step off their own.
    for (const StandingContainer& s : standing)
        if (std::abs(static_cast<int>(s.x) - x) <= 2 &&
            std::abs(static_cast<int>(s.y) - y) <= 2)
            return false;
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
            if (wall_dir >= 0 && d != wall_dir)
                continue;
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
        if (wall_count == 0) return false;
        // The model's back is its +y side, so the quarter
        // turn that places the back against wall direction
        // d is three counts behind it.
        face = static_cast<uint8_t>(
            (walls[std::uniform_int_distribution<int>(
                 0, wall_count - 1)(w.rng)] +
             3) % 4);
        // The flush box reaches from the wall's face into
        // the room as far as its depth: every cell its
        // footprint owns must carry air the body's own
        // height, or the model stands its front or its
        // side into another wall.
        const training::ContainerFootprint reach =
            standing_footprint(kind, x, y, z, face);
        bool wedged = false;
        for (int bx = reach.x0; bx <= reach.x1 && !wedged;
             ++bx)
            for (int by = reach.y0; by <= reach.y1; ++by) {
                const uint64_t reach_col =
                    w.phys_map.column(bx, by);
                for (int b = z - 1; b >= body_top; --b)
                    if (fills_cell(reach_col, b)) {
                        wedged = true;
                        break;
                    }
                if (wedged) break;
            }
        if (wedged) return false;
    } else if (kind.place == kPlaceCrate && !loose) {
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
        if (walled) return false;
    } else if (kind.place == kPlaceCrate) {
        // The loose pass waives the wall-shy reach, never
        // the ground itself: the cells the body owns carry
        // the body's own height in air, that a small room's
        // crate may lean against its wall without standing
        // half into it.
        bool wedged = false;
        for (int bx = body.x0; bx <= body.x1 && !wedged; ++bx)
            for (int by = body.y0; by <= body.y1; ++by) {
                const uint64_t body_col =
                  w.phys_map.column(bx, by);
                for (int b = z - 1; b >= body_top; --b)
                    if (fills_cell(body_col, b)) {
                        wedged = true;
                        break;
                    }
                if (wedged) break;
            }
        if (wedged) return false;
    }
    out.kind = static_cast<uint8_t>(kind_index);
    out.x = static_cast<uint16_t>(x);
    out.y = static_cast<uint16_t>(y);
    out.z = static_cast<uint8_t>(z);
    out.face = face;
    return true;
}

void Containers::mark_settle() {
    settle_pending = true;
}

void Containers::begin_say_batch() {
    ++say_batch;
}

void Containers::end_say_batch() {
    if (say_batch > 0) --say_batch;
    if (say_batch != 0) return;
    if (!say_pending && !contents_pending) return;
    // A dig that takes a tuft a tick cannot afford a whole standing
    // set per tick: the batched changes ride at most four packets a
    // second, and the five-second resend is the backstop that sends
    // whatever still waits.
    if (w.world_time < next_change_say) return;
    next_change_say = w.world_time + 0.25;
    if (say_pending) say();
    if (contents_pending) say_contents();
}

void Containers::say() {
    if (kinds.empty()) return;
    // Inside a batch the change is only noted; the batch's end sends.
    if (say_batch > 0) { say_pending = true; return; }
    say_pending = false;
    proto::ContainerState word;
    for (const ContainerKind& k : kinds) {
        // The wire speaks tenths of a block for the cell cap,
        // and the byte's own world ends at twenty-five and a
        // half blocks - taller than any map's furniture stands.
        int cap = static_cast<int>(k.hitbox * 10.0F + 0.5F);
        if (cap > 255) cap = 255;
        // The wire speaks tenths of a model voxel for the
        // sink, and the byte's own world ends at
        // twenty-five and a half voxels - deeper than any
        // body hangs above its grid's feet.
        int drop = static_cast<int>(k.sink * 10.0F + 0.5F);
        if (drop > 255) drop = 255;
        // The wire speaks whole model voxels for the shot
        // box, and the byte's own world ends at two hundred
        // and fifty-five - deeper than any furniture stands.
        int depth = static_cast<int>(k.shot + 0.5F);
        if (depth > 255) depth = 255;
        word.models.push_back({k.name, k.model, k.scale,
                               static_cast<uint8_t>(cap),
                               static_cast<uint8_t>(k.hits),
                               static_cast<uint8_t>(k.decoration ? 1
                                                                 : 0),
                               static_cast<uint8_t>(
                                 k.place == kPlaceFurniture ? 1 : 0),
                               static_cast<uint8_t>(
                                 !k.decoration && k.collide ? 1 : 0),
                                 static_cast<uint8_t>(drop),
                                 static_cast<uint8_t>(depth)});
    }
    for (const StandingContainer& s : standing)
        word.standing.push_back({s.kind, s.x, s.y, s.z, s.face});
    ByteWriter bw;
    proto::write_containers(bw, word);
    proto::CorpseBindingsState bindings;
    for (size_t i = 0; i < standing.size() && i < corpse_ids.size(); ++i)
        if (corpse_ids[i] != 0)
            bindings.bindings.push_back({static_cast<uint16_t>(i), corpse_ids[i],
                                         corpse_players[i]});
    ByteWriter body_word;
    proto::write_corpse_bindings(body_word, bindings);
    for (auto& o : w.players)
        if (o && o->peer && !o->loading && o->playing()) {
            w.send(*o, bw);
            if (o->ext_ztalkah >= 2) w.send(*o, body_word);
        }
}

bool Containers::remove_empty_bodies() {
    bool removed = false;
    for (int box = static_cast<int>(standing.size()) - 1; box >= 0; --box) {
        if (!is_body(box) || box >= static_cast<int>(holds.size()) ||
            !holds[box].empty())
            continue;
        erase_container(box);
        removed = true;
    }
    return removed;
}

void Containers::erase_container(int box) {
    if (box < 0 || box >= static_cast<int>(standing.size())) return;
    standing.erase(standing.begin() + box);
    if (box < static_cast<int>(holds.size()))
        holds.erase(holds.begin() + box);
    if (box < static_cast<int>(hits_left.size()))
        hits_left.erase(hits_left.begin() + box);
    if (box < static_cast<int>(box_cells.size()))
        box_cells.erase(box_cells.begin() + box);
    if (box < static_cast<int>(corpse_ids.size()))
        corpse_ids.erase(corpse_ids.begin() + box);
    if (box < static_cast<int>(corpse_players.size()))
        corpse_players.erase(corpse_players.begin() + box);
}

void Containers::say_contents() {
    const bool bodies_removed = remove_empty_bodies();
    // Inside a batch the change is only noted; the batch's end sends.
    if (say_batch > 0) {
        if (bodies_removed) say_pending = true;
        contents_pending = true;
        return;
    }
    contents_pending = false;
    if (bodies_removed) say();
    proto::ContentsState word;
    for (size_t i = 0; i < holds.size() && i < standing.size(); ++i)
        if (!holds[i].empty())
            word.held.push_back({static_cast<uint16_t>(i), holds[i]});
    ByteWriter bw;
    proto::write_contents(bw, word);
    ByteWriter silenced;
    proto::write_container_silenced_flags(silenced, word);
    ByteWriter charms;
    proto::write_container_charm_flags(charms, word);
    for (auto& o : w.players)
        if (o && o->peer && !o->loading && o->playing()) {
            w.send(*o, bw);
            w.send(*o, silenced);
            w.send(*o, charms);
        }
}

void Containers::say_inventory(int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size())) return;
    auto& p = w.players[player];
    if (!p || !p->peer || p->loading || !p->playing()) return;
    // The worn copy's magazine rides the packet: the inventory
    // reports the rounds each gun keeps, and its reserve what the
    // ammo stacks still hold.
    sync_worn_clip(player);
    sync_worn_reserve(player);
    proto::InventoryState word;
    word.tier = tiers[player];
    word.items = pockets[player];
    // The armor the body wears rides the packet behind the pockets,
    // each copy with the durability it still stands.
    word.helmet = worn_helmet[player];
    word.vest = worn_vest[player];
    // The looted spade the hands wear rides last: no pocket keeps
    // one, so the flag is what the client's tool gate reads.
    word.spade = worn_spade[player] != 0 ? 1 : 0;
    ByteWriter bw;
    proto::write_inventory(bw, word);
    w.send(*p, bw);
    ByteWriter silenced;
    proto::write_silenced_flags(silenced, pockets[player]);
    w.send(*p, silenced);
    ByteWriter charms;
    proto::write_charm_flags(charms, pockets[player]);
    w.send(*p, charms);
    proto::ScrapState scrapWord;
    scrapWord.scraps = player < static_cast<int>(scraps.size())
                           ? scraps[player]
                           : 0;
    for (size_t item = 1; item < scrap_values.size() &&
                           item < proto::kLootScraps;
         ++item) {
        ScrapValue value = scrap_values[item];
        // The wire carries the effective craft table: a tier the armory no
        // longer draws keeps its recycle value but disappears from crafting.
        if (!scrap_craftable_tier(static_cast<uint8_t>(item))) value.craft = 0;
        if (value.craft == 0 && value.recycle == 0) continue;
        scrapWord.values.push_back({static_cast<uint8_t>(item), value.craft,
                                    value.recycle});
    }
    ByteWriter scrapPacket;
    proto::write_scrap_state(scrapPacket, scrapWord);
    w.send(*p, scrapPacket);
}

void Containers::sync_worn_clip(int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return;
    if (!w.players[player]) return;
    Player& p = *w.players[player];
    // The gun the body wears is the one whose pocket copy gets the
    // live magazine (a held trigger included), whatever the cases
    // carry: worn_gun names it, not the pockets' order.
    const uint8_t gun_id = worn_gun_id(player);
    if (gun_id != 0)
        for (proto::LootItem& held : pockets[player])
            if (held.id == gun_id) {
                const int clip = p.gun.get_ammo(w.world_time);
                held.count = static_cast<uint8_t>(
                    std::max(0, std::min(255, clip)));
                break;
            }
}

// The gun the body actually wears: worn_gun when a hand holds one,
// the first gun kept in the pockets otherwise (the window's weapon
// slot reads the same order).
uint8_t Containers::worn_gun_id(int player) const {
    if (player >= 0 && player < static_cast<int>(worn_gun.size()) &&
        worn_gun[player] != 0)
        return worn_gun[player];
    if (player >= 0 && player < static_cast<int>(pockets.size()))
        for (const proto::LootItem& held : pockets[player])
            if (proto::loot_is_gun(held.id))
                return held.id;
    return 0;
}

int Containers::stack_rounds(int player, uint8_t ammo) const {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return 0;
    int rounds = 0;
    for (const proto::LootItem& held : pockets[player])
        if (held.id == ammo)
            rounds += static_cast<int>(held.count);
    return std::min(rounds, 255);
}

void Containers::sync_worn_reserve(int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return;
    if (!w.players[player]) return;
    Player& p = *w.players[player];
    // The worn gun's reserve is the sum of the stacks of its own ammo
    // kind, and the hands are told when the gun still says otherwise.
    // The worn gun is worn_gun's own word, not the pockets' order: a
    // second gun looted later is worn yet rides behind the first.
    const uint8_t gun_id = worn_gun_id(player);
    if (gun_id != 0) {
        const int reserve =
            stack_rounds(player, proto::loot_gun_ammo(gun_id));
        if (p.gun.stock != reserve) {
            p.gun.stock = reserve;
            w.send_gun_state(p);
        }
    }
}

void Containers::spend_ammo(int player, int rounds) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return;
    if (!w.players[player] || rounds <= 0) return;
    // The worn gun's own kind of rounds comes off the stacks, the
    // first stack to the last; an emptied stack is gone for good.
    const uint8_t gun_id = worn_gun_id(player);
    if (gun_id == 0) return;
    const uint8_t ammo = proto::loot_gun_ammo(gun_id);
    auto& pk = pockets[player];
    for (size_t k = 0; k < pk.size() && rounds > 0; ++k) {
        if (pk[k].id != ammo) continue;
        const int take = std::min<int>(rounds,
                                       static_cast<int>(pk[k].count));
        pk[k].count = static_cast<uint8_t>(pk[k].count - take);
        rounds -= take;
        if (pk[k].count == 0) {
            pk.erase(pk.begin() + k);
            --k;
        }
    }
    // The worn clip rides the packet's gun copy, and the reserve
    // is read off the stacks again: the sums stay what the
    // pockets say.
    say_inventory(player);
}

bool Containers::spend_grenade(int player, uint8_t item) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    // One grenade of the kind leaves the stacks, the first stack
    // to the last; an emptied stack is gone for good. The pockets
    // are the whole reserve, so the word follows the spend at once.
    auto& pk = pockets[player];
    for (size_t k = 0; k < pk.size(); ++k) {
        if (pk[k].id != item) continue;
        if (pk[k].count > 1) {
            pk[k].count = static_cast<uint8_t>(pk[k].count - 1);
        } else {
            pk.erase(pk.begin() + static_cast<long>(k));
        }
        say_inventory(player);
        return true;
    }
    return false;
}

int Containers::absorb(int player, int amount, int zone) {
    if (amount <= 0) return amount;
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return amount;
    if (!w.players[player]) return amount;
    // Armor absorption: a vest covers the body's zones, melee
    // swings among them, a helmet the head's. One copy of each is
    // worn and none is kept spare, so the worn copy is the one that
    // stands in the body's place; what its durability cannot absorb
    // reaches the body, and a worn-out copy leaves the body bare.
    const bool want_vest = zone == kTorso || zone == kMelee;
    const bool want_helmet = zone == kHead;
    if (!want_vest && !want_helmet) return amount;
    std::vector<proto::LootItem>& worn =
        want_helmet ? worn_helmet : worn_vest;
    if (player >= static_cast<int>(worn.size())) return amount;
    if (worn[player].id == 0) return amount;
    const uint8_t tier = proto::loot_tier(worn[player].id);
    // The share the tier absorbs, rounded to the nearest
    // tenth: half at tier 1, nine tenths at tier 5.
    const int share =
        (amount * (4 + static_cast<int>(tier)) + 5) / 10;
    const int stood = std::min<int>(share, worn[player].count);
    if (stood <= 0) return amount;
    worn[player].count =
        static_cast<uint8_t>(worn[player].count - stood);
    if (worn[player].count == 0)
        worn[player] = proto::LootItem{};
    say_inventory(player);
    return amount - stood;
}

bool Containers::holds_gun(int player) const {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    for (const proto::LootItem& held : pockets[player])
        if (proto::loot_is_gun(held.id)) return true;
    return false;
}

bool Containers::holds_spade(int player) const {
    if (player < 0 || player >= static_cast<int>(worn_spade.size()))
        return false;
    return worn_spade[player] != 0;
}

bool Containers::holds_bombs(int player) const {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    for (const proto::LootItem& held : pockets[player])
        if (held.id == proto::kLootGrenade ||
            held.id == proto::kLootSmokeGrenade ||
            held.id == proto::kLootMine ||
            held.id == proto::kLootC4)
            return true;
    return false;
}

bool Containers::on_chat(Host& h, int player, const std::string& text) {
    // /loot <box> <item>: sent by both the pie menu tile and the loot
    // window, and a hand that types it works the same. The window's
    // buttons add their verbs on top: " put" hands a thing to a box,
    // " recycle" turns a pocket stack into scraps, " scrap" empties a
    // box into the purse, " craft" buys a consumable, " upgrade" replaces a
    // carried gun or equipment copy by its next tier, and " use" empties a
    // case. Anything else is not this feature's command.
    if (text.rfind("/loot", 0) != 0) return false;
    const char* args = text.c_str() + 5;
    if (std::strcmp(args, " cancel") == 0) {
        cancel_action(player);
        return true;
    }
    // Every other loot verb waits its turn. In particular, repeating a craft,
    // use, upgrade or recycle command can never finish or replace the action
    // already running on the server.
    if (action_active(player)) {
        if (w.players[player]) {
            w.system_chat("Action in progress; use /loot cancel or right click.",
                          w.players[player]->id);
            say_action(player);
        }
        return true;
    }
    char* end = nullptr;
    // The pocket and shelf verbs name the slot a copy sits in - two
    // of a kind are two copies, each its own - so the numbers
    // carried are slots, not ids.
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

    if (std::strncmp(args, " recycle ", 9) == 0) {
        const long slot = std::strtol(args + 9, &end, 10);
        const long item = std::strtol(end, &end, 10);
        const long count = std::strtol(end, nullptr, 10);
        if (slot >= 0 && slot < 256 && item > 0 &&
            item < proto::kLootScraps && count >= 0 && count < 256)
            recycle(player, static_cast<int>(slot),
                    static_cast<uint8_t>(item), static_cast<uint32_t>(count));
        return true;
    }
    if (std::strncmp(args, " scrap ", 7) == 0) {
        const long box = std::strtol(args + 7, nullptr, 10);
        if (box >= 0 && box < static_cast<long>(standing.size()))
            scrap_all(player, static_cast<int>(box));
        return true;
    }
    if (std::strncmp(args, " craft ", 7) == 0) {
        const long item = std::strtol(args + 7, nullptr, 10);
        if (item > 0 && item < proto::kLootScraps)
            craft(player, static_cast<uint8_t>(item));
        return true;
    }
    if (std::strncmp(args, " upgrade ", 9) == 0) {
        const long slot = std::strtol(args + 9, &end, 10);
        const long item = std::strtol(end, &end, 10);
        const long count = std::strtol(end, &end, 10);
        const long silenced = std::strtol(end, &end, 10);
        const long charm = std::strtol(end, &end, 10);
        const long new_item = std::strtol(end, nullptr, 10);
        const bool equipment_slot = slot == kUpgradeBackpack ||
                                    slot == kUpgradeVest ||
                                    slot == kUpgradeHelmet;
        if (((slot >= 0 && slot < 256) || equipment_slot) && item > 0 &&
            item < proto::kLootScraps && count >= 0 && count < 256 &&
            silenced >= 0 && silenced <= 1 && charm >= 0 && charm <= 6 &&
            new_item > 0 && new_item < proto::kLootScraps)
            upgrade(player, static_cast<int>(slot),
                    static_cast<uint8_t>(item), static_cast<uint32_t>(count),
                    silenced != 0, static_cast<uint8_t>(charm),
                    static_cast<uint8_t>(new_item));
        return true;
    }
    if (std::strncmp(args, " unmount ", 9) == 0) {
        const long slot = std::strtol(args + 9, nullptr, 10);
        if (slot >= 0 && slot < 256)
            unmount(player, static_cast<int>(slot));
        return true;
    }
    if (std::strncmp(args, " mount ", 7) == 0) {
        const long slot = std::strtol(args + 7, nullptr, 10);
        if (slot >= 0 && slot < 256)
            mount(player, static_cast<int>(slot));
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
    if (std::strncmp(args, " unwear ", 8) == 0) {
        // The armor slots' own verb: the worn copy comes off and
        // lands on the named box's shelves. The word names the
        // piece, for the slots are two and the wire carries no
        // slot numbers for armor.
        const long box = std::strtol(args + 8, &end, 10);
        const bool helmet = std::strcmp(end, " helmet") == 0;
        const bool vest = std::strcmp(end, " vest") == 0;
        if (box >= 0 && box < static_cast<long>(standing.size()) &&
            (helmet || vest))
            unwear(player, static_cast<int>(box), helmet);
        return true;
    }
    const long box = std::strtol(args, &end, 10);
    const long slot = std::strtol(end, nullptr, 10);
    // A malformed command is consumed all the same: it never runs
    // down the chat as a shout, and the take simply finds nothing
    // to take.
    if (box >= 0 && box < static_cast<long>(standing.size()) && slot >= 0 &&
        slot < 256)
        take(player, static_cast<int>(box), static_cast<int>(slot));
    return true;
}

void Containers::on_join(Host&, int player) {
    // The slot's new occupant starts bare, like a risen body.
    reset_player(player);
}

void Containers::on_death(int player, const Vec3& pos) {
    if (player < 0 || player >= static_cast<int>(pockets.size()) ||
        body_kind < 0 || !w.players[player])
        return;
    // The worn gun lives in the pockets; store its current magazine before
    // Server::kill resets the server-side gun.
    sync_worn_clip(player);
    std::vector<proto::LootItem> items = pockets[player];
    // Tier 1 is the bare respawn kit, not a looted backpack.
    if (tiers[player] > 1)
        items.push_back({proto::loot_backpack_id(tiers[player]), 1, 0});
    if (worn_spade[player])
        items.push_back({proto::kLootSpade, 1, 0});
    if (worn_helmet[player].id != 0) items.push_back(worn_helmet[player]);
    if (worn_vest[player].id != 0) items.push_back(worn_vest[player]);
    if (player < static_cast<int>(scraps.size()) && scraps[player] != 0)
        items.push_back({proto::kLootScraps, scraps[player], 0});

    int x = static_cast<int>(std::floor(pos.x));
    int y = static_cast<int>(std::floor(pos.y));
    x = std::max(0, std::min(VoxelMap::SX - 1, x));
    y = std::max(0, std::min(VoxelMap::SY - 1, y));
    int z = static_cast<int>(std::floor(pos.z + 1.0F));
    z = std::max(0, std::min(VoxelMap::SZ - 1, z));
    while (z < VoxelMap::SZ - 1 && !w.map.solid(x, y, z)) ++z;

    StandingContainer body;
    body.kind = static_cast<uint8_t>(body_kind);
    body.x = static_cast<uint16_t>(x);
    body.y = static_cast<uint16_t>(y);
    body.z = static_cast<uint8_t>(z);
    body.face = 0;
    standing.push_back(body);
    holds.push_back(std::move(items));
    hits_left.push_back(0);
    box_cells.push_back({});
    corpse_ids.push_back(next_corpse_id++);
    corpse_players.push_back(static_cast<uint8_t>(player));
    if (next_corpse_id == 0) next_corpse_id = 1;
    say();
    say_contents();
}

void Containers::reset_player(int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size())) return;
    if (action_slot(player)) {
        const uint32_t serial = actions[player].serial + 1;
        actions[player] = TimedAction{};
        actions[player].serial = serial;
        say_action(player);
    }
    // on_death has already captured the dead player's loot in a body
    // container. The respawn itself starts with empty pockets, the first
    // backpack tier, bare hands and no armor or scraps.
    pockets[player].clear();
    tiers[player] = 1;
    worn_gun[player] = 0;
    worn_spade[player] = 0;
    // The body wears no armor either.
    worn_helmet[player] = {};
    worn_vest[player] = {};
    if (player < static_cast<int>(scraps.size())) scraps[player] = 0;
    say_inventory(player);
}

bool Containers::take(int player, int box, int index) {
    if (box < 0 || box >= static_cast<int>(holds.size())) return false;
    return take_from(holds[box], player, box, index);
}

bool Containers::take_from(std::vector<proto::LootItem>& box_items,
                           int player, int box, int index) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    if (index < 0 || index >= static_cast<int>(box_items.size()))
        return false;
    // The shelf slot names the copy: two of a kind stand on two
    // slots, each its own.
    auto it = box_items.begin() + index;
    const uint8_t item = it->id;
    if (item == 0) return false;
    if (item == proto::kLootScraps) {
        const uint32_t amount = it->count;
        box_items.erase(it);
        add_scraps(player, amount);
        if (box >= 0) say_contents();
        say_inventory(player);
        return true;
    }
    // The item's category says what taking does: a spade is worn,
    // a gun is worn and the old one goes back, a backpack is
    // consumed as the tier it carries, a case item fills a pocket.
    if (item == proto::kLootSpade) {
        // One pair of hands wears one spade: a box's spare lends
        // nothing to a hand that already holds one, and the message
        // says so rather than letting one hand hoard spades.
        if (worn_spade[player]) {
            w.system_chat("The hands already hold a spade.", p.id);
            return false;
        }
        box_items.erase(it);
        // The spade is the hands' own upgrade, worn at once and
        // kept nowhere: no pocket holds it, no box takes it back,
        // and only death returns the bare fists.
        worn_spade[player] = 1;
        // A looted spade is worn at once, broadcast to everyone:
        // the hands were bare until the box gave them this, and
        // the client draws what the server carries.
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
        // A body wears one gun and the backpack tier says how many
        // it carries, the worn one counted; the cases keep their own
        // count, and a spare gun takes none.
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
            // The gun leaves the shelf before the pockets keep it:
            // a push may reallocate the shelf's memory, and an
            // iterator the box no longer keeps is no place to
            // erase from.
            // The magazine the shelf loaded the copy with rides it
            // into the pockets: a spare keeps its own.
            proto::LootItem entry = *it;
            entry.flags = proto::loot_with_charm(entry.flags, random_charm());
            box_items.erase(it);
            pockets[player].push_back(entry);
            // The message says the spare found room, for the
            // shelves alone may leave the reading unclear.
            w.system_chat("The backpack carries the spare gun.",
                          p.id);
            if (box >= 0) say_contents();
            say_inventory(player);
            return true;
        }
        proto::LootItem entry = *it;
        entry.flags = proto::loot_with_charm(entry.flags, random_charm());
        box_items.erase(it);
        pockets[player].push_back(entry);
        worn_gun[player] = item;
        // The body wears the gun it looted, and the gun it fires
        // is the one the box gave: broadcast to everyone.
        const int type =
            static_cast<int>(proto::loot_gun_kind(item));
        w.set_weapon(p, type);
        // The loot rung: five above the store's, the tier the shelf
        // drew for the gun. The magazine is the copy's own, the
        // rounds the shelf loaded it with; the reserve is what the
        // ammo stacks of the gun's own kind hold, the pockets'
        // rounds the reloads draw from. An armory weapon stands on
        // its own table instead: its row, and the ChangeWeapon
        // word's fourth byte says which.
        p.gun.armory = proto::loot_is_armory(item)
                            ? proto::loot_armory_index(item)
                            : -1;
        p.gun.tier =
            proto::loot_is_armory(item)
                ? proto::loot_tier(item)
                : training::tiers::loot_rung(proto::loot_tier(item));
        p.gun.reset();
        p.gun.silenced = (entry.flags & proto::kLootFlagSilenced) != 0;
        p.gun.charm = proto::loot_charm(entry.flags);
        p.gun.ammo =
            std::min<int>(std::max(0, static_cast<int>(entry.count)),
                     p.gun.spec().clip);
        p.gun.stock = stack_rounds(player, proto::loot_gun_ammo(item));
        {
            ByteWriter change;
            change.write_u8(
                static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
            change.write_u8(static_cast<uint8_t>(p.id));
            change.write_u8(static_cast<uint8_t>(type));
            change.write_u8(
                p.gun.armory >= 0
                    ? proto::loot_armory_code(
                          static_cast<uint8_t>(p.gun.armory),
                          static_cast<uint8_t>(p.gun.tier))
                    : static_cast<uint8_t>(255));
            change.write_u8(p.gun.silenced ? 1 : 0);
            change.write_u8(p.gun.charm);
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
        // The hand that held its trigger through the loot keeps
        // its word: the gun the box gave answers the held fire.
        if (p.tool == kToolWeapon)
            p.gun.set_shoot(p.primary, w.world_time);
    } else if (proto::loot_is_backpack(item)) {
        // A backpack is worn the moment it is looted, and the item
        // is the tier it carries: the pockets widen, and nothing
        // lies in a slot. A smaller bag than the one worn changes
        // nothing.
        const uint8_t item_tier = proto::loot_tier(item);
        if (tiers[player] >= item_tier) {
            w.system_chat("The backpack worn already carries as much.",
                          p.id);
            return false;
        }
        tiers[player] = item_tier;
        box_items.erase(it);
    } else if (proto::loot_is_armor(item)) {
        // Armor is worn, never pocketed: one helmet and one vest,
        // no copy kept spare, any tier welcome - a fresh vest of a
        // lower tier can be worth more than a worn one of a higher.
        // The copy taken swaps with the one worn, the old copy
        // landing on the box's shelves with the durability it
        // still stands.
        std::vector<proto::LootItem>& worn =
            proto::loot_is_helmet(item) ? worn_helmet : worn_vest;
        if (player >= static_cast<int>(worn.size()))
            return false;
        const proto::LootItem entry = *it;
        box_items.erase(it);
        if (worn[player].id != 0)
            box_items.push_back(worn[player]);
        worn[player] = entry;
    } else if (proto::loot_is_equipment(item)) {
        // Stackable goods lie in stacks of their kind, as many as
        // the pockets keep: the stack pours into every stack of
        // its kind, each taking the room it has, and a fresh stack
        // stands in a free case for what is left. A thing that
        // does not pile (the medkit, a case of its own) takes a
        // case each; the pockets the backpack has say how many
        // cases fit.
        const uint32_t cap = proto::loot_stack_max(item);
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
                // A free case takes a fresh stack, capped at what
                // a stack carries; the rest stays on the shelf for
                // a later take.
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
    if (box >= 0) say_contents();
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
    // A gun kept in the pockets leaves either the weapon slot -
    // when it is the one the body wears, the first gun in the
    // pockets - or the case that carried it, and only the first
    // changes the hands. The magazine the hands kept is stored
    // into the copy that leaves: each gun its own.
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
    // The hands hold what the loot keeps: a gun first, a looted
    // spade when no gun is kept, bare fists when neither is. The
    // next gun in the pockets is worn at once when the worn one
    // leaves, whatever tool the hands hold, for the body wears the
    // first gun in the pockets: its own magazine with it - the
    // rounds its copy kept, the clip's capacity the ceiling - and
    // the reserve the ammo stacks hold, for the pouch rides the
    // body, not the gun.
    uint8_t next_gun = 0;
    int next_clip = 0;
    uint8_t next_flags = 0;
    for (const proto::LootItem& held : pk) {
        if (proto::loot_is_gun(held.id) && next_gun == 0) {
            next_gun = held.id;
            next_clip = held.count;
            next_flags = held.flags;
        }
    }
    if (worn_leaves && next_gun != 0) {
        worn_gun[player] = next_gun;
        const int type =
            static_cast<int>(proto::loot_gun_kind(next_gun));
        w.set_weapon(p, type);
        p.gun.armory = proto::loot_is_armory(next_gun)
                            ? proto::loot_armory_index(next_gun)
                            : -1;
        p.gun.tier =
            proto::loot_is_armory(next_gun)
                ? proto::loot_tier(next_gun)
                : training::tiers::loot_rung(proto::loot_tier(next_gun));
        p.gun.silenced = (next_flags & proto::kLootFlagSilenced) != 0;
        p.gun.charm = proto::loot_charm(next_flags);
        p.gun.ammo = std::min<int>(std::max(0, next_clip),
                                   p.gun.spec().clip);
        p.gun.stock =
            stack_rounds(player, proto::loot_gun_ammo(next_gun));
        ByteWriter change;
        change.write_u8(
            static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
        change.write_u8(static_cast<uint8_t>(p.id));
        change.write_u8(static_cast<uint8_t>(type));
        change.write_u8(
            p.gun.armory >= 0
                ? proto::loot_armory_code(
                      static_cast<uint8_t>(p.gun.armory),
                      static_cast<uint8_t>(p.gun.tier))
                : static_cast<uint8_t>(255));
        change.write_u8(p.gun.silenced ? 1 : 0);
        change.write_u8(p.gun.charm);
        w.broadcast(change, true);
        w.send_gun_state(p);
    }
    const bool was_the_tool =
      worn_leaves && p.tool == kToolWeapon;
    if (was_the_tool) {
        const int tool =
          next_gun ? kToolWeapon
                   : (worn_spade[player] ? kToolSpade : kToolFists);
        if (p.tool == kToolWeapon) p.gun.set_shoot(false, w.world_time);
        p.tool = tool;
        ByteWriter word;
        word.write_u8(static_cast<uint8_t>(PacketId::SetTool));
        word.write_u8(static_cast<uint8_t>(p.id));
        word.write_u8(static_cast<uint8_t>(tool));
        w.broadcast(word, true);
    }
    // A next gun keeps the hands' own word: the trigger a hand
    // held through the exchange stays the new gun's own.
    if (p.tool == kToolWeapon)
        p.gun.set_shoot(p.primary, w.world_time);
    return true;
}

bool Containers::mount(int player, int index) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    auto& pk = pockets[player];
    if (index < 0 || index >= static_cast<int>(pk.size()))
        return false;
    proto::LootItem& gun = pk[index];
    if (!proto::loot_is_armory(gun.id)) {
        w.system_chat("Only an armory weapon can take a silencer.", p.id);
        return false;
    }
    if ((gun.flags & proto::kLootFlagSilenced) != 0) {
        w.system_chat("That weapon already has a silencer.", p.id);
        return false;
    }
    const int armory = proto::loot_armory_index(gun.id);
    if (!training::armory::Silencer(armory).compatible) {
        w.system_chat("That weapon cannot take a silencer.", p.id);
        return false;
    }
    int silencer = -1;
    for (size_t k = 0; k < pk.size(); ++k)
        if (pk[k].id == proto::kLootSilencer && pk[k].count > 0) {
            silencer = static_cast<int>(k);
            break;
        }
    if (silencer < 0) {
        w.system_chat("No silencer in the backpack.", p.id);
        return false;
    }
    const uint8_t item = gun.id;
    bool worn = false;
    for (size_t k = 0; k < pk.size(); ++k)
        if (proto::loot_is_gun(pk[k].id)) {
            worn = static_cast<int>(k) == index;
            break;
        }
    gun.flags = static_cast<uint8_t>(gun.flags | proto::kLootFlagSilenced);
    if (pk[silencer].count > 1)
        --pk[silencer].count;
    else
        pk.erase(pk.begin() + silencer);
    if (worn) {
        p.gun.silenced = true;
        const int type = static_cast<int>(proto::loot_gun_kind(item));
        ByteWriter change;
        change.write_u8(static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
        change.write_u8(static_cast<uint8_t>(p.id));
        change.write_u8(static_cast<uint8_t>(type));
        change.write_u8(
            p.gun.armory >= 0
                ? proto::loot_armory_code(
                      static_cast<uint8_t>(p.gun.armory),
                      static_cast<uint8_t>(p.gun.tier))
                : static_cast<uint8_t>(255));
        change.write_u8(1);
        change.write_u8(p.gun.charm);
        w.broadcast(change, true);
    }
    say_inventory(player);
    w.system_chat("Silencer mounted.", p.id);
    return true;
}

bool Containers::unmount(int player, int index) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    auto& pk = pockets[player];
    if (index < 0 || index >= static_cast<int>(pk.size()))
        return false;
    const uint8_t item = pk[index].id;
    if (!proto::loot_is_armory(item)) {
        w.system_chat("Only an armory weapon can carry a silencer.", p.id);
        return false;
    }
    if ((pk[index].flags & proto::kLootFlagSilenced) == 0) {
        w.system_chat("That weapon has no silencer.", p.id);
        return false;
    }

    // The server owns the capacity check too: a forged or stale click can
    // never delete the silencer when the pockets cannot take it back. Fill
    // an existing stack first when the item's cap allows it, otherwise a
    // free equipment case is required. (The silencer's current cap is one.)
    const uint32_t cap = proto::loot_stack_max(proto::kLootSilencer);
    int cases = 0;
    int stackRoom = 0;
    for (const proto::LootItem& held : pk) {
        if (proto::loot_is_equipment(held.id)) ++cases;
        if (held.id == proto::kLootSilencer && held.count < cap)
            stackRoom += static_cast<int>(cap - held.count);
    }
    if (stackRoom <= 0 &&
        cases >= static_cast<int>(proto::loot_item_slots(tiers[player]))) {
        w.system_chat("No room in the backpack for the silencer.", p.id);
        return false;
    }

    bool worn = false;
    for (size_t k = 0; k < pk.size(); ++k)
        if (proto::loot_is_gun(pk[k].id)) {
            worn = static_cast<int>(k) == index;
            break;
        }
    // Clear only the silencer bit: the cosmetic charm and any later
    // instance flags stay on this very gun. No reference survives a push.
    pk[index].flags = static_cast<uint8_t>(
        pk[index].flags & ~proto::kLootFlagSilenced);
    bool stored = false;
    if (stackRoom > 0) {
        for (proto::LootItem& held : pk) {
            if (held.id != proto::kLootSilencer || held.count >= cap)
                continue;
            ++held.count;
            stored = true;
            break;
        }
    }
    if (!stored)
        pk.push_back({proto::kLootSilencer, 1});

    if (worn) {
        p.gun.silenced = false;
        const int type = static_cast<int>(proto::loot_gun_kind(item));
        ByteWriter change;
        change.write_u8(static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
        change.write_u8(static_cast<uint8_t>(p.id));
        change.write_u8(static_cast<uint8_t>(type));
        change.write_u8(
            p.gun.armory >= 0
                ? proto::loot_armory_code(
                      static_cast<uint8_t>(p.gun.armory),
                      static_cast<uint8_t>(p.gun.tier))
                : static_cast<uint8_t>(255));
        change.write_u8(0);
        change.write_u8(p.gun.charm);
        w.broadcast(change, true);
    }
    say_inventory(player);
    w.system_chat("Silencer unmounted.", p.id);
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
    // The magazine the hands kept is stored into the copy that
    // stands down, so a swap stores its own rounds and takes the
    // next one's.
    sync_worn_clip(player);
    // The gun is moved first among the pockets' guns - the window's
    // weapon slot reads the first one - wherever the pockets kept
    // it, and the body wears it: broadcast to everyone, the
    // exchange's way. The pocket slot names the copy: two of a
    // kind are two guns, each its own.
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
    w.set_weapon(p, type);
    // The worn copy's own table when it is an armory weapon, the
    // loot rung otherwise, and its own magazine: the rounds its
    // pocket kept, the clip's capacity the ceiling. The reserve is
    // the ammo stacks of the gun's own kind, the pockets' rounds
    // the reloads draw from.
    p.gun.armory = proto::loot_is_armory(item)
                        ? proto::loot_armory_index(item)
                        : -1;
    p.gun.tier =
        proto::loot_is_armory(item)
            ? proto::loot_tier(item)
            : training::tiers::loot_rung(proto::loot_tier(item));
    p.gun.silenced = (gun.flags & proto::kLootFlagSilenced) != 0;
    p.gun.charm = proto::loot_charm(gun.flags);
    p.gun.ammo =
        std::min<int>(std::max(0, static_cast<int>(gun.count)),
                 p.gun.spec().clip);
    p.gun.stock = stack_rounds(player, proto::loot_gun_ammo(item));
    {
        ByteWriter change;
        change.write_u8(
            static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
        change.write_u8(static_cast<uint8_t>(p.id));
        change.write_u8(static_cast<uint8_t>(type));
        change.write_u8(
            p.gun.armory >= 0
                ? proto::loot_armory_code(
                      static_cast<uint8_t>(p.gun.armory),
                      static_cast<uint8_t>(p.gun.tier))
                : static_cast<uint8_t>(255));
        change.write_u8(p.gun.silenced ? 1 : 0);
        change.write_u8(p.gun.charm);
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
    // The hand that held its trigger through the exchange
    // keeps its word: the gun now worn answers the held fire.
    if (p.tool == kToolWeapon)
        p.gun.set_shoot(p.primary, w.world_time);
    say_inventory(player);
    return true;
}

bool Containers::unwear(int player, int box, bool helmet) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    if (box < 0 || box >= static_cast<int>(standing.size()))
        return false;
    // The worn copy comes off whole, its durability riding it, and
    // lands on the box's shelves: what a hand hands back always
    // finds its place, however full they are.
    std::vector<proto::LootItem>& worn =
        helmet ? worn_helmet : worn_vest;
    if (player >= static_cast<int>(worn.size())) return false;
    if (worn[player].id == 0) return false;
    holds[box].push_back(worn[player]);
    worn[player] = proto::LootItem{};
    say_contents();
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
    // nothing to cycle. The worn one stands first among them, and
    // the hand takes the second spare when three ride the pockets,
    // the first when only two do: the spares keep their own order,
    // each turn hands the worn one back a place, and every gun
    // takes its turn in the hands.
    std::vector<int> guns;
    for (size_t k = 0; k < pockets[player].size(); ++k)
        if (proto::loot_is_gun(pockets[player][k].id))
            guns.push_back(static_cast<int>(k));
    if (guns.size() < 2) return false;
    wear(player, guns[guns.size() >= 3 ? 2 : 1]);
    return true;
}

void Containers::add_scraps(int player, uint32_t amount) {
    if (player < 0 || player >= static_cast<int>(scraps.size())) return;
    const uint64_t total = static_cast<uint64_t>(scraps[player]) + amount;
    scraps[player] = static_cast<uint32_t>(
        std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));
}

uint32_t Containers::scrap_stack_value(uint8_t item, uint32_t count) const {
    if (item == proto::kLootScraps) return count;
    if (item == 0 || item >= scrap_values.size()) return 0;
    const uint32_t unit = scrap_values[item].recycle;
    if (unit == 0) return 0;
    // A gun's count is its magazine and an armor's count its durability:
    // both are one item. Plain stackable goods are worth their unit value
    // times the whole stack, which is what the recycle button removes.
    const uint64_t multiplier =
        proto::loot_is_gun(item) || proto::loot_is_armor(item) ||
                proto::loot_is_backpack(item) || item == proto::kLootSpade
            ? 1
            : count;
    const uint64_t total = static_cast<uint64_t>(unit) * multiplier;
    return static_cast<uint32_t>(
        std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));
}

bool Containers::can_craft(int player, uint8_t item) const {
    if (player < 0 || player >= static_cast<int>(pockets.size()) ||
        item == 0 || item >= proto::kLootScraps ||
        !scrap_craftable_tier(item) || item >= scrap_values.size() ||
        scrap_values[item].craft == 0)
        return false;
    // Direct crafting creates consumables only. Guns, backpacks and armor
    // are available exclusively through their sourced next-tier upgrade.
    if (!proto::loot_is_equipment(item) || proto::loot_is_armor(item))
        return false;
    const uint32_t cap = proto::loot_stack_max(item);
    const uint32_t amount = craft_output_count(item);
    uint64_t available = 0;
    int cases = 0;
    for (const proto::LootItem& held : pockets[player]) {
        if (proto::loot_is_equipment(held.id)) ++cases;
        if (cap > 1 && held.id == item && held.count < cap)
            available += cap - held.count;
    }
    // One free case is sufficient because every direct craft is no larger
    // than one stack; existing partial stacks contribute their free room.
    if (cases < static_cast<int>(proto::loot_item_slots(tiers[player])))
        available += cap;
    return available >= amount;
}

bool Containers::craft(int player, uint8_t item) {
    if (!action_slot(player)) return false;
    if (!craft_impl(player, item, true)) {
        cancel_action(player);
        return false;
    }
    const double seconds =
        std::max(1.0, static_cast<double>(scrap_values[item].craft) / 200.0);
    if (!begin_action(player, 1, item, seconds)) return false;
    say_action(player);
    return true;
}

bool Containers::craft_impl(int player, uint8_t item, bool validate_only) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    if (!can_craft(player, item)) {
        w.system_chat("No room for that crafted item.", p.id);
        return false;
    }
    const uint32_t cost = scrap_values[item].craft;
    if (player >= static_cast<int>(scraps.size()) || scraps[player] < cost) {
        w.system_chat("Not enough scraps.", p.id);
        return false;
    }
    if (validate_only) return true;
    const uint32_t amount = craft_output_count(item);
    std::vector<proto::LootItem> output(
        1, proto::LootItem{item, static_cast<uint8_t>(amount), 0});
    // Deduct before take_from so its inventory answer already carries the
    // new purse. Any unexpected rejection rolls the charge back.
    scraps[player] -= cost;
    if (!take_from(output, player, -1, 0)) {
        scraps[player] += cost;
        say_inventory(player);
        return false;
    }
    w.system_chat("Crafted item. Spent " + std::to_string(cost) + " scraps.",
                  p.id);
    return true;
}

bool Containers::upgrade(int player, int index, uint8_t item, uint32_t count,
                         bool silenced, uint8_t charm, uint8_t new_item) {
    if (!action_slot(player)) return false;
    if (!upgrade_impl(player, index, item, count, silenced, charm, new_item,
                      true)) {
        cancel_action(player);
        return false;
    }
    const double seconds =
        std::max(1.0, static_cast<double>(scrap_values[new_item].craft) / 200.0);
    if (!begin_action(player, 2, new_item, seconds)) return false;
    TimedAction& action = actions[player];
    action.index = index;
    action.item = item;
    action.count = count;
    action.silenced = silenced;
    action.charm = charm;
    action.new_item = new_item;
    say_action(player);
    return true;
}

bool Containers::upgrade_impl(int player, int index, uint8_t item, uint32_t count,
                              bool silenced, uint8_t charm, uint8_t new_item,
                              bool validate_only) {
    if (player < 0 || player >= static_cast<int>(pockets.size()) ||
        index >= static_cast<int>(pockets[player].size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;

    if (index == kUpgradeBackpack || index == kUpgradeVest ||
        index == kUpgradeHelmet) {
        const bool backpack = index == kUpgradeBackpack;
        const bool category =
            backpack ? proto::loot_is_backpack(item)
                     : (index == kUpgradeVest ? proto::loot_is_vest(item)
                                              : proto::loot_is_helmet(item));
        std::vector<proto::LootItem>& worn =
            index == kUpgradeHelmet ? worn_helmet : worn_vest;
        if (!category || (!backpack && player >= static_cast<int>(worn.size())))
            return false;
        const proto::LootItem held =
            backpack
                ? proto::LootItem{proto::loot_backpack_id(tiers[player]), 1, 0}
                : worn[player];
        if (held.id != item || held.count != count ||
            ((held.flags & proto::kLootFlagSilenced) != 0) != silenced ||
            proto::loot_charm(held.flags) != charm) {
            w.system_chat("Equipment changed; please try again.", p.id);
            return false;
        }
        const uint8_t target = proto::loot_next_equipment_id(item);
        if (target == 0 || target != new_item ||
            !scrap_craftable_tier(new_item) || new_item >= scrap_values.size() ||
            scrap_values[new_item].craft == 0) {
            w.system_chat("This equipment cannot be upgraded further.", p.id);
            return false;
        }
        const uint32_t cost = scrap_values[new_item].craft;
        if (player >= static_cast<int>(scraps.size()) || scraps[player] < cost) {
            w.system_chat("Not enough scraps.", p.id);
            return false;
        }
        if (validate_only) return true;
        scraps[player] -= cost;
        if (backpack) {
            tiers[player] = proto::loot_tier(new_item);
        } else {
            const uint32_t durability = std::min<uint32_t>(
                held.count,
                static_cast<uint32_t>(proto::loot_armor_durability(
                    proto::loot_tier(new_item))));
            worn[player] = proto::LootItem{new_item, durability, held.flags};
        }
        say_inventory(player);
        w.system_chat("Upgraded equipment. Spent " + std::to_string(cost) +
                          " scraps.",
                      p.id);
        return true;
    }
    if (index < 0) return false;

    auto& pk = pockets[player];
    int worn_at = -1;
    for (size_t k = 0; k < pk.size(); ++k)
        if (proto::loot_is_gun(pk[k].id)) {
            worn_at = static_cast<int>(k);
            break;
        }
    const bool worn = worn_at == index;
    const proto::LootItem held = pk[index];
    // The tile names one exact copy. A stale click must never consume a gun
    // that moved, reloaded, gained a silencer or changed charm meanwhile.
    if (!proto::loot_is_gun(item) || held.id != item || held.count != count ||
        ((held.flags & proto::kLootFlagSilenced) != 0) != silenced ||
        proto::loot_charm(held.flags) != charm) {
        w.system_chat("Weapon changed; please try again.", p.id);
        return false;
    }
    if (new_item == 0 || proto::loot_next_gun_id(item) != new_item ||
        !scrap_craftable_tier(new_item) || new_item >= scrap_values.size() ||
        scrap_values[new_item].craft == 0) {
        w.system_chat("This weapon cannot be upgraded further.", p.id);
        return false;
    }
    const uint32_t cost = scrap_values[new_item].craft;
    if (player >= static_cast<int>(scraps.size()) || scraps[player] < cost) {
        w.system_chat("Not enough scraps.", p.id);
        return false;
    }

    if (validate_only) return true;
    // A worn gun's live magazine is newer than its last inventory packet;
    // a spare keeps the count its own pocket copy carries. Both are capped
    // by the target tier's clip, and the instance flags ride the same slot.
    const int current_rounds =
        worn ? p.gun.get_ammo(w.world_time) : static_cast<int>(held.count);
    const int rounds = std::min(std::max(0, current_rounds),
                                static_cast<int>(gun_clip(new_item)));
    scraps[player] -= cost;
    pk[index] = proto::LootItem{new_item, static_cast<uint8_t>(rounds),
                                held.flags};

    if (worn) {
        // Replace the worn weapon in place: unlike wear(), no pocket reorder
        // and no tool switch. The current trigger state follows the new gun.
        worn_gun[player] = new_item;
        const int type = static_cast<int>(proto::loot_gun_kind(new_item));
        w.set_weapon(p, type);
        p.gun.armory = proto::loot_is_armory(new_item)
                           ? proto::loot_armory_index(new_item)
                           : -1;
        p.gun.tier =
            proto::loot_is_armory(new_item)
                ? proto::loot_tier(new_item)
                : training::tiers::loot_rung(proto::loot_tier(new_item));
        p.gun.silenced = silenced;
        p.gun.charm = charm;
        p.gun.ammo = std::min(rounds, p.gun.spec().clip);
        p.gun.stock = stack_rounds(player, proto::loot_gun_ammo(new_item));
        {
            ByteWriter change;
            change.write_u8(
                static_cast<uint8_t>(proto::PacketId::ChangeWeapon));
            change.write_u8(static_cast<uint8_t>(p.id));
            change.write_u8(static_cast<uint8_t>(type));
            change.write_u8(
                p.gun.armory >= 0
                    ? proto::loot_armory_code(
                          static_cast<uint8_t>(p.gun.armory),
                          static_cast<uint8_t>(p.gun.tier))
                    : static_cast<uint8_t>(255));
            change.write_u8(p.gun.silenced ? 1 : 0);
            change.write_u8(p.gun.charm);
            w.broadcast(change, true);
        }
        w.send_gun_state(p);
        if (p.tool == kToolWeapon)
            p.gun.set_shoot(p.primary, w.world_time);
    }
    say_inventory(player);
    w.system_chat("Upgraded weapon. Spent " + std::to_string(cost) +
                      " scraps.",
                  p.id);
    return true;
}

bool Containers::recycle(int player, int index, uint8_t item, uint32_t count) {
    if (!action_slot(player)) return false;
    if (!recycle_impl(player, index, item, count, true)) {
        cancel_action(player);
        return false;
    }
    const uint32_t gain = scrap_stack_value(item, count);
    const double seconds = 1.0 + std::min(9.0, static_cast<double>(gain) * 0.1);
    if (!begin_action(player, 4, item, seconds)) return false;
    actions[player].index = index;
    actions[player].count = count;
    say_action(player);
    return true;
}

bool Containers::recycle_impl(int player, int index, uint8_t item, uint32_t count,
                              bool validate_only) {
    if (player < 0 || player >= static_cast<int>(pockets.size()) ||
        index < 0 || index >= static_cast<int>(pockets[player].size()))
        return false;
    const proto::LootItem held = pockets[player][index];
    // The confirmation names the exact stack. If a reload, a packet or another
    // action changed that slot while the progress bar filled, do not recycle a
    // different item or quantity under the old confirmation.
    if (held.id != item || held.count != count) {
        if (w.players[player])
            w.system_chat("Item changed; please confirm recycling again.",
                          w.players[player]->id);
        return false;
    }
    const uint32_t gain = scrap_stack_value(held.id, held.count);
    if (gain == 0) {
        if (w.players[player])
            w.system_chat("This item has no scrap value.", w.players[player]->id);
        return false;
    }
    if (validate_only) return true;
    if (!take_off(player, index)) return false;
    add_scraps(player, gain);
    say_inventory(player);
    if (w.players[player])
        w.system_chat("Recycled into " + std::to_string(gain) + " scraps.",
                      w.players[player]->id);
    return true;
}

bool Containers::scrap_all(int player, int box) {
    if (player < 0 || player >= static_cast<int>(pockets.size()) ||
        box < 0 || box >= static_cast<int>(holds.size())) {
        cancel_action(player);
        return false;
    }
    if (!w.players[player]) {
        cancel_action(player);
        return false;
    }
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) {
        cancel_action(player);
        return false;
    }
    uint64_t total = 0;
    for (const proto::LootItem& held : holds[box])
        total += scrap_stack_value(held.id, held.count);
    if (total == 0) {
        w.system_chat("This container has no scrap value.", p.id);
        cancel_action(player);
        return false;
    }
    const double seconds =
        1.0 + std::min(9.0, static_cast<double>(total) * 0.1);
    if (!begin_action(player, 5, proto::kLootScraps, seconds)) return false;
    TimedAction& action = actions[player];
    action.box = box;
    action.box_items = holds[box];
    action.count = static_cast<uint32_t>(
        std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));
    say_action(player);
    return true;
}

bool Containers::scrap_all_impl(
    int player, int box, const std::vector<proto::LootItem>& expected,
    uint32_t expected_gain, bool validate_only) {
    if (player < 0 || player >= static_cast<int>(pockets.size()) || box < 0 ||
        box >= static_cast<int>(holds.size()) || !w.players[player])
        return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    const std::vector<proto::LootItem>& current = holds[box];
    bool same = current.size() == expected.size();
    for (size_t i = 0; same && i < current.size(); ++i) {
        same = current[i].id == expected[i].id &&
               current[i].count == expected[i].count &&
               current[i].flags == expected[i].flags;
    }
    uint64_t total = 0;
    for (const proto::LootItem& held : current)
        total += scrap_stack_value(held.id, held.count);
    const uint32_t gained = static_cast<uint32_t>(
        std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));
    // Another player can share a container. Its exact contents and value are
    // therefore part of the snapshot too, not just the initiating player's.
    if (!same || gained != expected_gain || total == 0) {
        w.system_chat("Container changed; please confirm recycling again.",
                      p.id);
        return false;
    }
    if (validate_only) return true;
    holds[box].clear();
    add_scraps(player, gained);
    say_contents();
    say_inventory(player);
    w.system_chat("Container scrapped into " + std::to_string(gained) +
                      " scraps.",
                  p.id);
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
    // The stack leaves the pockets whole, its own count riding
    // it: a stack handed back keeps the count it had, however it
    // came by it - and a gun its own magazine. The pocket slot
    // names the copy: two of a kind stand on two slots.
    proto::LootItem entry = pockets[player][index];
    // A crate takes the gun back without its cosmetic roll. The next
    // take from any crate draws a fresh one; pocket swaps keep it.
    entry.flags = proto::loot_with_charm(entry.flags, 0);
    if (!take_off(player, index)) return false;
    // The pools fill a box's shelves once, at the opening; what a
    // hand hands back always finds its place, however full they
    // are.
    holds[box].push_back(entry);
    say_contents();
    say_inventory(player);
    return true;
}

bool Containers::drop(int player, int index) {
    if (!take_off(player, index)) return false;
    // Dropping onto the ground is a later milestone; this one only
    // says the thing is gone from the pockets, for good.
    say_inventory(player);
    return true;
}

bool Containers::use(int player, int index) {
    if (!action_slot(player) || index < 0 ||
        index >= static_cast<int>(pockets[player].size()))
        return false;
    const uint8_t item = pockets[player][index].id;
    if (item != proto::kLootBandage && item != proto::kLootMedkit)
        return use_impl(player, index, false);
    if (!use_impl(player, index, true)) {
        cancel_action(player);
        return false;
    }
    if (!begin_action(player, 3, item,
                      item == proto::kLootMedkit ? 10.0 : 3.0))
        return false;
    actions[player].index = index;
    actions[player].count = pockets[player][index].count;
    say_action(player);
    return true;
}

bool Containers::use_impl(int player, int index, bool validate_only) {
    // Only pocket goods are used: a gun is worn, not used. The
    // goods' effects are a later milestone; this one empties the
    // case. The pocket slot names the stack.
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (index < 0 ||
        index >= static_cast<int>(pockets[player].size()))
        return false;
    if (!proto::loot_is_equipment(pockets[player][index].id))
        return false;
    // Armor is worn, not used: its job is absorbing hits, and no
    // use empties it.
    if (proto::loot_is_armor(pockets[player][index].id)) {
        if (w.players[player])
            w.system_chat("The armor is worn, not used.",
                          w.players[player]->id);
        return false;
    }
    // The bombs are spent from the tool, not used from the
    // panel: no use may empty a stack.
    if (pockets[player][index].id == proto::kLootGrenade ||
        pockets[player][index].id == proto::kLootSmokeGrenade ||
        pockets[player][index].id == proto::kLootMine ||
        pockets[player][index].id == proto::kLootC4) {
        if (w.players[player])
            w.system_chat(
              "The bombs are thrown, placed or triggered, not used.",
              w.players[player]->id);
        return false;
    }
    // The mends heal the body: the bandage gives a third
    // of it back, the kit the whole of it. A body already
    // whole spends nothing - the word says so, the case
    // stays.
    const uint8_t held = pockets[player][index].id;
    if (held == proto::kLootSilencer) {
        w.system_chat("Drag the silencer onto a compatible armory weapon.",
                      w.players[player] ? w.players[player]->id : player);
        return false;
    }
    if (held == proto::kLootBandage || held == proto::kLootMedkit) {
        auto* body = w.players[player].get();
        if (body && body->alive && body->hp >= 100) {
            w.system_chat("HP already full.", body->id);
            return false;
        }
        if (validate_only) return true;
        if (!take_off(player, index)) return false;
        if (body && body->alive)
            w.set_hp(*body,
                     held == proto::kLootMedkit
                       ? 100
                       : (body->hp + 30 > 100 ? 100
                                             : body->hp + 30),
                     nullptr, kFallKill, nullptr);
        say_inventory(player);
        return true;
    }
    if (validate_only) return true;
    if (!take_off(player, index)) return false;
    say_inventory(player);
    return true;
}

bool Containers::action_active(int player) const {
    return action_slot(player) && actions[player].active;
}

bool Containers::begin_action(int player, uint8_t kind, uint8_t item,
                              double seconds) {
    if (!action_slot(player) || actions[player].active || seconds <= 0.0)
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    p.input = physics::Input{};
    p.body.vel.x = 0.0f;
    p.body.vel.y = 0.0f;
    p.primary = false;
    p.secondary = false;
    if (p.tool == kToolWeapon) p.gun.set_shoot(false, w.world_time);
    p.gun.reloading = false;
    TimedAction& action = actions[player];
    const uint32_t serial = action.serial + 1;
    action = TimedAction{};
    action.active = true;
    action.kind = kind;
    action.item = item;
    action.ends_at = w.world_time + seconds;
    action.serial = serial;
    action.await_position = true;
    return true;
}

void Containers::cancel_action(int player, bool say) {
    if (!action_slot(player)) return;
    TimedAction& action = actions[player];
    action.active = false;
    action.ends_at = 0.0;
    ++action.serial;
    if (say) say_action(player);
}

void Containers::finish_action(int player) {
    if (!action_active(player)) return;
    const TimedAction done = actions[player];
    TimedAction& action = actions[player];
    action.active = false;
    action.ends_at = 0.0;
    ++action.serial;
    // The implementation revalidates the exact snapshot and the purse before
    // any mutation. Only this server tick applies the effect and the payment.
    switch (done.kind) {
        case 1:
            craft_impl(player, done.item, false);
            break;
        case 2:
            upgrade_impl(player, done.index, done.item, done.count,
                         done.silenced, done.charm, done.new_item, false);
            break;
        case 3:
            if (done.index >= 0 &&
                done.index < static_cast<int>(pockets[player].size()) &&
                pockets[player][done.index].id == done.item &&
                pockets[player][done.index].count == done.count) {
                use_impl(player, done.index, false);
            } else if (w.players[player]) {
                w.system_chat("Item changed; healing cancelled.",
                              w.players[player]->id);
            }
            break;
        case 4:
            recycle_impl(player, done.index, done.item, done.count, false);
            break;
        case 5:
            scrap_all_impl(player, done.box, done.box_items, done.count, false);
            break;
        default:
            break;
    }
    say_action(player);
}

void Containers::say_action(int player) const {
    if (!action_slot(player) || !w.players[player] || !w.players[player]->peer)
        return;
    const TimedAction& action = actions[player];
    proto::ActionState state;
    state.active = action.active;
    state.serial = action.serial;
    state.kind = action.kind;
    state.item = action.kind == 2 ? action.new_item : action.item;
    const double left = action.active
                            ? std::max(0.0, action.ends_at - w.world_time)
                            : 0.0;
    state.duration_cs = static_cast<uint16_t>(std::min(
        65535.0, std::ceil(left * 100.0)));
    ByteWriter bw;
    proto::write_action_state(bw, state);
    w.send(*w.players[player], bw);
}

bool Containers::accept_position(int player, const Vec3& v) {
    if (!action_slot(player)) return true;
    TimedAction& action = actions[player];
    if (action.active) return false;
    if (!action.await_position) return true;
    if (!w.players[player]) return false;
    const Vec3& at = w.players[player]->body.pos;
    const double dx = static_cast<double>(v.x) - at.x;
    const double dy = static_cast<double>(v.y) - at.y;
    const double dz = static_cast<double>(v.z) - at.z;
    // Two blocks tolerate ordinary prediction and gravity differences. A
    // false position accumulated during the action stays refused.
    if (dx * dx + dy * dy + dz * dz > 4.0) return false;
    action.await_position = false;
    return true;
}

void Containers::on_steer(Host&, Player& p) {
    if (!action_active(p.id)) return;
    p.input = physics::Input{};
    // Zeroing the keys alone leaves the previous sprint's momentum intact.
    // Gravity still acts on Z; horizontal motion is held for the whole action.
    p.body.vel.x = 0.0f;
    p.body.vel.y = 0.0f;
    p.primary = false;
    p.secondary = false;
    if (p.tool == kToolWeapon) p.gun.set_shoot(false, w.world_time);
    p.gun.reloading = false;
}

void Containers::on_tick(Host&) {
    // Action clocks run every physics tick, before the five-second resend's
    // early return. Death, disconnect and slot reuse cancel without payment.
    for (size_t i = 0; i < actions.size(); ++i) {
        if (!actions[i].active) continue;
        const int player = static_cast<int>(i);
        if (!w.players[i]) {
            cancel_action(player, false);
            actions[i].await_position = false;
            continue;
        }
        Player& p = *w.players[i];
        if (!p.playing() || p.zombie || !p.alive) {
            cancel_action(player);
            actions[i].await_position = false;
            continue;
        }
        if (w.world_time >= actions[i].ends_at) finish_action(player);
    }
    // The settle a map edit asked for runs here, once a tick at
    // most, not once per edited block: a minigun chews one block a
    // tick, and each of those used to re-walk (and re-send) the
    // whole standing set on its own.
    if (settle_pending) {
        settle_pending = false;
        settle();
    }
    if (w.world_time < resend_next) return;
    resend_next = w.world_time + kResend;
    say();
    say_contents();
    for (auto& o : w.players)
        if (o && o->peer) {
            say_inventory(o->id);
            say_action(o->id);
        }
}


// The blocks a box lent the map follow it down: the cells of
// its old stand go back to the map, the ones its new stand
// takes are built in their place, and the wire says both -
// the word the pillars speak, a build and a destroy in the
// same breath. A cell the map itself keeps solid stays the
// map's own, whichever way the box moved through it.
void Containers::move_cells(size_t box, int old_z) {
    const StandingContainer& s = standing[box];
    const ContainerKind& k = kinds[s.kind];
    if (box >= box_cells.size()) box_cells.resize(box + 1);
    // The old stand's own cells, already ordered topmost
    // first: a destroy that starts at the top cannot take
    // the cells above it with it.
    std::vector<Cell> was = std::move(box_cells[box]);
    box_cells[box].clear();
    std::vector<Cell> removed;
    for (const Cell& c : was)
        if (w.map.solid(c.x, c.y, c.z)) {
            ByteWriter bw;
            bw.write_u8(static_cast<uint8_t>(PacketId::BlockAction));
            bw.write_u8(kTurretBlockId);
            bw.write_u8(static_cast<uint8_t>(kDestroyBlock));
            bw.write_i32(c.x);
            bw.write_i32(c.y);
            bw.write_i32(c.z);
            w.broadcast(bw, true);
            w.map.destroy_point(c.x, c.y, c.z, &removed);
        }
    w.touched(removed, false);
    // The new stand's cells, the same health the first stand
    // wore.
    const training::ContainerFootprint f =
        standing_footprint(k, s.x, s.y, s.z, s.face);
    std::vector<Cell> built;
    bool colour_said = false;
    for (int cx = f.x0; cx <= f.x1; ++cx)
        for (int cy = f.y0; cy <= f.y1; ++cy)
            for (int cz = f.z_top;
                 cz < static_cast<int>(s.z); ++cz) {
                if (cz >= SolidMap::SIZE_Z - 2) continue;
                if (!colour_said) {
                    colour_said = true;
                    w.turret_colour_said(kPropBlockColour);
                }
                const uint32_t health =
                  k.hits > 0 ? prop_block_health(k.hits) : 0x7Fu;
                if (w.map.build_point(
                      cx, cy, cz,
                      (health << 24) | kPropBlockColour, true)) {
                    built.push_back(Cell{cx, cy, cz});
                    box_cells[box].push_back(
                      Cell{cx, cy, cz});
                    w.turret_block_built(cx, cy, cz);
                }
            }
    w.touched(built, true);
}

void Containers::settle() {
    // The pass already running owns the work: the blocks this
    // pass moves call touched() themselves, and the settle
    // they would start finds its own author standing here.
    if (settling) return;
    settling = true;
    // Every fall this pass brings is one batch: the set goes out
    // once at the end, not once per box that fell.
    begin_say_batch();
    // A box stands while any cell of its ground plane holds; dug from
    // under, it falls a block at a time until something takes it again
    // - the bottom of a shaft, another box's roof, whatever the map
    // keeps lower - and only the map's own air is on the way. A pass
    // that moved a box asks for another: a box that rode a box down
    // has not fallen yet, and its own turn comes the pass after. The
    // shaft a box lands in keeps it: a crate can be buried by its own
    // fall, and the digger who wants it back digs it out.
    bool fell = false;
    // A decoration stands while the block under it stands and
    // leaves with that block the moment the map gives it up -
    // dug out or blasted away, the tuft is gone the same tick,
    // and everything that keeps a box's index follows the
    // erasure down, the shelves with it.
    bool gone = false;
    for (int box = static_cast<int>(standing.size()) - 1;
         box >= 0; --box) {
        if (is_body(box)) continue;
        if (!kinds[standing[box].kind].decoration) continue;
        if (w.map.solid(standing[box].x, standing[box].y,
                        standing[box].z))
            continue;
        erase_container(box);
        gone = true;
    }
    if (gone) {
        say();
        say_contents();
    }
    // A breakable prop stands on its own blocks: the first
    // of them the map gives up - a bullet, a spade, a blast
    // - fells the whole box, exactly the word the sentries
    // speak, and the blocks that remain go with it.
    if (box_cells.size() < standing.size())
        box_cells.resize(standing.size());
    for (int box = static_cast<int>(standing.size()) - 1;
         box >= 0; --box) {
        if (is_body(box)) continue;
        if (box >= static_cast<int>(hits_left.size()) ||
            hits_left[box] <= 0)
            continue;
        if (box_cells[box].empty()) continue;
        bool lost = false;
        for (const Cell& c : box_cells[box])
            if (!w.map.solid(c.x, c.y, c.z)) {
                lost = true;
                break;
            }
        if (!lost) continue;
        w.say("The " + kinds[standing[box].kind].name +
              " falls.");
        break_box(box);
    }
    // The wall-hung boxes whose wall the map gave up: a
    // frame with no wall left to hang on goes with the
    // wall, felled once the moving pass is done - the
    // moving pass reads the standing list, and a box
    // halfway down it is no box to fell twice.
    std::vector<int> doomed;
    bool moved_any = true;
    while (moved_any) {
        moved_any = false;
        for (size_t bi = 0; bi < standing.size(); ++bi) {
            if (is_body(static_cast<int>(bi))) continue;
            StandingContainer& s = standing[bi];
            const ContainerKind& k = kinds[s.kind];
            // A decoration falls nowhere: it rides its block down
            // to nothing with it. A kind that lends the map no
            // cell falls all the same: it only has no cells to
            // give the map where it lands.
            if (k.decoration) continue;
            if (k.vox_x < 1 || k.vox_y < 1 || k.vox_z < 1) continue;
            const int old_z = s.z;
            while (s.z < SolidMap::SIZE_Z - 2) {
                const training::ContainerFootprint f =
                    standing_footprint(k, s.x, s.y, s.z, s.face);
                bool held = false;
                for (int cx = f.x0; cx <= f.x1 && !held; ++cx)
                    for (int cy = f.y0; cy <= f.y1 && !held; ++cy)
                        if (w.phys_map.solid(cx, cy, s.z)) held = true;
                // A kind too thin to own a cell hangs on the
                // wall its back leans on: any block of that
                // wall standing within the frame's own height
                // holds it up, and a wall dug away behind it
                // leaves nothing left to hang on - the frame
                // goes with the wall, the way a tuft goes with
                // the block it stands on.
                if (!held && k.place == kPlaceFurniture &&
                    (f.x0 > f.x1 || f.y0 > f.y1)) {
                    const int back = (s.face + 1) % 4;
                    static constexpr int kWX[4] = {1, 0, -1, 0};
                    static constexpr int kWY[4] = {0, 1, 0, -1};
                    const int wx = s.x + kWX[back];
                    const int wy = s.y + kWY[back];
                    for (int z = f.z_top; z < s.z && !held; ++z)
                        if (w.phys_map.solid(wx, wy, z)) held = true;
                    if (!held) {
                        if (std::find(doomed.begin(), doomed.end(),
                                      static_cast<int>(bi)) ==
                            doomed.end())
                            doomed.push_back(static_cast<int>(bi));
                        break;
                    }
                }
                if (held) break;
                ++s.z;
            }
            if (s.z == old_z) continue;
            // A kind that owns no cell gives the map none back
            // and takes none where it lands: it fell the way a
            // body does, and the map's cells stay as they were.
            if (!k.collide) {
                moved_any = true;
                fell = true;
                continue;
            }
            // The cells the box owned at its old position go
            // back to the map and the ones it owns at its new
            // position are taken, as the real blocks they now
            // are: the wire says both, the word the pillars
            // speak, and the physics follows the same word.
            move_cells(bi, old_z);
            moved_any = true;
            fell = true;
        }
    }
    for (int d = static_cast<int>(doomed.size()) - 1; d >= 0; --d)
        break_box(doomed[d]);
    if (fell) say();
    end_say_batch();
    settling = false;
}

void Containers::break_box(int box) {
    if (box < 0 || box >= static_cast<int>(standing.size()) || is_body(box))
        return;
    // The box leaves the standing list before its blocks go:
    // the settle its blocks will call reads the list, and a
    // box halfway down it is no box to fell twice.
    std::vector<Cell> mine;
    if (box < static_cast<int>(box_cells.size()))
        mine = std::move(box_cells[box]);
    erase_container(box);
    // The blocks the box lent the map go with it, whole and
    // at once: the wire says every one that still stands -
    // topmost first, the way a destroy that holds nothing up
    // wants - and the map gives them up the way any block
    // does.
    std::vector<Cell> removed;
    for (const Cell& c : mine)
        if (w.map.solid(c.x, c.y, c.z)) {
            ByteWriter bw;
            bw.write_u8(static_cast<uint8_t>(PacketId::BlockAction));
            bw.write_u8(kTurretBlockId);
            bw.write_u8(static_cast<uint8_t>(kDestroyBlock));
            bw.write_i32(c.x);
            bw.write_i32(c.y);
            bw.write_i32(c.z);
            w.broadcast(bw, true);
            w.map.destroy_point(c.x, c.y, c.z, &removed);
        }
    w.touched(removed, false);
    // The wire says the standing set anew: every eye reads
    // the fall.
    say();
    say_contents();
}

void Containers::break_in_blast(float x, float y, float z,
                               float reach) {
    // A blast reaches the ground the boxes stand on: every
    // breakable box whose cells the circle touches falls
    // whole, the one hit a box never stands back up from -
    // back to front, so the fallen never shift under the
    // loop.
    if (reach <= 0.0F) return;
    // One blast is one batch: however many boxes the circle fells,
    // the set goes out once at the end, not once per fall.
    begin_say_batch();
    // The book this blast writes: the boxes its circle found,
    // the hits they took, the falls it brought.
    int found = 0, taken = 0, fell = 0;
    // The circle's own reaches the gates turned away: a box
    // nobody breaks (hits), a box the server never sized
    // (vox) - said aloud so the eye that tests the props
    // reads why a burst went unheard. The unsized breakable
    // falls all the same: its anchor's own place answers.
    int off_hits = 0, off_size = 0;
    for (int box = static_cast<int>(standing.size()) - 1;
         box >= 0; --box) {
        if (is_body(box)) continue;
        const StandingContainer& s = standing[box];
        const ContainerKind& k = kinds[s.kind];
        const bool breakable =
          box < static_cast<int>(hits_left.size()) &&
          hits_left[box] > 0;
        const bool sized = k.vox_x >= 1 && k.vox_y >= 1 &&
                           k.vox_z >= 1;
        if (!breakable || !sized) {
            // The unsized lend no cell to test: their
            // anchor's own place answers, one block the
            // wider.
            const float dx =
              static_cast<float>(s.x) + 0.5F - x;
            const float dy =
              static_cast<float>(s.y) + 0.5F - y;
            const float dz = static_cast<float>(s.z) - z;
            if (dx * dx + dy * dy + dz * dz <=
                (reach + 1.0F) * (reach + 1.0F)) {
                if (breakable) {
                    ++off_size;
                    break_box(box);
                    ++taken;
                    ++fell;
                } else {
                    ++off_hits;
                }
            }
            continue;
        }
        const training::ContainerFootprint f =
            standing_footprint(k, s.x, s.y, s.z, s.face);
        bool touched = false;
        for (int cx = f.x0; cx <= f.x1 && !touched; ++cx)
            for (int cy = f.y0; cy <= f.y1 && !touched; ++cy) {
                const float dx =
                    static_cast<float>(cx) + 0.5F - x;
                const float dy =
                    static_cast<float>(cy) + 0.5F - y;
                const float dz = static_cast<float>(s.z) - z;
                if (dx * dx + dy * dy + dz * dz <= reach * reach)
                    touched = true;
            }
        if (!touched) continue;
        ++found;
        // The fall itself, whole and at once: the blast is
        // the one hit the box never stands back up from, and
        // the list it leaves compacts behind it.
        break_box(box);
        ++taken;
        ++fell;
    }
    end_say_batch();
    // The blast's own book, said aloud for the eye that tests
    // the props: the boxes the circle found and the falls it
    // brought whole, and the count the world still stands
    // breakable - a burst the props never answer leaves its
    // own silence to read too.
    int breakable = 0;
    for (int left : hits_left)
        if (left > 0) ++breakable;
    w.say("stalkah: blast found " + std::to_string(found) +
          ", took " + std::to_string(taken) + ", felled " +
          std::to_string(fell) + ", no-hits near " +
          std::to_string(off_hits) + ", unsized near " +
          std::to_string(off_size) + ", " +
          std::to_string(breakable) + " breakable standing");
}

}  // namespace feature
}  // namespace host
