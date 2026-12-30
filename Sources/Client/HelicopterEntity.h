/*
 Copyright (c) 2026 Simon Laik

 Client rendering and seat placement for STALKAH's Ztalkah helicopter.
 The server snapshot is authoritative; this entity only interpolates it.
 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "ILocalEntity.h"
#include <Core/Math.h>
#include <Core/RefCountedObject.h>

namespace spades {
namespace client {

class Client;
class IModel;
class Player;
class World;

struct ServerHelicopterState {
	bool present = false;
	Vector3 position{};
	Vector3 velocity{};
	float yaw = 0.0F;
	float rotor = 0.0F;
	std::array<int, 2> seats{-1, -1};
};

class HelicopterEntity : public ILocalEntity {
	Client& client;
	Handle<IModel> fuselage;
	Handle<IModel> rotorModel;
	Vector3 position{};
	Vector3 targetPosition{};
	float yaw = 0.0F;
	float targetYaw = 0.0F;
	float rotor = 0.0F;
	float targetRotor = 0.0F;
	float rotorAngle = 0.0F;
	std::array<int, 2> seats{-1, -1};
	bool initialized = false;
	bool dead = false;

	static HelicopterEntity*& Current();
	void Apply(const ServerHelicopterState& state);
	void ApplyOccupants();
	Vector3 SeatPosition(int seat) const;
	float BodyDistance(const Vector3& at) const;

public:
	explicit HelicopterEntity(Client& client);
	~HelicopterEntity();

	bool Update(float dt) override;
	void Render3D() override;

	static bool ParseSnapshotBody(const std::uint8_t* body, std::size_t size,
	                              ServerHelicopterState& state);
	static void ApplySnapshot(Client& client, const ServerHelicopterState& state);
	// Returns the seat offered by the pie menu when the local player is close
	// enough and the aim ray hits the helicopter's oriented collision box.
	static int AimedSeat(Client& client, const Vector3& eye, const Vector3& front);
	static bool Mounted(Client& client, int playerId);
	static bool Mounted(World& world, int playerId);
	static bool LocalPlayerMounted(Client& client);
	static constexpr float kAimReach = 8.0F;
};

} // namespace client
} // namespace spades
