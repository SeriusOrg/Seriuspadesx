#pragma once

// STALKAH's server-flown Mi-24V. The feature owns the fixed spawn, flight,
// seats, landing gear, damage, minigun and snapshots; the base server keeps
// only small packet/physics links.

#include <array>
#include <cstdint>
#include <string>

#include "Feature.h"
#include "HelicopterFlight.h"
#include "ServerWorld.h"

namespace host {
namespace feature {

class Helicopters : public Feature {
public:
    explicit Helicopters(World& w) : w(w) {}

    const char* name() const override { return "helicopters"; }
    void on_start(Host& h) override;
    void on_join(Host& h, int player) override;
    bool on_chat(Host& h, int player, const std::string& text) override;
    void on_spawn(Host& h, int player) override;
    void on_tick(Host& h) override;

    static Helicopters* get(World& w) { return w.features.get<Helicopters>(); }
    // Read-only hull queries for the base server: a rocket's booked
    // burst and the player collision both need them, and the hull math
    // itself stays private to this feature.
    bool is_present() const { return present; }
    // True when the point sits on the airframe or inside the rotor disk.
    bool point_on_hull(const Vec3& at) const { return grenade_hits(at); }
    // True when the straight flight from origin along dir reaches the
    // airframe or the rotor disk within reach; hit receives the point.
    bool rocket_hull_hit(const Vec3& origin, const Vec3& dir, float reach,
                         Vec3& hit) const {
        return ray_hits(origin, dir, reach, &hit);
    }
    static bool mounted(World& w, int player) {
        const auto* h = get(w);
        return h && h->mounted(player);
    }
    static bool accept_position(World& w, int player) {
        return !mounted(w, player);
    }
    static bool accept_packet(World& w, int player, PacketId id) {
        if (!mounted(w, player)) return true;
        return id == PacketId::ChatMessage || id == PacketId::OrientationData ||
               id == PacketId::InputData || id == PacketId::WeaponInput;
    }

    bool mounted(int player) const { return seat_of(player) >= 0; }
    int seat_of(int player) const;

    // Weapon and blast damage enter through the server, which remains the
    // authority for the shooter's live gun stats and explosion falloff.
    void hit_packet(Player& p, int value);
    void hit_by(Player& shooter, int amount);
    void blast(const Vec3& at, float scale, float reachScale, Player* owner);

private:
    World& w;
    ::training::helicopter::State state;
    std::array<int, ::training::helicopter::kSeatCount> seats{
        ::training::helicopter::kNoPlayer, ::training::helicopter::kNoPlayer};
    std::array<bool, kSlots> full_sent{};
    bool present = false;
    double next_send = 0.0;
    Vec3 contact_pos{};
    bool contact_valid = false;
    float rub_dps = 0.0F; // HP/s of the pending rub (0 = none)
    double next_contact_fx = 0.0;
    double respawn_at = -1.0;

    int minigun_weapon = -1;
    int minigun_ammo = 0;
    int minigun_reserve = 0;
    double next_shot = 0.0;
    double reload_at = -1.0;
    double next_rocket = 0.0;
    int rocket_side = 0;
    int last_attacker = -1;

    bool find_pad();
    void reset_aircraft();
    bool blocked(float x, float y, float z, float yaw) const;
    bool move_collided(float oldX, float oldY, float oldZ);
    float ground_clearance() const;
    Vec3 seat_position(int seat) const;
    float body_distance(const Vec3& at) const;
    bool grenade_hits(const Vec3& at) const;
    bool ray_hits(const Vec3& origin, const Vec3& dir, float reach,
                  Vec3* hit = nullptr) const;
    void collide_players();
    void use(Player& p, int requestedSeat);
    bool dismount(Player& p, int seat);
    void remove_player(int player);
    void cleanup_players();
    void sync_full_sends();
    void send_position(Player& p, const Vec3& at);
    void write_state(ByteWriter& bw) const;
    void send_full(Player& p);
    void broadcast_state(bool reliable);
    void damage(float amount, Player* attacker, const Vec3* fxAt = nullptr);
    void queue_explosion();
    void update_minigun(Player& pilot);
    // muzzle: the rendered barrel tip, where the tracer and the flash
    // start; sight: the aim camera's origin, whose forward ray is the
    // crosshair - the impact, the block bite and the victim search all
    // run along it.
    void fire_minigun(Player& pilot, const Vec3& muzzle, const Vec3& sight,
                      const Vec3& dir);
    void update_rockets(Player& pilot);
    void fire_rocket(Player& pilot, int side);
    void broadcast_shot(const Vec3& origin, const Vec3& end, float soundRadius);
    void broadcast_contact(const Vec3& pos);
};

} // namespace feature
} // namespace host
