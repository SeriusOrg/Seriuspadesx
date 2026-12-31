/*
 Copyright (c) 2026 Simon Laik

 Client rendering, camera and effects for STALKAH's Ztalkah Mi-24V.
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
class IAudioChunk;
class IModel;
class Player;
class World;
struct SceneDefinition;

struct ServerHelicopterState {
	bool present = false;
	Vector3 position{};
	Vector3 velocity{};
	float yaw = 0.0F;
	float rotor = 0.0F;
	std::array<int, 2> seats{-1, -1};
	float clearance = 0.0F;
	float gear = 0.0F;
	float health = 3000.0F;
	float rotorAngle = 0.0F;
	float tailRotorAngle = 0.0F;
	float yawRate = 0.0F;
	int minigunAmmo = 0;
	int minigunReserve = 0;
	bool reloading = false;
};

class HelicopterEntity : public ILocalEntity {
	Client& client;
	Handle<IModel> fuselage;
	Handle<IModel> rotorModel;
	Handle<IModel> tailRotorModel;
	Handle<IModel> gearModel;
	Vector3 position{};
	Vector3 targetPosition{};
	Vector3 velocity{};
	float yaw = 0.0F;
	float targetYaw = 0.0F;
	float yawRate = 0.0F;
	float rotor = 0.0F;
	float targetRotor = 0.0F;
	float rotorAngle = 0.0F;
	float tailRotorAngle = 0.0F;
	float clearance = 0.0F;
	float gear = 0.0F;
	float targetGear = 0.0F;
	float health = 3000.0F;
	std::array<int, 2> seats{-1, -1};
	bool initialized = false;
	bool dead = false;
	float effectTimer = 0.0F;
	float beepTimer = 0.0F;
	float criticalBeepTimer = 0.0F;
	float mainRotorSpeed = 0.0F;
	float bladeSoundTimer = 0.0F;
	float rotorSoundTimer = 0.0F;
	Handle<IAudioChunk> bladeSound;
	Handle<IAudioChunk> rotorSound;
	Handle<IAudioChunk> groundBeepSound;
	Handle<IAudioChunk> criticalBeepSound;

	static HelicopterEntity*& Current();
	void Apply(const ServerHelicopterState& state);
	void ApplyOccupants();
	Vector3 SeatPosition(int seat) const;
	float BodyDistance(const Vector3& at) const;
	void UpdateEffects(float dt);

public:
	explicit HelicopterEntity(Client& client);
	~HelicopterEntity();

	bool Update(float dt) override;
	void Render3D() override;

	static bool ParseSnapshotBody(const std::uint8_t* body, std::size_t size,
	                              ServerHelicopterState& state);
	static void ApplySnapshot(Client& client, const ServerHelicopterState& state);
	static int AimedSeat(Client& client, const Vector3& eye, const Vector3& front);
	static bool Mounted(Client& client, int playerId);
	static bool Mounted(World& world, int playerId);
	static bool LocalPlayerMounted(Client& client);
	static Vector3 AimDirection(Client& client, Player& player);
	static bool RayCast(World& world, const Vector3& origin, const Vector3& dir,
	                    float reach, Vector3& hitPos);
	static void ApplyCamera(Client& client, SceneDefinition& def);
	static void Explode(Client& client, const Vector3& pos, float radiusScale);
	static constexpr float kAimReach = 14.0F;
};

} // namespace client
} // namespace spades
