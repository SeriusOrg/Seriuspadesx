#include "Helicopters.h"

#include "Containers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace host {
namespace feature {
namespace {
namespace heli = ::training::helicopter;

float Dot2(float ax, float ay, float bx, float by) {
    return ax * bx + ay * by;
}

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

bool Finite(const Vec3& a) {
    return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z);
}

// Slab test in the aircraft's local frame. The rotor is deliberately a thin
// square rather than a costly mesh: it is a simplified hit hull, not a second
// flight model.
bool RayBox(const Vec3& origin, const Vec3& dir, const Vec3& centre,
            float yaw, const float lower[3], const float upper[3],
            float reach, float& hitDistance) {
    const float fx = std::cos(yaw), fy = std::sin(yaw);
    const float rx = -fy, ry = fx;
    const Vec3 delta = Sub(origin, centre);
    const float o[3] = {Dot2(delta.x, delta.y, fx, fy),
                        Dot2(delta.x, delta.y, rx, ry), delta.z};
    const float d[3] = {Dot2(dir.x, dir.y, fx, fy),
                        Dot2(dir.x, dir.y, rx, ry), dir.z};
    float nearT = 0.0F, farT = reach;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::fabs(d[axis]) < 0.000001F) {
            if (o[axis] < lower[axis] || o[axis] > upper[axis]) return false;
            continue;
        }
        float a = (lower[axis] - o[axis]) / d[axis];
        float b = (upper[axis] - o[axis]) / d[axis];
        if (a > b) std::swap(a, b);
        nearT = std::max(nearT, a);
        farT = std::min(farT, b);
        if (nearT > farT) return false;
    }
    if (farT < 0.0F || nearT > reach) return false;
    hitDistance = nearT;
    return true;
}
} // namespace

