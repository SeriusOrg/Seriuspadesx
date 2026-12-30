#include "Helicopters.h"

#include "Containers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace host {
namespace feature {
namespace {
namespace heli = ::training::helicopter;

float Dot2(float ax, float ay, float bx, float by) {
    return ax * bx + ay * by;
}
}

void Helicopters::on_start(Host& h) {
    (void)h;
    seats = {heli::kNoPlayer, heli::kNoPlayer};
    full_sent.fill(false);
    state = heli::State{};
    present = find_pad();
    next_send = w.world_time;
    if (present) {
        w.log("helicopter pad: %.1f %.1f %.1f", state.x, state.y, state.z);
    } else {
        w.log("helicopter: no clear pad within 14 blocks of the map centre");
    }
}

void Helicopters::on_join(Host&, int player) {
    // A slot can be reused. Never let its previous occupant inherit a seat.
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
    // Ordinary chat still passes through; another slash command does not.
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
    constexpr int kMargin = 8;
    int bestX = 0, bestY = 0, bestZ = 0;
    int bestDistance = std::numeric_limits<int>::max();

    for (int dx = -kSearchRadius; dx <= kSearchRadius; ++dx) {
        for (int dy = -kSearchRadius; dy <= kSearchRadius; ++dy) {
            const int x = kCentre + dx;
            const int y = kCentre + dy;
            const int ground = w.map.get_z(x, y);
            if (ground <= 0 || ground >= 62) continue;

            // At yaw zero the collision centre is 1.8 blocks behind the mast.
            // Rounding it to two cells keeps the whole search inside the
            // containers' existing 24-block central clearing reservation.
            const int centreX = x - 2;
            bool clear = true;
            for (int mx = -kMargin; mx <= kMargin && clear; ++mx) {
                for (int my = -kMargin; my <= kMargin; ++my) {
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
                    for (int air = 1; air <= 12; ++air) {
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
    // The model pivot is at the bottom of the fuselage. Keep the collision
    // bottom a hair above the ground voxel rather than inside it.
    state.z = static_cast<float>(bestZ) - 0.05F;
    state.yaw = 0.0F;
    return !blocked(state.x, state.y, state.z, state.yaw);
}

bool Helicopters::blocked(float x, float y, float z, float yaw) const {
    if (x < 0 || y < 0 || x >= VoxelMap::SX || y >= VoxelMap::SY || z > 62.0F)
        return true;
    const float fx = std::cos(yaw), fy = std::sin(yaw);
    const float rx = -fy, ry = fx;
    const float centreX = x - fx * heli::kCollisionSetback;
    const float centreY = y - fy * heli::kCollisionSetback;

    // A coarse oriented box is sufficient for this slow prototype. Sampling
    // stays just inside the faces so merely touching a voxel face is not a hit.
    for (int ix = 0; ix <= 12; ++ix) {
        const float along = -heli::kHalfLength + 0.05F +
                            (2.0F * heli::kHalfLength - 0.1F) * ix / 12.0F;
        for (int iy = 0; iy <= 4; ++iy) {
            const float side = -heli::kHalfWidth + 0.05F +
                               (2.0F * heli::kHalfWidth - 0.1F) * iy / 4.0F;
            const float px = centreX + fx * along + rx * side;
            const float py = centreY + fy * along + ry * side;
            for (int iz = 0; iz <= 6; ++iz) {
                const float dz = 0.15F + (heli::kHeight - 0.3F) * iz / 6.0F;
                if (physics::clip_box(w.phys_map, px, py, z - dz)) return true;
            }
        }
    }
    return false;
}

void Helicopters::move_collided(float oldX, float oldY, float oldZ) {
    const float newX = state.x, newY = state.y, newZ = state.z;
    state.x = oldX;
    state.y = oldY;
    state.z = oldZ;

    auto axis = [this](int which, float target) {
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
                if (which == 0) { state.x = previous; state.vx = 0.0F; }
                else if (which == 1) { state.y = previous; state.vy = 0.0F; }
                else { state.z = previous; state.vz = 0.0F; }
                return;
            }
            previous = value;
        }
    };
    axis(0, newX);
    axis(1, newY);
    axis(2, newZ);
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
    const float dx = at.x - (state.x - fx * heli::kCollisionSetback);
    const float dy = at.y - (state.y - fy * heli::kCollisionSetback);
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

void Helicopters::send_position(Player& p, const Vec3& at) {
    ByteWriter bw;
    bw.write_u8(static_cast<uint8_t>(PacketId::PositionData));
    bw.write_u8(static_cast<uint8_t>(p.id));
    bw.write_vec(at);
    w.send(p, bw, true);
}

void Helicopters::write_state(ByteWriter& bw) const {
    // Ztalkah v2 already lets older clients ignore unknown sub packets. Sub 11
    // therefore adds the snapshot without a version bump or a NetClient edit.
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(11); // HelicopterState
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

void Helicopters::use(Player& p, int requestedSeat) {
    if (!present || p.ext_ztalkah < 2 || !p.alive || !p.playing() || p.zombie) return;
    if (requestedSeat != heli::kLeaveSeat &&
        (requestedSeat < 0 || requestedSeat >= heli::kSeatCount)) return;
    const int current = seat_of(p.id);
    if (current >= 0) {
        // Seat switching is not implicit: only the pie menu's Leave tile releases
        // the current occupant. A modified client cannot skip the landing checks.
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
    w.system_chat(seat == 0 ? "Pilot seat: WASD to fly, mouse to steer, Space/Ctrl for altitude. Use the pie menu to leave."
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
    const float seatForward = seat == 0 ? heli::kPilotForward
                                        : heli::kPassengerForward;
    const float offsets[5][2] = {
        {seatForward, 3.2F}, {seatForward, -3.2F},
        {seatForward + 2.0F, 3.2F}, {seatForward + 2.0F, -3.2F},
        {-7.5F, 0.0F}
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
                    physics::clip_box(w.phys_map, px, py, ground - 0.05F)) {
                    clear = false;
                }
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
    broadcast_state(true);
}

void Helicopters::cleanup_players() {
    // Death, respawn and disconnect all release through feature hooks or this
    // lazy slot check, so Server.cpp needs no helicopter-specific kill hook.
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
    // ExtensionInfo needs no helicopter hook: the first tick after negotiation
    // sends one reliable snapshot, saved until map loading finishes if needed.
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
    heli::Input input;
    input.yaw = state.yaw;
    if (seats[0] >= 0 && w.players[seats[0]]) {
        Player& pilot = *w.players[seats[0]];
        if (!pilot.alive || !pilot.playing()) {
            remove_player(pilot.id);
        } else {
            input.piloted = true;
            input.forward = (pilot.input.mf ? 1.0F : 0.0F) -
                            (pilot.input.mb ? 1.0F : 0.0F);
            input.strafe = (pilot.input.mr ? 1.0F : 0.0F) -
                           (pilot.input.ml ? 1.0F : 0.0F);
            input.lift = (pilot.input.jump ? 1.0F : 0.0F) -
                         (pilot.input.crouch ? 1.0F : 0.0F);
            const float horizontalAim = std::sqrt(pilot.body.ori.x * pilot.body.ori.x +
                                                  pilot.body.ori.y * pilot.body.ori.y);
            if (horizontalAim > 0.05F) {
                const float yaw = std::atan2(pilot.body.ori.y, pilot.body.ori.x);
                input.yaw = std::isfinite(yaw) ? yaw : state.yaw;
            }
        }
    }

    const float oldX = state.x, oldY = state.y, oldZ = state.z;
    heli::Step(state, input, dt);
    move_collided(oldX, oldY, oldZ);

    // Seat positions are authoritative and applied after the ordinary player
    // loop, immediately before WorldUpdate reads them.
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
