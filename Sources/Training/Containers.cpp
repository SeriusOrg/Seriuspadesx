#include "Containers.h"

#include <algorithm>
#include <cstdlib>

#include "ContainerFootprint.h"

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
        }
        // A kind with nothing to draw is no kind at all; the section's
        // own tail names the ones the file leaves unnamed.
        if (k.model.empty()) continue;
        if (k.name.empty()) k.name = sec.first.substr(10);
        if (k.weight < 1) k.weight = 1;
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
        kinds.push_back(std::move(crate));
        ContainerKind cabinet;
        cabinet.name = "Metal cabinet";
        cabinet.model = "Models/MapObjects/Containers/MetalCabinet.kv6";
        cabinet.stand = kStandInside;
        cabinet.weight = 2;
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
        const training::ContainerFootprint f = training::container_footprint(
            k.vox_x, k.vox_y, k.vox_z, k.scale, s.x, s.y, s.z);
        for (int cx = f.x0; cx <= f.x1; ++cx)
            for (int cy = f.y0; cy <= f.y1; ++cy)
                for (int cz = f.z_top; cz < static_cast<int>(s.z); ++cz)
                    w.phys_map.set_block(cx, cy, cz, true);
    }
    // The first milestone's loot table: one spade a box, plain to test.
    // A world re-opened stands its boxes anew, and the pockets come
    // back empty with them.
    holds.assign(standing.size(),
                 std::vector<uint8_t>{proto::kLootSpade});
    pockets.assign(kSlots, {});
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
        out.kind = static_cast<uint8_t>(kind_index);
        out.x = static_cast<uint16_t>(x);
        out.y = static_cast<uint16_t>(y);
        out.z = static_cast<uint8_t>(z);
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
        word.standing.push_back({s.kind, s.x, s.y, s.z});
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
    proto::InventoryState word;
    word.items = pockets[player];
    ByteWriter bw;
    proto::write_inventory(bw, word);
    w.send(*p, bw);
}

bool Containers::holds_item(int player, uint8_t item) const {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    for (uint8_t held : pockets[player])
        if (held == item) return true;
    return false;
}

bool Containers::on_chat(Host&, int player, const std::string& text) {
    // /loot <box> <item>: the pie menu's tile and the loot window both
    // send it, and a hand that types it works the same. Anything else is
    // not this feature's word.
    if (text.rfind("/loot", 0) != 0) return false;
    char* end = nullptr;
    const long box = std::strtol(text.c_str() + 5, &end, 10);
    const long item = std::strtol(end, nullptr, 10);
    // A word gone wrong is consumed all the same: it never runs down the
    // chat as a shout, and the take simply finds nothing to take.
    if (box >= 0 && box < static_cast<long>(standing.size()) && item > 0 &&
        item <= 255)
        take(player, static_cast<int>(box), static_cast<uint8_t>(item));
    return true;
}

void Containers::on_join(Host&, int player) {
    if (player < 0 || player >= static_cast<int>(pockets.size())) return;
    // The slot's new occupant starts empty; the word says so when it can
    // reach them, and the five-seconds word would besides.
    pockets[player].clear();
    say_inventory(player);
}

bool Containers::take(int player, int box, uint8_t item) {
    if (player < 0 || player >= static_cast<int>(pockets.size()))
        return false;
    if (!w.players[player]) return false;
    Player& p = *w.players[player];
    if (!p.playing() || p.zombie || !p.alive) return false;
    if (box < 0 || box >= static_cast<int>(holds.size())) return false;
    auto& box_items = holds[box];
    auto it = std::find(box_items.begin(), box_items.end(), item);
    if (it == box_items.end()) return false;
    box_items.erase(it);
    pockets[player].push_back(item);
    // A looted spade is worn at once, the server's own word to everyone:
    // the hands were bare until the box gave them this, and the client
    // draws what the server carries.
    if (item == proto::kLootSpade && p.tool != kToolSpade) {
        if (p.tool == kToolWeapon) p.gun.set_shoot(false, w.world_time);
        p.tool = kToolSpade;
        ByteWriter tool;
        tool.write_u8(static_cast<uint8_t>(proto::PacketId::SetTool));
        tool.write_u8(static_cast<uint8_t>(p.id));
        tool.write_u8(static_cast<uint8_t>(kToolSpade));
        w.broadcast(tool, true);
    }
    say_contents();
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
                    training::container_footprint(k.vox_x, k.vox_y,
                                                   k.vox_z, k.scale,
                                                   s.x, s.y, s.z);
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
                training::container_footprint(k.vox_x, k.vox_y, k.vox_z,
                                               k.scale, s.x, s.y, old_z);
            for (int cx = was.x0; cx <= was.x1; ++cx)
                for (int cy = was.y0; cy <= was.y1; ++cy)
                    for (int cz = was.z_top; cz < old_z; ++cz)
                        if (!w.map.solid(cx, cy, cz))
                            w.phys_map.set_block(cx, cy, cz, false);
            const training::ContainerFootprint rests =
                training::container_footprint(k.vox_x, k.vox_y, k.vox_z,
                                               k.scale, s.x, s.y, s.z);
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