void Helicopters::on_start(Host& h) {
    (void)h;
    seats = {heli::kNoPlayer, heli::kNoPlayer};
    full_sent.fill(false);
    state = heli::State{};
    present = find_pad();
    next_send = w.world_time;
    next_shot = 0.0;
    reload_at = -1.0;
    last_attacker = -1;
    minigun_weapon = -1;
    for (int i = 0; i < training::armory::kWeaponCount; ++i) {
        if (std::strcmp(training::armory::kWeapons[i].name, "M134Minigun") == 0) {
            minigun_weapon = i;
            break;
        }
    }
    const auto& spec = training::armory::Spec(minigun_weapon < 0 ? 0 : minigun_weapon, 5);
    minigun_ammo = spec.clip;
    minigun_reserve = spec.stock;
    if (present) {
        w.log("Mi-24V pad: %.1f %.1f %.1f", state.x, state.y, state.z);
    } else {
        w.log("Mi-24V: no clear pad within 14 blocks of the map centre");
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
    constexpr int kCentre = 256;
    constexpr int kSearchRadius = 14;
    constexpr int kMargin = 12;
    int bestX = 0, bestY = 0, bestZ = 0;
    int bestDistance = std::numeric_limits<int>::max();

    for (int dx = -kSearchRadius; dx <= kSearchRadius; ++dx) {
        for (int dy = -kSearchRadius; dy <= kSearchRadius; ++dy) {
            const int x = kCentre + dx;
            const int y = kCentre + dy;
            const int ground = w.map.get_z(x, y);
            if (ground <= 0 || ground >= 62) continue;
            const int centreX = x + 1;
            bool clear = true;
            for (int mx = -kMargin; mx <= kMargin && clear; ++mx) {
                for (int my = -kMargin; my <= kMargin && clear; ++my) {
                    const int px = centreX + mx;
                    const int py = y + my;
                    if (px < 0 || px >= VoxelMap::SX || py < 0 || py >= VoxelMap::SY) {
                        clear = false;
                        break;
                    }
                    const int z = w.map.get_z(px, py);
                    if (z <= 0 || z >= 62 || std::abs(z - ground) > 1) {
                        clear = false;
                        break;
                    }
                    for (int air = 1; air <= 14; ++air) {
                        if (w.map.solid(px, py, std::max(0, z - air))) {
                            clear = false;
                            break;
                        }
                    }
                    if (!clear) break;
                }
            }
            if (!clear) continue;
            const int distance = dx * dx + dy * dy;
            if (distance < bestDistance) {
                bestDistance = distance;
                bestX = x;
                bestY = y;
                bestZ = ground;
            }
        }
    }

    if (bestDistance == std::numeric_limits<int>::max()) return false;
    state.x = static_cast<float>(bestX) + 0.5F;
    state.y = static_cast<float>(bestY) + 0.5F;
    state.z = static_cast<float>(bestZ) - 0.05F;
    state.yaw = 0.0F;
    state.clearance = 0.05F;
    return !blocked(state.x, state.y, state.z, state.yaw);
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
                    if (which == 0) {
                        state.x = previous;
                        scraped = scraped || (verticalFace && std::fabs(state.vx) > 0.35F);
                        state.vx = 0.0F;
                    } else {
                        state.y = previous;
                        scraped = scraped || (verticalFace && std::fabs(state.vy) > 0.35F);
                        state.vy = 0.0F;
                    }
                } else {
                    // Horizontal contacts, including the belly, are absorbed by
                    // the gear and never inflict scraping damage.
                    state.z = previous;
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
    return scraped;
}

float Helicopters::ground_clearance() const {
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const float rx = -fy, ry = fx;
    const float offsets[5][2] = {{0.0F, 0.0F}, {8.0F, 0.0F}, {-8.0F, 0.0F},
                                 {0.0F, 4.5F}, {0.0F, -4.5F}};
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
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const float rx = -fy, ry = fx;
    const float dx = at.x - (state.x + fx * heli::kCollisionOffset);
    const float dy = at.y - (state.y + fy * heli::kCollisionOffset);
    const float along = Dot2(dx, dy, fx, fy);
    const float side = Dot2(dx, dy, rx, ry);
    const float closestAlong = std::max(-heli::kHalfLength,
                                        std::min(heli::kHalfLength, along));
    const float closestSide = std::max(-heli::kHalfWidth,
                                       std::min(heli::kHalfWidth, side));
    const float closestZ = std::max(state.z - heli::kHeight,
                                    std::min(state.z, at.z));
    const float ex = along - closestAlong;
    const float ey = side - closestSide;
    const float ez = at.z - closestZ;
    return std::sqrt(ex * ex + ey * ey + ez * ez);
}

bool Helicopters::ray_hits(const Vec3& origin, const Vec3& dir, float reach,
                           Vec3* hit) const {
    if (!present || !Finite(origin) || !Finite(dir)) return false;
    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const Vec3 bodyCentre{state.x + fx * heli::kCollisionOffset,
                          state.y + fy * heli::kCollisionOffset, state.z};
    const float bodyLower[3] = {-heli::kHalfLength, -heli::kHalfWidth, -heli::kHeight};
    const float bodyUpper[3] = {heli::kHalfLength, heli::kHalfWidth, 0.12F};
    float distance = reach;
    bool found = RayBox(origin, dir, bodyCentre, state.yaw, bodyLower, bodyUpper,
                        reach, distance);
    const Vec3 rotorCentre{state.x, state.y, state.z - heli::kRotorHeight};
    const float rotorLower[3] = {-heli::kRotorRadius, -heli::kRotorRadius,
                                 -heli::kRotorHalfThickness};
    const float rotorUpper[3] = {heli::kRotorRadius, heli::kRotorRadius,
                                 heli::kRotorHalfThickness};
    float rotorDistance = reach;
    if (RayBox(origin, dir, rotorCentre, state.yaw, rotorLower, rotorUpper,
               reach, rotorDistance) && (!found || rotorDistance < distance)) {
        distance = rotorDistance;
        found = true;
    }
    if (found && hit) *hit = Add(origin, Mul(dir, distance));
    return found;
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
    if (!Finite(origin) || body_distance(origin) > 256.0F) return;
    last_attacker = shooter.id;
    damage(static_cast<float>(amount), &shooter);
}

void Helicopters::blast(const Vec3& at, float scale, float reachScale, Player* owner) {
    if (!present) return;
    const Vec3 centre{state.x, state.y, state.z - heli::kHeight * 0.5F};
    const float amount = nade::blast_damage(&w.phys_map, at, centre, scale, reachScale);
    if (static_cast<int>(amount) <= 0) return;
    if (owner) last_attacker = owner->id;
    damage(amount, owner);
}

void Helicopters::damage(float amount, Player* attacker) {
    if (!present || amount <= 0.0F) return;
    if (attacker) last_attacker = attacker->id;
    state.health = std::max(0.0F, state.health - amount);
    if (state.health <= 0.0F) queue_explosion();
}

void Helicopters::queue_explosion() {
    if (!present) return;
    present = false;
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

void Helicopters::fire_minigun(Player& pilot, const Vec3& origin, const Vec3& dir) {
    const auto& spec = training::armory::Spec(minigun_weapon, 5);
    const float reach = StraightMapReach(w.map, origin, dir, 256.0F);
    Vec3 end = Add(origin, Mul(dir, reach));

    Player* victim = nullptr;
    float victimAlong = reach;
    for (auto& pp : w.players) {
        if (!pp || !pp->alive || pp.get() == &pilot || mounted(pp->id)) continue;
        const Vec3 centre{pp->body.pos.x, pp->body.pos.y, pp->body.pos.z - 1.0F};
        const Vec3 relative = Sub(centre, origin);
        const float along = Dot(relative, dir);
        if (along <= 0.0F || along >= victimAlong) continue;
        const Vec3 closest = Add(origin, Mul(dir, along));
        const Vec3 delta = Sub(centre, closest);
        if (Dot(delta, delta) > 0.85F * 0.85F) continue;
        victim = pp.get();
        victimAlong = along;
    }
    if (victim) {
        end = Add(origin, Mul(dir, victimAlong));
        int amount = spec.damage[kTorso];
        if (w.containers)
            amount = w.containers->absorb(victim->id, amount, kTorso);
        w.hit(*victim, amount, &pilot, kWeaponKill);
    }
    broadcast_shot(origin, end, spec.sound_radius);
}

void Helicopters::update_minigun(Player& pilot) {
    if (minigun_weapon < 0 || !present) return;
    const auto& spec = training::armory::Spec(minigun_weapon, 5);
    const double now = w.world_time;
    if (reload_at >= 0.0 && now >= reload_at) {
        const int loaded = std::min(spec.clip - minigun_ammo, minigun_reserve);
        minigun_ammo += loaded;
        minigun_reserve -= loaded;
        reload_at = -1.0;
    }
    if (minigun_ammo <= 0 && minigun_reserve > 0 && reload_at < 0.0)
        reload_at = now + spec.reload_time;
    if (reload_at >= 0.0 || !pilot.primary || minigun_ammo <= 0 || now < next_shot)
        return;

    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const Vec3 fallback{fx, fy, 0.0F};
    const Vec3 dir = Normalized(pilot.body.ori, fallback);
    const Vec3 origin{state.x + fx * 8.5F, state.y + fy * 8.5F, state.z - 2.4F};
    fire_minigun(pilot, origin, dir);
    --minigun_ammo;
    next_shot = now + spec.delay;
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
    w.system_chat(seat == 0
                      ? "Pilot: WASD, Space/Ctrl, Shift for sprint, left click for the M134, right click to aim. Use the pie menu to leave."
                      : "Passenger seat: use the pie menu to leave.", p.id);
}

bool Helicopters::dismount(Player& p, int seat) {
    const float horizontal = std::sqrt(state.vx * state.vx + state.vy * state.vy);
    if (horizontal > 3.0F || std::abs(state.vz) > 3.0F) {
        w.system_chat("Slow down before leaving the helicopter.", p.id);
        return false;
    }

    const float fx = std::cos(state.yaw), fy = std::sin(state.yaw);
    const float rx = -fy, ry = fx;
    const float seatForward = seat == 0 ? heli::kPilotForward : heli::kPassengerForward;
    const float offsets[5][2] = {
        {seatForward, 6.5F}, {seatForward, -6.5F},
        {seatForward + 2.0F, 6.5F}, {seatForward + 2.0F, -6.5F},
        {-10.5F, 0.0F}
    };

    for (const auto& offset : offsets) {
        const float x = state.x + fx * offset[0] + rx * offset[1];
        const float y = state.y + fy * offset[0] + ry * offset[1];
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        if (ix < 0 || iy < 0 || ix >= VoxelMap::SX || iy >= VoxelMap::SY) continue;
        const int ground = w.map.get_z(ix, iy);
        if (ground <= 0 || ground >= 62) continue;
        const float drop = static_cast<float>(ground) - state.z;
        if (drop < -1.0F || drop > 3.0F) continue;

        bool clear = true;
        for (int ox = -1; ox <= 1 && clear; ++ox) {
            for (int oy = -1; oy <= 1 && clear; ++oy) {
                const float px = static_cast<float>(ix + ox) + 0.5F;
                const float py = static_cast<float>(iy + oy) + 0.5F;
                if (physics::clip_box(w.phys_map, px, py, ground - 1.35F) ||
                    physics::clip_box(w.phys_map, px, py, ground - 0.45F) ||
                    physics::clip_box(w.phys_map, px, py, ground - 0.05F))
                    clear = false;
            }
        }
        if (!clear) continue;

        seats[seat] = heli::kNoPlayer;
        p.body.pos = Vec3{x, y, static_cast<float>(ground)};
        p.body.eye = p.body.pos;
        p.body.vel = Vec3{};
        p.body.airborne = true;
        p.body.crouching = false;
        p.input = physics::Input{};
        p.primary = false;
        p.secondary = false;
        send_position(p, p.body.pos);
        broadcast_state(true);
        return true;
    }

    w.system_chat("Land beside a clear surface before leaving.", p.id);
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
    if (!present) return;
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
    if (move_collided(oldX, oldY, oldZ))
        damage(5.0F, nullptr); // 300 health/s while grinding a vertical face
    state.clearance = ground_clearance();
    if (pilot && present) update_minigun(*pilot);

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
