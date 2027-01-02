#include "Helicopters.h"

#include "Bosses.h"
#include "Containers.h"
#include "Grenade.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace host {
namespace feature {
namespace {
namespace heli = ::training::helicopter;
constexpr float kPlayerRadius = 0.45F;

Vec3 Add(const Vec3& a, const Vec3& b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 Sub(const Vec3& a, const Vec3& b) {
    return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 Mul(const Vec3& a, float scale) {
    return Vec3{a.x * scale, a.y * scale, a.z * scale};
}

float Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length(const Vec3& a) {
    return std::sqrt(Dot(a, a));
}

Vec3 Normalized(const Vec3& a, const Vec3& fallback) {
    const float length = Length(a);
    return length > 0.0001F ? Mul(a, 1.0F / length) : fallback;
}

float StraightMapReach(const VoxelMap& map, const Vec3& origin,
                       const Vec3& dir, float maxReach) {
    // Bullets do not inherit the RPG's gravity or 60-blocks/s flight sim.
    constexpr float kStep = 0.1F;
    for (float distance = kStep; distance <= maxReach; distance += kStep) {
        const Vec3 at = Add(origin, Mul(dir, distance));
        const int x = static_cast<int>(std::floor(at.x));
        const int y = static_cast<int>(std::floor(at.y));
        const int z = static_cast<int>(std::floor(at.z));
        if (!VoxelMap::valid(x, y, z) || map.solid(x, y, z))
            return std::max(0.0F, distance - kStep);
    }
    return maxReach;
}

} // namespace

void Helicopters::on_start(Host& h) {
    (void)h;
    full_sent.fill(false);
    minigun_weapon = -1;
    for (int i = 0; i < training::armory::kWeaponCount; ++i) {
        if (std::strcmp(training::armory::kWeapons[i].name, "M134Minigun") == 0) {
            minigun_weapon = i;
            break;
        }
    }
    reset_aircraft();
    if (present) {
        w.log("Mi-24V spawn: %.1f %.1f %.1f", state.x, state.y, state.z);
    } else {
        w.log("Mi-24V: no ground at fixed spawn 256 181");
    }
}

void Helicopters::on_join(Host&, int player) {
    if (player >= 0 && player < static_cast<int>(full_sent.size()))
        full_sent[static_cast<size_t>(player)] = false;
    remove_player(player);
}

bool Helicopters::on_chat(Host& h, int player, const std::string& text) {
    if (player < 0 || player >= static_cast<int>(w.players.size()) ||
        !w.players[static_cast<size_t>(player)])
        return false;
    Player& p = *w.players[static_cast<size_t>(player)];
    const bool pilot = text == "/heli pilot";
    const bool passenger = text == "/heli passenger";
    const bool leave = text == "/heli leave";

    if (pilot || passenger || leave) {
        const int current = seat_of(player);
        if (leave) {
            if (current >= 0) dismount(p, current);
            else h.say("You are not in the helicopter.", player);
        } else if (current >= 0) {
            h.say("Leave the helicopter before changing seats.", player);
        } else {
            use(p, pilot ? 0 : 1);
        }
        return true;
    }
    if (text.rfind("/heli", 0) == 0) {
        h.say("usage: /heli pilot | /heli passenger | /heli leave", player);
        return true;
    }
    if (mounted(player)) {
        h.say("Leave the helicopter before using commands.", player);
        return true;
    }
    return false;
}

void Helicopters::on_spawn(Host&, int player) {
    remove_player(player);
}

int Helicopters::seat_of(int player) const {
    for (size_t i = 0; i < seats.size(); ++i)
        if (seats[i] == player) return static_cast<int>(i);
    return -1;
}

bool Helicopters::find_pad() {
    constexpr int kSpawnX = 256;
    constexpr int kSpawnY = 181;
    const int ground = w.map.get_z(kSpawnX, kSpawnY);
    if (ground <= 0 || ground >= 62) return false;

    // Fixed requested spawn: Z is the first solid voxel from the top of this
    // column. Do not search nearby or reject the spawn for surrounding blocks.
    state.x = static_cast<float>(kSpawnX);
    state.y = static_cast<float>(kSpawnY);
    state.z = static_cast<float>(ground);
    state.yaw = 0.0F;
    state.clearance = 0.0F;
    // Rise above any debris around the pad (the previous hull's blast digs a
    // crater whose rim towers over the column): a hull born inside a block
    // would be permanently blocked and unable to move.
    while (state.z < 61.5F && blocked(state.x, state.y, state.z, state.yaw))
        state.z += 0.5F;
    if (state.z >= 61.5F)
        return false;
    return true;
}

void Helicopters::reset_aircraft() {
    seats = {heli::kNoPlayer, heli::kNoPlayer};
    state = heli::State{};
    contact_valid = false;
    next_contact_fx = 0.0;
    last_attacker = -1;
    respawn_at = -1.0;
    next_shot = 0.0;
    reload_at = -1.0;
    next_rocket = 0.0;
    rocket_side = 0;
    if (minigun_weapon >= 0) {
        const auto& spec = training::armory::Spec(minigun_weapon, 5);
        minigun_ammo = spec.clip;
        minigun_reserve = spec.stock;
    }
    present = find_pad();
    next_send = w.world_time;
}

bool Helicopters::blocked(float x, float y, float z, float yaw) const {
    if (x < 0 || y < 0 || x >= VoxelMap::SX || y >= VoxelMap::SY ||
        z > 62.0F || z - heli::kHeight < 0.0F)
        return true;
    const float fx = std::cos(yaw), fy = std::sin(yaw);
    const float rx = -fy, ry = fx;
    const float centreX = x + fx * heli::kCollisionOffset;
    const float centreY = y + fy * heli::kCollisionOffset;

    for (int ix = 0; ix <= 12; ++ix) {
        const float along = -heli::kHalfLength + 0.08F +
                            (2.0F * heli::kHalfLength - 0.16F) * ix / 12.0F;
        for (int iy = 0; iy <= 4; ++iy) {
            const float side = -heli::kHalfWidth + 0.08F +
                               (2.0F * heli::kHalfWidth - 0.16F) * iy / 4.0F;
            const float px = centreX + fx * along + rx * side;
            const float py = centreY + fy * along + ry * side;
            for (int iz = 0; iz <= 6; ++iz) {
                const float dz = 0.12F + (heli::kHeight - 0.24F) * iz / 6.0F;
                if (physics::clip_box(w.phys_map, px, py, z - dz)) return true;
            }
        }
    }

    // Main-rotor disk, sampled on two rings and at its two faces.
    const float rotorZ = z - heli::kRotorHeight;
    for (int ring = 0; ring <= 2; ++ring) {
        const float radius = heli::kRotorRadius * ring / 2.0F;
        const int segments = ring == 0 ? 1 : 16;
        for (int i = 0; i < segments; ++i) {
            const float angle = 6.28318530718F * i / segments;
            const float px = x + std::cos(angle) * radius;
            const float py = y + std::sin(angle) * radius;
            if (physics::clip_box(w.phys_map, px, py,
                                  rotorZ - heli::kRotorHalfThickness) ||
                physics::clip_box(w.phys_map, px, py,
                                  rotorZ + heli::kRotorHalfThickness))
                return true;
        }
    }
    return false;
}

bool Helicopters::move_collided(float oldX, float oldY, float oldZ) {
    const float newX = state.x, newY = state.y, newZ = state.z;
    state.x = oldX;
    state.y = oldY;
    state.z = oldZ;
    bool scraped = false;
    contact_valid = false;
    rub_dps = 0.0F;

    auto axis = [this, &scraped](int which, float target) {
        const float start = which == 0 ? state.x : (which == 1 ? state.y : state.z);
        const float delta = target - start;
        const int steps = std::max(1, static_cast<int>(std::ceil(std::abs(delta) / 0.2F)));
        float previous = start;
        for (int i = 1; i <= steps; ++i) {
            const float value = start + delta * static_cast<float>(i) / steps;
            if (which == 0) state.x = value;
            else if (which == 1) state.y = value;
            else state.z = value;
            if (blocked(state.x, state.y, state.z, state.yaw)) {
                if (which == 0 || which == 1) {
                    // A horizontal contact can stop an X/Y move just as a
                    // wall does. Raising or lowering the hull distinguishes
                    // the belly/rotor touching a horizontal face from a true
                    // vertical scrape; only the latter damages the aircraft.
                    const float collisionZ = state.z;
                    state.z = collisionZ - 0.25F;
                    const bool clearAbove = !blocked(state.x, state.y, state.z, state.yaw);
                    state.z = collisionZ + 0.25F;
                    const bool clearBelow = !blocked(state.x, state.y, state.z, state.yaw);
                    state.z = collisionZ;
                    const bool verticalFace = !clearAbove && !clearBelow;
                    // Sparks are reported at mid-hull height so they are
                    // visible where the rub actually happens.
                    const Vec3 hit{state.x, state.y,
                                   state.z - heli::kHeight * 0.5F};
                    // Every horizontal rub fast enough sparks, even on a
                    // non-vertical face; only a true vertical wall scrape
                    // damages the airframe.
                    const float rub = which == 0 ? std::fabs(state.vx)
                                                 : std::fabs(state.vy);
                    if (rub > 0.35F) {
                        contact_pos = hit;
                        contact_valid = true;
                        // A true vertical wall scrape is a crash (full
                        // speed-scaled damage); any softer rub just grinds
                        // the hull at the fixed ground-rub rate.
                        if (!verticalFace)
                            rub_dps = heli::kGroundRubDamagePerSecond;
                    }
                    if (which == 0) {
                        state.x = previous;
                        if (verticalFace && std::fabs(state.vx) > 0.35F)
                            scraped = true;
                        state.vx = 0.0F;
                    } else {
                        state.y = previous;
                        if (verticalFace && std::fabs(state.vy) > 0.35F)
                            scraped = true;
                        state.vy = 0.0F;
                    }
                } else {
                    // Vertical contacts (belly or rotor on terrain) spark; a hard
                    // one (|vz| > 0.35) counts as a crash whose damage scales with
                    // the impact speed. A soft touchdown stays free, absorbed by
                    // the gear.
                    state.z = previous;
                    if (std::fabs(state.vz) > 0.35F) {
                        contact_pos = Vec3{state.x, state.y,
                                           state.z - heli::kHeight * 0.5F};
                        contact_valid = true;
                        rub_dps = heli::kGroundRubDamagePerSecond;
                        scraped = true;
                    }
                    state.vz = 0.0F;
                }
                return;
            }
            previous = value;
        }
    };
    axis(0, newX);
    axis(1, newY);
    axis(2, newZ);
    // A hull already embedded in a wall never gets a moving axis contact:
    // every step starts blocked and is reverted to the same blocked point.
    // Keep the proximity alarm and apply crash damage even at zero speed.
    if (blocked(state.x, state.y, state.z, state.yaw)) {
        scraped = true;
        contact_pos = Vec3{state.x, state.y,
                           state.z - heli::kHeight * 0.5F};
        contact_valid = true;
        state.vx = 0.0F;
        state.vy = 0.0F;
        state.vz = 0.0F;
    }
    return scraped;
}

float Helicopters::ground_clearance() const {
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const float rx = -fy, ry = fx;
    const float offsets[5][2] = {{0.0F, 0.0F}, {5.71051F, 0.0F}, {-5.71051F, 0.0F},
                                 {0.0F, 3.21217F}, {0.0F, -3.21217F}};
    float clearance = 62.0F;
    for (const auto& offset : offsets) {
        const float x = state.x + fx * offset[0] + rx * offset[1];
        const float y = state.y + fy * offset[0] + ry * offset[1];
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        if (ix < 0 || iy < 0 || ix >= VoxelMap::SX || iy >= VoxelMap::SY)
            return 0.0F;
        clearance = std::min(clearance, static_cast<float>(w.map.get_z(ix, iy)) - state.z);
    }
    return std::max(0.0F, clearance);
}

Vec3 Helicopters::seat_position(int seat) const {
    float forward, side, up;
    heli::SeatOffset(seat, forward, side, up);
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    return Vec3{state.x + fx * forward - fy * side,
                state.y + fy * forward + fx * side,
                state.z + up};
}

float Helicopters::body_distance(const Vec3& at) const {
    return heli::BodyDistance(at, Vec3{state.x, state.y, state.z}, state.yaw);
}

bool Helicopters::grenade_hits(const Vec3& at) const {
    if (!present || !heli::Finite(at)) return false;
    if (body_distance(at) <= 0.6F) return true;
    // Main-rotor disk.
    const float dx = at.x - state.x, dy = at.y - state.y;
    const float dz = at.z - (state.z - heli::kRotorHeight);
    return dx * dx + dy * dy <= heli::kRotorRadius * heli::kRotorRadius &&
           std::fabs(dz) <= heli::kRotorHalfThickness + 0.3F;
}

bool Helicopters::ray_hits(const Vec3& origin, const Vec3& dir, float reach,
                           Vec3* hit) const {
    if (!present || !heli::Finite(origin) || !heli::Finite(dir)) return false;
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const Vec3 bodyCentre{state.x + fx * heli::kCollisionOffset,
                          state.y + fy * heli::kCollisionOffset, state.z};
    const float bodyLower[3] = {-heli::kHalfLength, -heli::kHalfWidth, -heli::kHeight};
    const float bodyUpper[3] = {heli::kHalfLength, heli::kHalfWidth, 0.12F};
    float distance = reach;
    bool found = heli::RayBox(origin, dir, bodyCentre, state.yaw, bodyLower, bodyUpper,
                              reach, distance);
    const Vec3 rotorCentre{state.x, state.y, state.z - heli::kRotorHeight};
    const float rotorLower[3] = {-heli::kRotorRadius, -heli::kRotorRadius,
                                 -heli::kRotorHalfThickness};
    const float rotorUpper[3] = {heli::kRotorRadius, heli::kRotorRadius,
                                 heli::kRotorHalfThickness};
    float rotorDistance = reach;
    if (heli::RayBox(origin, dir, rotorCentre, state.yaw, rotorLower, rotorUpper,
                     reach, rotorDistance) && (!found || rotorDistance < distance)) {
        distance = rotorDistance;
        found = true;
    }
    if (found && hit) *hit = Add(origin, Mul(dir, distance));
    return found;
}

bool Helicopters::hull_burst(const Vec3& origin, const Vec3& dir,
                              float reach, bool skipOrigin, Vec3& burstAt,
                              double& burstIn) const {
    if (!present || (skipOrigin && grenade_hits(origin))) return false;
    Vec3 hit;
    if (!ray_hits(origin, dir, reach, &hit)) return false;
    burstAt = hit;
    burstIn = Length(Sub(hit, origin)) / nade::kRocketSpeed;
    return true;
}

void Helicopters::collide_players() {
    if (!present) return;
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const float rx = -fy, ry = fx;
    const float centreX = state.x + fx * heli::kCollisionOffset;
    const float centreY = state.y + fy * heli::kCollisionOffset;
    const float hl = heli::kHalfLength + kPlayerRadius;
    const float hw = heli::kHalfWidth + kPlayerRadius;
    const float zLow = -heli::kHeight - kPlayerRadius;
    const float zHigh = 0.12F + kPlayerRadius;
    for (auto& pp : w.players) {
        if (!pp || !pp->alive || mounted(pp->id)) continue;
        const Vec3 at{pp->body.pos.x, pp->body.pos.y, pp->body.pos.z};
        // The rotor disk is solid as well: a body caught under the
        // blades is pushed clear of the disk's plane, away from the
        // hub (world Z grows down, so below the disk is +Z).
        const float rdx = at.x - state.x, rdy = at.y - state.y;
        const float rdz = at.z - (state.z - heli::kRotorHeight);
        const float diskR = heli::kRotorRadius + kPlayerRadius;
        const float diskZ = heli::kRotorHalfThickness + kPlayerRadius;
        if (rdx * rdx + rdy * rdy <= diskR * diskR &&
            std::fabs(rdz) <= diskZ) {
            pp->body.pos.z += (rdz >= 0.0F ? 1.0F : -1.0F) * (diskZ - std::fabs(rdz));
            pp->body.eye = pp->body.pos;
            send_position(*pp, pp->body.pos);
            continue;
        }
        const float dx = at.x - centreX, dy = at.y - centreY;
        const float along = dx * fx + dy * fy;
        const float side = dx * rx + dy * ry;
        const float z = at.z - state.z;
        if (along < -hl || along > hl || side < -hw || side > hw ||
            z < zLow || z > zHigh)
            continue;
        const float pens[6] = {along + hl, hl - along, side + hw, hw - side,
                              z - zLow, zHigh - z};
        int axis = 0;
        for (int i = 1; i < 6; ++i)
            if (pens[i] < pens[axis]) axis = i;
        float pushAlong = 0.0F, pushSide = 0.0F, pushZ = 0.0F;
        switch (axis) {
            case 0: pushAlong = -pens[0]; break;
            case 1: pushAlong = pens[1]; break;
            case 2: pushSide = -pens[2]; break;
            case 3: pushSide = pens[3]; break;
            case 4: pushZ = -pens[4]; break;
            default: pushZ = pens[5]; break;
        }
        const Vec3 push{fx * pushAlong + rx * pushSide,
                       fy * pushAlong + ry * pushSide, pushZ};
        pp->body.pos = Add(pp->body.pos, push);
        pp->body.eye = pp->body.pos;
        const float speed = Length(push);
        if (speed > 0.0001F) {
            const Vec3 dir = Mul(push, 1.0F / speed);
            const float inward = Dot(pp->body.vel, dir);
            if (inward < 0.0F)
                pp->body.vel = Sub(pp->body.vel, Mul(dir, inward));
        }
        // Tell the pushed player where the hull put them: without this the
        // client's next PositionData would simply walk back inside.
        send_position(*pp, pp->body.pos);
    }
}

void Helicopters::hit_packet(Player& p, int value) {
    if (value >= kMelee || p.tool != kToolWeapon || p.gun.is_empty(w.world_time))
        return;
    if (p.gun.armory >= 0 && training::armory::kWeapons[p.gun.armory].rocket)
        return;
    int amount = p.gun.spec().damage[value] + w.gun_damage_bonus(p, p.gun.type);
    if (p.gun.silenced) amount = (amount * 9) / 10;
    hit_by(p, amount);
}

void Helicopters::hit_by(Player& shooter, int amount) {
    if (!present || amount <= 0 || !shooter.alive || shooter.tool != kToolWeapon ||
        mounted(shooter.id))
        return;
    // As for ordinary player HitPackets, the client's local ray is the hit
    // test. Re-casting here with the unspread server orientation would reject
    // legitimate pellet and third-person hits. Keep only the authoritative
    // weapon/range checks; the map and the aircraft hull stay client-side.
    const Vec3 origin{shooter.body.pos.x, shooter.body.pos.y, shooter.body.pos.z};
    if (!heli::Finite(origin) || body_distance(origin) > 256.0F) return;
    last_attacker = shooter.id;
    damage(static_cast<float>(amount), &shooter);
}

void Helicopters::blast(const Vec3& at, float scale, float reachScale, Player* owner) {
    if (!present) return;
    const Vec3 centre{state.x, state.y, state.z - heli::kHeight * 0.5F};
    const float amount = nade::blast_damage(&w.phys_map, at, centre, scale, reachScale);
    if (static_cast<int>(amount) <= 0) return;
    if (owner) last_attacker = owner->id;
    damage(amount, owner, &at);
}

void Helicopters::damage(float amount, Player* attacker, const Vec3* fxAt) {
    if (!present || amount <= 0.0F) return;
    if (attacker) last_attacker = attacker->id;
    // Impact sparks wherever the damage lands, whatever the source (bullets,
    // blasts, rubbing). A pending scrape keeps its own precise position.
    if (fxAt && heli::Finite(*fxAt)) {
        contact_pos = *fxAt;
        contact_valid = true;
    } else if (!contact_valid) {
        contact_pos = Vec3{state.x, state.y, state.z - heli::kHeight * 0.5F};
        contact_valid = true;
    }
    state.health = std::max(0.0F, state.health - amount);
    if (state.health <= 0.0F) queue_explosion();
}

void Helicopters::queue_explosion() {
    if (!present) return;
    present = false;
    respawn_at = w.world_time + 10.0;
    int ownerId = last_attacker;
    if (ownerId < 0 || ownerId >= static_cast<int>(w.players.size()) ||
        !w.players[static_cast<size_t>(ownerId)])
        ownerId = seats[0] >= 0 ? seats[0] : seats[1];

    Grenade g{};
    g.owner = ownerId;
    g.team = 0;
    if (ownerId >= 0 && ownerId < static_cast<int>(w.players.size()) &&
        w.players[static_cast<size_t>(ownerId)])
        g.team = w.players[static_cast<size_t>(ownerId)]->team;
    g.pos = Vec3{state.x, state.y, state.z - heli::kHeight * 0.5F};
    g.explode_at = w.world_time;
    g.rocket = true;
    g.helicopter = true;
    g.blast_scale = 2.0F; // twice the RPG's damage and reach
    w.grenades.push_back(g);

    // Release every seat before the blast. Survivors resume ordinary physics
    // next tick instead of remaining mounted to an invisible, destroyed hull.
    for (size_t i = 0; i < seats.size(); ++i) {
        const int id = seats[i];
        seats[i] = heli::kNoPlayer;
        if (id < 0 || id >= static_cast<int>(w.players.size()) ||
            !w.players[static_cast<size_t>(id)])
            continue;
        Player& p = *w.players[static_cast<size_t>(id)];
        p.primary = false;
        p.secondary = false;
        p.input = physics::Input{};
        p.body.vel = Vec3{state.vx, state.vy, state.vz};
        p.body.airborne = true;
    }
    broadcast_state(true);

    // No client predicted this server-owned explosion. Sub 13 plays the RPG
    // visual family at twice its radius; the authoritative damage and block
    // removal remain in Server::explode above.
    ByteWriter bw;
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(13); // HelicopterExplosion
    bw.write_vec(g.pos);
    bw.write_f32(2.0F);
    w.broadcast(bw, true);
    w.log("Mi-24V destroyed, respawn in 10 s");
}

void Helicopters::write_state(ByteWriter& bw) const {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(11); // HelicopterState, extended Mi-24V snapshot
    bw.write_u8(present ? 1 : 0);
    bw.write_f32(state.x);
    bw.write_f32(state.y);
    bw.write_f32(state.z);
    bw.write_f32(state.vx);
    bw.write_f32(state.vy);
    bw.write_f32(state.vz);
    bw.write_f32(state.yaw);
    bw.write_f32(state.rotor);
    for (const int seat : seats)
        bw.write_u8(seat < 0 ? 255 : static_cast<uint8_t>(seat));
    bw.write_f32(state.clearance);
    bw.write_f32(state.gear);
    bw.write_f32(state.health);
    bw.write_f32(state.rotorAngle);
    bw.write_f32(state.tailRotorAngle);
    bw.write_f32(state.yawRate);
    bw.write_u8(static_cast<uint8_t>(std::max(0, std::min(255, minigun_ammo))));
    bw.write_u8(static_cast<uint8_t>(std::max(0, std::min(255, minigun_reserve))));
    bw.write_u8(reload_at >= 0.0 ? 1 : 0);
}

void Helicopters::send_full(Player& p) {
    if (p.ext_ztalkah < 2) return;
    ByteWriter bw;
    write_state(bw);
    if (p.loading) p.saved.push_back(bw.data);
    else w.send(p, bw, true);
}

void Helicopters::broadcast_state(bool reliable) {
    ByteWriter bw;
    write_state(bw);
    for (auto& pp : w.players) {
        if (!pp || pp->ext_ztalkah < 2) continue;
        Player& p = *pp;
        if (p.loading) {
            if (reliable) p.saved.push_back(bw.data);
        } else {
            w.send(p, bw, reliable);
        }
    }
}

void Helicopters::broadcast_shot(const Vec3& origin, const Vec3& end, float soundRadius) {
    ByteWriter bw;
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(12); // HelicopterMinigunShot
    bw.write_vec(origin);
    bw.write_vec(end);
    bw.write_f32(soundRadius);
    for (auto& pp : w.players) {
        if (pp && pp->ext_ztalkah >= 2 && !pp->loading)
            w.send(*pp, bw, false);
    }
}

void Helicopters::broadcast_contact(const Vec3& pos) {
    ByteWriter bw;
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(14); // HelicopterContact
    bw.write_vec(pos);
    for (auto& pp : w.players) {
        if (pp && pp->ext_ztalkah >= 2 && !pp->loading)
            w.send(*pp, bw, false);
    }
}

void Helicopters::fire_minigun(Player& pilot, const Vec3& muzzle,
                               const Vec3& sight, const Vec3& dir) {
    const auto& spec = training::armory::Spec(minigun_weapon, 5);
    // The impact follows the crosshair: the ray is cast from the sighted
    // camera's origin, not from the muzzle (the muzzle's parallel ray
    // would land off the crosshair by the camera-to-muzzle offset).
    const float reach = StraightMapReach(w.map, sight, dir, 256.0F);
    Vec3 end = Add(sight, Mul(dir, reach));

    // The round bites the block it lands on, like any live gun: a
    // sub-reach raycast means the tracer stopped on solid ground.
    if (reach < 256.0F) {
        const Vec3 hitAt = Add(sight, Mul(dir, reach + 0.1F));
        const int bx = static_cast<int>(std::floor(hitAt.x));
        const int by = static_cast<int>(std::floor(hitAt.y));
        const int bz = static_cast<int>(std::floor(hitAt.z));
        if (VoxelMap::valid(bx, by, bz) && w.map.solid(bx, by, bz)) {
            std::vector<Cell> removed;
            w.map.destroy_point(bx, by, bz, &removed);
            w.touched(removed, false);
            ByteWriter bw;
            bw.write_u8(static_cast<uint8_t>(PacketId::BlockAction));
            bw.write_u8(static_cast<uint8_t>(pilot.id));
            bw.write_u8(static_cast<uint8_t>(kDestroyBlock));
            bw.write_i32(bx);
            bw.write_i32(by);
            bw.write_i32(bz);
            w.broadcast(bw, true);
        }
    }

    Player* victim = nullptr;
    float victimAlong = reach;
    for (auto& pp : w.players) {
        if (!pp || !pp->alive || pp.get() == &pilot || mounted(pp->id)) continue;
        const Vec3 centre{pp->body.pos.x, pp->body.pos.y, pp->body.pos.z - 1.0F};
        const Vec3 relative = Sub(centre, sight);
        const float along = Dot(relative, dir);
        if (along <= 0.0F || along >= victimAlong) continue;
        const Vec3 closest = Add(sight, Mul(dir, along));
        const Vec3 delta = Sub(centre, closest);
        if (Dot(delta, delta) > 0.85F * 0.85F) continue;
        victim = pp.get();
        victimAlong = along;
    }
    if (victim) {
        end = Add(sight, Mul(dir, victimAlong));
        int amount = spec.damage[kTorso];
        if (w.containers)
            amount = w.containers->absorb(victim->id, amount, kTorso);
        w.hit(*victim, amount, &pilot, kWeaponKill);
    }
    // The tracer runs from the rendered barrel tip to the crosshair's
    // impact, so it converges on the viseur on screen.
    broadcast_shot(muzzle, end, spec.sound_radius);
}

void Helicopters::update_minigun(Player& pilot) {
    if (minigun_weapon < 0 || !present) return;
    const auto& spec = training::armory::Spec(minigun_weapon, 5);
    const double now = w.world_time;
    // The aircraft's minigun is belt-fed for the whole sortie: no reload,
    // no count-down, the snapshot keeps reporting a full belt. The gun
    // answers the left click only inside the sighted camera (right mouse
    // held, the aim camera); outside it the same click fires the wing
    // rockets instead.
    if (!pilot.primary || !pilot.secondary || now < next_shot)
        return;
    // Under 10 blocks of clearance the nose gun stays silent: firing would
    // dig the rounds into the ground right under the aircraft.
    if (state.clearance < heli::kAimGroundClearance)
        return;

    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const Vec3 fallback{fx, fy, 0.0F};
    // The gun never climbs above the hull's own horizon (the aircraft
    // has no pitch, so the horizon is the world's level plane): the
    // shared clamp keeps the rendered barrel and the tracers level too.
    Vec3 dir = heli::ClampAimAtHorizon(Normalized(pilot.body.ori, fallback));
    // Near the ground (under 10 blocks of clearance) the gun may not be
    // aimed into the terrain: the shot is pinned to the horizon as well.
    dir = heli::ClampAimAboveGround(dir, state.clearance);
    // The muzzle is the barrel tip of the nose-mounted gun: the mount in
    // the same yaw-about-the-mast frame the client renders (shared
    // helper), plus the gun's own barrel length along the aim on all
    // three axes, so the tracer and the flash start exactly where the
    // rendered barrel ends.
    const Vec3 pos{state.x, state.y, state.z};
    const Vec3 mount = heli::MinigunMountWorld(pos, state.yaw);
    const Vec3 muzzle{mount.x + dir.x * heli::kMinigunLength,
                      mount.y + dir.y * heli::kMinigunLength,
                      mount.z + dir.z * heli::kMinigunLength};
    // The impact follows the crosshair: the sighted camera's own ray,
    // cast from the aim camera's origin (shared helper, ApplyCamera's
    // aim-mode offsets), so the tracer converges on the viseur.
    const Vec3 sight = heli::AimSightOrigin(pos, state.yaw);
    fire_minigun(pilot, muzzle, sight, dir);
    next_shot = now + spec.delay;
}

void Helicopters::update_rockets(Player& pilot) {
    if (!present) return;
    const double now = w.world_time;
    // The left click outside the sighted camera (no right mouse held)
    // fires the wing pods, alternating sides, one rocket every 0.8 s.
    // Inside the sighted camera the same click feeds the nose minigun.
    if (!pilot.primary || pilot.secondary || now < next_rocket)
        return;
    // Wing pods need ten clear blocks below the hull. This gate is only
    // for the helicopter's own rockets, never for a player's RPG.
    if (state.clearance < heli::kAimGroundClearance)
        return;
    fire_rocket(pilot, rocket_side);
    rocket_side ^= 1;
    next_rocket = now + heli::kRocketIntervalSeconds;
}

void Helicopters::fire_rocket(Player& pilot, int side) {
    // The pod under the outer wing: body-frame offset from the mast foot
    // rotated by the hull's yaw. The rocket leaves along the hull's own
    // forward, not toward the pilot's aim.
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    float fwd, sideOff, up;
    heli::RocketPodOffset(side, fwd, sideOff, up);
    const Vec3 origin{state.x + fx * fwd - fy * sideOff,
                      state.y + fy * fwd + fx * sideOff,
                      state.z - up};
    const Vec3 dir{fx, fy, 0.0F};
    // Book the burst now, exactly where the wire's rocket will land: the
    // same flight every client draws (rocket_impact, a block a tick).
    std::vector<nade::Ball> balls;
    const std::vector<nade::Ball>* ballList = nullptr;
    if (w.bosses) {
        balls = w.bosses->balls();
        ballList = &balls;
    }
    const nade::RocketImpact at = nade::rocket_impact(&w.phys_map, origin, dir, ballList);
    Grenade g{};
    g.owner = pilot.id;
    g.team = pilot.team;
    // Book a hull crossing before the map impact. A pod rocket ignores
    // its own airframe only when its origin starts inside that hull.
    Vec3 burstAt = at.pos;
    double burstIn = at.t;
    hull_burst(origin, dir, at.t * nade::kRocketSpeed + 0.5F, true,
               burstAt, burstIn);
    g.pos = burstAt;
    g.explode_at = w.world_time + burstIn;
    g.rocket = true;
    w.grenades.push_back(g);
    // Fuse -2 identifies a wing-pod launch on the wire. Clients use it
    // to disarm only this rocket's own-hull collision until it exits.
    // Player/RPG launches keep fuse -1 and always collide with hulls.
    ByteWriter bw;
    bw.write_u8(static_cast<uint8_t>(PacketId::GrenadePacket));
    bw.write_u8(static_cast<uint8_t>(pilot.id));
    bw.write_f32(-2.0F);
    bw.write_vec(origin);
    bw.write_vec(dir);
    w.broadcast(bw, false);
}

void Helicopters::send_position(Player& p, const Vec3& at) {
    ByteWriter bw;
    bw.write_u8(static_cast<uint8_t>(PacketId::PositionData));
    bw.write_u8(static_cast<uint8_t>(p.id));
    bw.write_vec(at);
    w.send(p, bw, true);
}

void Helicopters::use(Player& p, int requestedSeat) {
    if (!present || state.health <= 0.0F || p.ext_ztalkah < 2 || !p.alive ||
        !p.playing() || p.zombie)
        return;
    if (requestedSeat != heli::kLeaveSeat &&
        (requestedSeat < 0 || requestedSeat >= heli::kSeatCount)) return;
    const int current = seat_of(p.id);
    if (current >= 0) {
        if (requestedSeat == heli::kLeaveSeat) dismount(p, current);
        return;
    }
    if (requestedSeat == heli::kLeaveSeat) return;
    if (w.containers && w.containers->action_active(p.id)) {
        w.system_chat("Finish the current action before boarding.", p.id);
        return;
    }
    if (body_distance(p.body.pos) > heli::kBoardReach) {
        w.system_chat("Move closer to the helicopter.", p.id);
        return;
    }
    const int seat = requestedSeat;
    if (seats[seat] != heli::kNoPlayer) {
        w.system_chat(seat == 0 ? "The pilot seat is already occupied."
                                : "The passenger seat is already occupied.", p.id);
        return;
    }

    seats[seat] = p.id;
    p.body.pos = seat_position(seat);
    p.body.eye = p.body.pos;
    p.body.vel = Vec3{};
    p.body.crouching = false;
    p.input = physics::Input{};
    p.primary = false;
    p.secondary = false;
    p.gun.set_shoot(false, w.world_time);
    p.tool = kToolFists;
    ByteWriter tool;
    tool.write_u8(static_cast<uint8_t>(PacketId::SetTool));
    tool.write_u8(static_cast<uint8_t>(p.id));
    tool.write_u8(static_cast<uint8_t>(kToolFists));
    w.broadcast(tool, true);
    ByteWriter weapon;
    weapon.write_u8(static_cast<uint8_t>(PacketId::WeaponInput));
    weapon.write_u8(static_cast<uint8_t>(p.id));
    weapon.write_u8(0);
    w.broadcast(weapon, true);
    send_position(p, p.body.pos);
    broadcast_state(true);
    const bool pilotOccupied = seats[0] != heli::kNoPlayer;
    w.system_chat(seat == 1 && pilotOccupied
                      ? "Passenger seat: use the pie menu to leave."
                      : "Pilot: WASD, Space/Ctrl, Shift for sprint, right click to aim (left click fires the M134), left click out of aim fires the wing rockets. Use the pie menu to leave.",
                  p.id);
}

bool Helicopters::dismount(Player& p, int seat) {
    // No speed or altitude gate: a pilot may leave in flight or while the
    // hull is pinned against a wall. Every candidate is outside the rotor,
    // above it, or below the hull, and the whole player body must fit.
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const float rx = -fy, ry = fx;
    const float seatForward = seat == 0 ? heli::kPilotForward : heli::kPassengerForward;
    const float seatUp = seat == 0 ? -heli::kPilotEyeAboveMast
                                   : -heli::kPassengerEyeAboveMast;
    const float outside = heli::kRotorRadius + 2.0F;
    struct ExitCandidate { float forward, side, up; };
    const ExitCandidate candidates[] = {
        {seatForward, outside, seatUp}, {seatForward, -outside, seatUp},
        {seatForward, outside, 0.0F},   {seatForward, -outside, 0.0F},
        {seatForward, outside, 2.0F},   {seatForward, -outside, 2.0F},
        {outside, 0.0F, seatUp},        {-outside, 0.0F, seatUp},
        {outside, 0.0F, 0.0F},          {-outside, 0.0F, 0.0F},
        {outside, 0.0F, 2.0F},          {-outside, 0.0F, 2.0F},
        {seatForward, 0.0F, -heli::kRotorHeight - 4.0F},
        {seatForward, 0.0F, heli::kHeight + 2.0F}
    };
    const float corners[2] = {-0.45F, 0.45F};
    const float probes[5] = {-1.35F, -0.45F, 0.45F, 1.35F, 2.25F};

    for (const auto& candidate : candidates) {
        const float x = state.x + fx * candidate.forward + rx * candidate.side;
        const float y = state.y + fy * candidate.forward + ry * candidate.side;
        const float z = state.z + candidate.up;
        if (z - 1.35F < 0.0F || z + 2.25F >= 64.0F) continue;

        bool clear = true;
        for (const float ox : corners) {
            for (const float oy : corners) {
                for (const float oz : probes) {
                    if (physics::clip_box(w.phys_map, x + ox, y + oy, z + oz)) {
                        clear = false;
                        break;
                    }
                }
                if (!clear) break;
            }
            if (!clear) break;
        }
        if (!clear) continue;

        seats[seat] = heli::kNoPlayer;
        p.body.pos = Vec3{x, y, z};
        p.body.eye = p.body.pos;
        p.body.vel = Vec3{};
        p.body.airborne = true;
        p.body.crouching = false;
        p.input = physics::Input{};
        p.primary = false;
        p.secondary = false;
        p.gun.set_shoot(false, w.world_time);
        send_position(p, p.body.pos);
        broadcast_state(true);
        return true;
    }

    w.system_chat("No clear exit around the helicopter; move away from the wall.", p.id);
    return false;
}

void Helicopters::remove_player(int player) {
    const int seat = seat_of(player);
    if (seat < 0) return;
    seats[seat] = heli::kNoPlayer;
    if (player >= 0 && player < static_cast<int>(w.players.size()) &&
        w.players[static_cast<size_t>(player)]) {
        w.players[static_cast<size_t>(player)]->primary = false;
        w.players[static_cast<size_t>(player)]->secondary = false;
    }
    broadcast_state(true);
}

void Helicopters::cleanup_players() {
    for (const int id : seats) {
        if (id < 0) continue;
        const bool gone = id >= static_cast<int>(w.players.size()) ||
                          !w.players[static_cast<size_t>(id)] ||
                          !w.players[static_cast<size_t>(id)]->alive ||
                          !w.players[static_cast<size_t>(id)]->playing();
        if (gone) remove_player(id);
    }
}

void Helicopters::sync_full_sends() {
    for (size_t i = 0; i < full_sent.size() && i < w.players.size(); ++i) {
        auto& pp = w.players[i];
        if (!pp) {
            full_sent[i] = false;
            continue;
        }
        Player& p = *pp;
        if (p.ext_ztalkah >= 2 && !full_sent[i]) {
            send_full(p);
            full_sent[i] = true;
        }
    }
}

void Helicopters::on_tick(Host&) {
    sync_full_sends();
    cleanup_players();
    if (!present) {
        if (respawn_at >= 0.0 && w.world_time >= respawn_at) {
            reset_aircraft();
            if (present) {
                w.log("Mi-24V respawn: %.1f %.1f %.1f", state.x, state.y, state.z);
                broadcast_state(true);
            } else {
                respawn_at = w.world_time + 10.0; // no clear pad yet, retry
                w.log("Mi-24V respawn delayed: pad at 256 181 still blocked");
            }
        }
        return;
    }
    const float dt = static_cast<float>(kTick);
    state.clearance = ground_clearance();
    heli::Input input;
    input.yaw = state.yaw;
    input.occupied = seats[0] >= 0 || seats[1] >= 0;
    Player* pilot = nullptr;
    if (seats[0] >= 0 && w.players[seats[0]]) {
        Player& p = *w.players[seats[0]];
        if (!p.alive || !p.playing()) {
            remove_player(p.id);
        } else {
            pilot = &p;
            input.piloted = true;
            input.forward = (p.input.mf ? 1.0F : 0.0F) - (p.input.mb ? 1.0F : 0.0F);
            input.strafe = (p.input.mr ? 1.0F : 0.0F) - (p.input.ml ? 1.0F : 0.0F);
            input.lift = (p.input.jump ? 1.0F : 0.0F) - (p.input.crouch ? 1.0F : 0.0F);
            input.sprint = p.input.sprint;
            input.aiming = p.secondary; // right mouse: the pilot sights in
            const float horizontalAim = std::sqrt(p.body.ori.x * p.body.ori.x +
                                                  p.body.ori.y * p.body.ori.y);
            if (horizontalAim > 0.05F) {
                const float yaw = std::atan2(p.body.ori.y, p.body.ori.x);
                input.yaw = std::isfinite(yaw) ? yaw : state.yaw;
            }
        }
    }

    const float oldX = state.x, oldY = state.y, oldZ = state.z;
    heli::Step(state, input, dt);
    // The burn drain inside Step can bring the hull to zero HP with no
    // attacker at all: the wreck must explode, not settle on the ground.
    if (present && state.health <= 0.0F) {
        queue_explosion();
        return;
    }
    // Speed that actually carried the hull into this tick's contact: read it
    // AFTER Step but BEFORE move_collided zeroes the blocked axis. Reading it
    // before Step used last tick's post-collision speed (~0 on a sustained
    // scrape), so contact damage stayed pinned at the 500 HP/s floor instead
    // of scaling up to 1900 HP/s with the impact speed.
    const float preSpeed = std::sqrt(state.vx * state.vx + state.vy * state.vy +
                                      state.vz * state.vz);
    const bool scraped = move_collided(oldX, oldY, oldZ);
    const float dps = scraped ? heli::ContactDamagePerSecond(preSpeed) : rub_dps;
    if (dps > 0.0F)
        damage(dps * dt, nullptr);
    // Throttled to 10 Hz; a pending contact is kept until it is sent.
    if (contact_valid && w.world_time >= next_contact_fx) {
        broadcast_contact(contact_pos);
        next_contact_fx = w.world_time + 0.10;
        contact_valid = false;
    }
    collide_players();
    // Rocket hull crossings are booked when the round is launched. Do not
    // test g.pos here: it is the future impact point, not the rocket's
    // current position, and testing it would detonate the round immediately.
    state.clearance = ground_clearance();
    if (pilot && present) update_minigun(*pilot);
    if (pilot && present) update_rockets(*pilot);

    for (size_t i = 0; i < seats.size(); ++i) {
        const int id = seats[i];
        if (id < 0 || !w.players[id]) continue;
        Player& p = *w.players[id];
        if (!p.alive) {
            remove_player(id);
            continue;
        }
        p.body.pos = seat_position(static_cast<int>(i));
        p.body.eye = p.body.pos;
        p.body.vel = Vec3{};
    }

    if (w.world_time >= next_send) {
        broadcast_state(false);
        next_send = w.world_time + 0.05;
    }
}

} // namespace feature
} // namespace host
