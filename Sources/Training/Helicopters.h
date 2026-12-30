#pragma once

// STALKAH's server-flown helicopter. The feature owns the pad search, flight,
// seats and snapshots; the base server keeps only small packet/physics links.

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
               id == PacketId::InputData;
    }

    bool mounted(int player) const { return seat_of(player) >= 0; }
    int seat_of(int player) const;

private:
    World& w;
    ::training::helicopter::State state;
    std::array<int, ::training::helicopter::kSeatCount> seats{
        ::training::helicopter::kNoPlayer, ::training::helicopter::kNoPlayer};
    std::array<bool, kSlots> full_sent{};
    bool present = false;
    double next_send = 0.0;

    bool find_pad();
    bool blocked(float x, float y, float z, float yaw) const;
    void move_collided(float oldX, float oldY, float oldZ);
    Vec3 seat_position(int seat) const;
    float body_distance(const Vec3& at) const;
    void use(Player& p, int requestedSeat);
    bool dismount(Player& p, int seat);
    void remove_player(int player);
    void cleanup_players();
    void sync_full_sends();
    void send_position(Player& p, const Vec3& at);
    void write_state(ByteWriter& bw) const;
    void send_full(Player& p);
    void broadcast_state(bool reliable);
};

} // namespace feature
} // namespace host
