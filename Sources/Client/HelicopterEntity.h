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
class IWorldListener;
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
	Handle<IModel> minigunModel;      // the armory M134, hull-mounted at the nose
	Handle<IModel> minigunBarrelsModel; // its spinning barrels, when the pak carries them
	float minigunSpin = 0.0F;
	float minigunFireTimer = 0.0F;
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
	float tiltPitch = 0.0F;
	float tiltRoll = 0.0F;
	Vector3 wobble{};
	Vector3 wobbleTarget{};
	float wobbleTimer = 0.0F;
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

	// Called for every minigun shot packet: spins the barrels and draws
	// the muzzle flash at the given barrel tip.
	static void NoteMinigunShot(const Vector3& muzzle);

	static bool ParseSnapshotBody(const std::uint8_t* body, std::size_t size,
	                              ServerHelicopterState& state);
	static void ApplySnapshot(Client& client, const ServerHelicopterState& state);
	static int AimedSeat(Client& client, const Vector3& eye, const Vector3& front);
	static bool Mounted(Client& client, int playerId);
	static bool Mounted(World& world, int playerId);
	static bool LocalPlayerMounted(Client& client);
	static Vector3 AimDirection(Client& client, Player& player);
	// One rule for the sight camera, the sent orientation and the HUD: the
	// aim only opens with the ground clearance the shot itself needs. Under
	// kAimGroundClearance the secondary stays the chase camera and sends no
	// aim direction, instead of an aim the pilot cannot fire from.
	static bool AimAllowed(Player& player);
	static bool RayCast(World& world, const Vector3& origin, const Vector3& dir,
	                    float reach, Vector3& hitPos);
	static bool PointOnHull(World& world, const Vector3& at);
	static bool RayCastShot(World& world, int playerId, const Vector3& muzzle,
	                        const Vector3& dir, float& dist2D, Vector3& hitPos);
	static void NotifyShotHit(IWorldListener* listener, Player& shooter,
	                          const Vector3& hitPos);
	static void ApplyCamera(Client& client, SceneDefinition& def);
	static void Explode(Client& client, const Vector3& pos, float radiusScale);
	// Pushes pos out of the airframe box and the rotor disk, the same
	// math the server applies every tick to every body; returns true
	// when it moved. The local player's own prediction calls it so it
	// cannot walk through the hull between two position words.
	static bool PushBodyOut(World& world, Vector3& pos);
	static void SpawnContactEffect(Client& client, const Vector3& pos);
	static constexpr float kAimReach = 14.0F;
};

} // namespace client
} // namespace spades
