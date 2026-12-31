#include "HelicopterEntity.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include "Client.h"
#include "GameMap.h"
#include "IAudioChunk.h"
#include "IAudioDevice.h"
#include "IModel.h"
#include "IRenderer.h"
#include "Player.h"
#include "SceneDefinition.h"
#include "Smoke.h"
#include "SmokeSpriteEntity.h"
#include "World.h"
#include <Core/Debug.h>
#include <Core/Settings.h>
#include <Training/HelicopterFlight.h>

DEFINE_SPADES_SETTING(cg_heliCamBack, "14");
DEFINE_SPADES_SETTING(cg_heliCamUp, "0");
DEFINE_SPADES_SETTING(cg_heliCamSide, "0");
DEFINE_SPADES_SETTING(cg_heliCamPitch, "0");
DEFINE_SPADES_SETTING(cg_heliAimBack, "8");
DEFINE_SPADES_SETTING(cg_heliAimUp, "0");
DEFINE_SPADES_SETTING(cg_heliAimSide, "0");
DEFINE_SPADES_SETTING(cg_heliAimPitch, "0");

namespace spades {
namespace client {
namespace {
namespace heli = ::training::helicopter;
constexpr float kPi = 3.14159265358979323846F;

float ReadF32(const std::uint8_t* p) {
	const std::uint32_t bits = static_cast<std::uint32_t>(p[0]) |
	  (static_cast<std::uint32_t>(p[1]) << 8) |
	  (static_cast<std::uint32_t>(p[2]) << 16) |
	  (static_cast<std::uint32_t>(p[3]) << 24);
	float value;
	static_assert(sizeof(value) == sizeof(bits), "32-bit float required");
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

bool Finite(const Vector3& v) {
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool RayBox(const Vector3& origin, const Vector3& dir, const Vector3& centre,
            float yaw, const float lower[3], const float upper[3], float reach,
            float& hitDistance) {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float rx = -fy, ry = fx;
	const float dx = origin.x - centre.x, dy = origin.y - centre.y;
	const float o[3] = {dx * fx + dy * fy, dx * rx + dy * ry, origin.z - centre.z};
	const float d[3] = {dir.x * fx + dir.y * fy, dir.x * rx + dir.y * ry, dir.z};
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

Vector3 RandomOffset(float scale) {
	return MakeVector3((SampleRandomFloat() - 0.5F) * scale,
	                   (SampleRandomFloat() - 0.5F) * scale,
	                   (SampleRandomFloat() - 0.5F) * scale);
}

Vector3 RandomUnit() {
	Vector3 v = RandomOffset(2.0F);
	if (v.GetSquaredLength() < 0.000001F)
		return MakeVector3(1.0F, 0.0F, 0.0F);
	return v.Normalize();
}
} // namespace

HelicopterEntity*& HelicopterEntity::Current() {
	static HelicopterEntity* current = nullptr;
	return current;
}

HelicopterEntity::HelicopterEntity(Client& client) : client(client) {
	try {
		fuselage = client.GetRenderer().RegisterModel(
		  "Models/Vehicules/Mi24V-Body.kv6");
		rotorModel = client.GetRenderer().RegisterModel(
		  "Models/Vehicules/Mi24V-MainRotor.kv6");
		tailRotorModel = client.GetRenderer().RegisterModel(
		  "Models/Vehicules/Mi24V-TailRotor.kv6");
		gearModel = client.GetRenderer().RegisterModel(
		  "Models/Vehicules/Mi24V-Gear.kv6");
	} catch (const std::exception& ex) {
		SPLog("Mi-24V model unavailable: %s", ex.what());
	}
	try {
		IAudioDevice& audio = client.GetAudioDevice();
		bladeSound = audio.RegisterSound("Sounds/Weapons/Impacts/FleshLocal3.opus");
		rotorSound = audio.RegisterSound("Sounds/Misc/Jet.opus");
		groundBeepSound = audio.RegisterSound("Sounds/Feedback/Beep2.opus");
		criticalBeepSound = audio.RegisterSound("Sounds/Feedback/Beep1.opus");
	} catch (const std::exception& ex) {
		SPLog("Mi-24V audio unavailable: %s", ex.what());
	}
	Current() = this;
}

HelicopterEntity::~HelicopterEntity() {
	if (Current() == this)
		Current() = nullptr;
}

Vector3 HelicopterEntity::SeatPosition(int seat) const {
	float forward, side, up;
	heli::SeatOffset(seat, forward, side, up);
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	return MakeVector3(position.x + fx * forward - fy * side,
	                   position.y + fy * forward + fx * side,
	                   position.z + up);
}

float HelicopterEntity::BodyDistance(const Vector3& at) const {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float rx = -fy, ry = fx;
	const float dx = at.x - (position.x + fx * heli::kCollisionOffset);
	const float dy = at.y - (position.y + fy * heli::kCollisionOffset);
	const float along = dx * fx + dy * fy;
	const float side = dx * rx + dy * ry;
	const float closestAlong = std::max(-heli::kHalfLength,
	  std::min(heli::kHalfLength, along));
	const float closestSide = std::max(-heli::kHalfWidth,
	  std::min(heli::kHalfWidth, side));
	const float closestZ = std::max(position.z - heli::kHeight,
	  std::min(position.z, at.z));
	const float ex = along - closestAlong;
	const float ey = side - closestSide;
	const float ez = at.z - closestZ;
	return std::sqrt(ex * ex + ey * ey + ez * ez);
}

void HelicopterEntity::ApplyOccupants() {
	World* world = client.GetWorld();
	if (!world)
		return;
	for (std::size_t i = 0; i < world->GetNumPlayerSlots(); ++i) {
		auto player = world->GetPlayer(static_cast<unsigned int>(i));
		if (!player)
			continue;
		const int id = static_cast<int>(i);
		const int seat = seats[0] == id ? 0 : (seats[1] == id ? 1 : -1);
		if (seat >= 0) {
			player->SetPosition(SeatPosition(seat));
			player->SetVelocity(MakeVector3(0.0F, 0.0F, 0.0F));
		}
	}
}

void HelicopterEntity::Apply(const ServerHelicopterState& state) {
	dead = false;
	targetPosition = state.position;
	velocity = state.velocity;
	targetYaw = state.yaw;
	yawRate = state.yawRate;
	targetRotor = heli::Clamp(state.rotor, 0.0F, 1.0F);
	clearance = state.clearance;
	targetGear = heli::Clamp(state.gear, 0.0F, 1.0F);
	health = state.health;
	seats = state.seats;
	if (!initialized) {
		position = targetPosition;
		yaw = targetYaw;
		rotor = targetRotor;
		rotorAngle = state.rotorAngle;
		tailRotorAngle = state.tailRotorAngle;
		gear = targetGear;
		effectTimer = 0.0F;
		beepTimer = 0.0F;
		criticalBeepTimer = 0.0F;
		bladeSoundTimer = 0.0F;
		rotorSoundTimer = 0.0F;
		initialized = true;
	}
	ApplyOccupants();
}

bool HelicopterEntity::Update(float dt) {
	if (dead)
		return false;
	if (!(dt > 0.0F))
		dt = 0.0F;
	const float blend = 1.0F - std::exp(-dt * 14.0F);
	position += (targetPosition - position) * blend;
	yaw = heli::WrapAngle(yaw + heli::WrapAngle(targetYaw - yaw) * blend);
	rotor = heli::Approach(rotor, targetRotor, dt * 8.0F);
	gear += (targetGear - gear) * blend;
	if (rotor > 0.0F) {
		const float collective = heli::Clamp(-velocity.z, -6.0F, 18.0F);
		mainRotorSpeed = std::max(8.0F, 35.0F + collective * 2.2F);
		const float tailSpeed = 18.0F + std::fabs(yawRate) * 2.5F;
		rotorAngle = heli::WrapAngle(rotorAngle + dt * mainRotorSpeed);
		tailRotorAngle = heli::WrapAngle(tailRotorAngle + dt * tailSpeed);
		// Angles are integrated locally from the authoritative velocity and yaw
		// rate. Correcting an absolute angle from 20 Hz snapshots would alias
		// once a rotor turns more than half a turn between two packets.
	} else {
		mainRotorSpeed = 0.0F;
	}
	ApplyOccupants();
	UpdateEffects(dt);
	return true;
}

void HelicopterEntity::UpdateEffects(float dt) {
	effectTimer -= dt;
	beepTimer -= dt;
	criticalBeepTimer -= dt;
	const Vector3 mast = position - MakeVector3(0.0F, 0.0F, heli::kRotorHeight);
	auto playSound = [this](const Handle<IAudioChunk>& sound, const Vector3& at,
	                        float volume, float referenceDistance, bool lowPass = false) {
		if (client.IsMuted() || !sound.GetPointerOrNull())
			return;
		AudioParam param;
		param.volume = volume;
		param.referenceDistance = referenceDistance;
		param.lowPass = lowPass;
		client.GetAudioDevice().Play(sound.GetPointerOrNull(), at, param);
	};

	if (health <= heli::kWhiteSmokeHealth && health > 0.0F && effectTimer <= 0.0F) {
		const bool flames = health <= heli::kCriticalHealth;
		const bool black = health <= heli::kBlackSmokeHealth;
		auto smoke = stmp::make_unique<SmokeSpriteEntity>(client,
		  flames || black ? MakeVector4(0.035F, 0.035F, 0.035F, 0.72F)
		                  : MakeVector4(0.82F, 0.82F, 0.82F, 0.52F),
		  11.0F, SmokeSpriteEntity::Type::Steady);
		smoke->SetLifeTime(flames ? 0.8F : 1.5F, 0.08F, 0.65F);
		smoke->SetTrajectory(mast + RandomOffset(0.35F),
		  MakeVector3(velocity.x * 0.2F, velocity.y * 0.2F, -0.65F), 0.97F, -0.03F);
		smoke->SetRadius(0.22F, flames ? 0.75F : 0.48F, 0.98F);
		smoke->SetBlockHitAction(BlockHitAction::Ignore);
		client.AddLocalEntity(std::move(smoke));

		if (flames) {
			for (int i = 0; i < 2; ++i) {
				auto flame = stmp::make_unique<SmokeSpriteEntity>(client,
				  i == 0 ? MakeVector4(1.0F, 0.82F, 0.08F, 0.95F)
				         : MakeVector4(1.0F, 0.28F, 0.025F, 0.9F),
				  18.0F, SmokeSpriteEntity::Type::Explosion);
				flame->SetAdditive(true);
				flame->SetLifeTime(0.34F, 0.02F, 0.24F);
				flame->SetTrajectory(mast + RandomOffset(0.28F),
				  MakeVector3(0.0F, 0.0F, -0.25F), 0.94F, -0.02F);
				flame->SetRadius(0.12F, 1.25F, 0.96F);
				flame->SetBlockHitAction(BlockHitAction::Ignore);
				client.AddLocalEntity(std::move(flame));
			}
			effectTimer = 0.055F;
		} else {
			effectTimer = black ? 0.09F : 0.13F;
		}
	}

	const bool mounted = LocalPlayerMounted(client);
	if (mounted && clearance <= heli::kGearUpClearance) {
		if (beepTimer <= 0.0F) {
			playSound(groundBeepSound, position, 1.8F, 4.0F);
			beepTimer = 0.12F + 0.88F * heli::Clamp(clearance / 15.0F, 0.0F, 1.0F);
		}
	} else {
		beepTimer = 0.0F;
	}

	// Critical warning: one second at 900 HP, linearly down to 0.12 s near
	// zero. It has its own timer so the ground warning cannot mask it.
	if (mounted && health > 0.0F && health <= heli::kCriticalHealth) {
		if (criticalBeepTimer <= 0.0F) {
			playSound(criticalBeepSound, position, 1.8F, 4.0F);
			const float remaining = heli::Clamp(health / heli::kCriticalHealth, 0.0F, 1.0F);
			criticalBeepTimer = 0.12F + 0.88F * remaining;
		}
	} else {
		criticalBeepTimer = 0.0F;
	}

	if (mainRotorSpeed > 0.0F && health > 0.0F) {
		bladeSoundTimer -= dt;
		rotorSoundTimer -= dt;
		if (bladeSoundTimer <= 0.0F) {
			// One low-passed, unity-gain sample per main-rotor revolution.
			playSound(bladeSound, mast, 1.0F, 8.0F, true);
			bladeSoundTimer = 2.0F * kPi / mainRotorSpeed;
		}
		if (rotorSoundTimer <= 0.0F) {
			// Jet.opus lasts 4 s: retriggering at 3.75 s overlaps its two
			// 0.25 s fades instead of leaving a gap at the loop boundary.
			playSound(rotorSound, mast, 1.0F, 8.0F);
			rotorSoundTimer = 3.75F;
		}
	} else {
		bladeSoundTimer = 0.0F;
		rotorSoundTimer = 0.0F;
	}
}

void HelicopterEntity::Render3D() {
	SPADES_MARK_FUNCTION();
	if (!initialized)
		return;
	if (client.GetWorld()) {
		auto local = client.GetWorld()->GetLocalPlayer();
		if (local && (local->GetEye() - position).GetSquaredLength() > 180.0F * 180.0F)
			return;
	}

	const Matrix4 base = Matrix4::Translate(position) *
	  Matrix4::Rotate(MakeVector3(0.0F, 0.0F, 1.0F), yaw + kPi) *
	  Matrix4::Scale(heli::kModelScale);
	if (fuselage.GetPointerOrNull()) {
		ModelRenderParam param;
		param.matrix = base;
		client.GetRenderer().RenderModel(*fuselage, param);
	}
	if (rotorModel.GetPointerOrNull()) {
		ModelRenderParam param;
		// Body and rotor pivots align their mast/hub at local Z=-43.
		// Lift the complete rotor by its full model thickness in world units.
		param.matrix = Matrix4::Translate(position -
		  MakeVector3(0.0F, 0.0F, heli::kRotorModelThickness)) *
		  Matrix4::Rotate(MakeVector3(0.0F, 0.0F, 1.0F), yaw + kPi) *
		  Matrix4::Rotate(MakeVector3(0.0F, 0.0F, 1.0F), rotorAngle) *
		  Matrix4::Scale(heli::kModelScale);
		client.GetRenderer().RenderModel(*rotorModel, param);
	}
	if (tailRotorModel.GetPointerOrNull()) {
		ModelRenderParam param;
		param.matrix = base * Matrix4::Translate(MakeVector3(
		  heli::kTailRotorOffset[0], heli::kTailRotorOffset[1], heli::kTailRotorOffset[2])) *
		  Matrix4::Rotate(MakeVector3(0.0F, 1.0F, 0.0F), tailRotorAngle);
		client.GetRenderer().RenderModel(*tailRotorModel, param);
	}
	if (gearModel.GetPointerOrNull()) {
		const float* offsets[3] = {heli::kFrontGearOffset, heli::kRearLeftGearOffset,
		                           heli::kRearRightGearOffset};
		for (const float* offset : offsets) {
			ModelRenderParam param;
			param.matrix = base * Matrix4::Translate(MakeVector3(offset[0], offset[1],
			  offset[2] - heli::kGearRetractVoxels * gear));
			client.GetRenderer().RenderModel(*gearModel, param);
		}
	}
}

bool HelicopterEntity::ParseSnapshotBody(const std::uint8_t* body,
  std::size_t size, ServerHelicopterState& state) {
	// Legacy: 35 bytes. Mi-24V: 62 bytes, adding clearance, gear, health,
	// both rotor angles, yaw rate and minigun ammunition.
	if (!body || (size != 35 && size != 62) || (body[0] != 0 && body[0] != 1))
		return false;
	ServerHelicopterState made;
	made.present = body[0] != 0;
	made.position = MakeVector3(ReadF32(body + 1), ReadF32(body + 5), ReadF32(body + 9));
	made.velocity = MakeVector3(ReadF32(body + 13), ReadF32(body + 17), ReadF32(body + 21));
	made.yaw = ReadF32(body + 25);
	made.rotor = ReadF32(body + 29);
	made.seats = {body[33] == 255 ? -1 : static_cast<int>(body[33]),
	              body[34] == 255 ? -1 : static_cast<int>(body[34])};
	if (size == 62) {
		made.clearance = ReadF32(body + 35);
		made.gear = ReadF32(body + 39);
		made.health = ReadF32(body + 43);
		made.rotorAngle = ReadF32(body + 47);
		made.tailRotorAngle = ReadF32(body + 51);
		made.yawRate = ReadF32(body + 55);
		made.minigunAmmo = body[59];
		made.minigunReserve = body[60];
		made.reloading = (body[61] & 1) != 0;
	}
	if (!Finite(made.position) || !Finite(made.velocity) ||
	    !std::isfinite(made.yaw) || !std::isfinite(made.rotor) ||
	    !std::isfinite(made.clearance) || !std::isfinite(made.gear) ||
	    !std::isfinite(made.health) || !std::isfinite(made.rotorAngle) ||
	    !std::isfinite(made.tailRotorAngle) || !std::isfinite(made.yawRate) ||
	    (made.seats[0] == made.seats[1] && made.seats[0] >= 0))
		return false;
	state = made;
	return true;
}

void HelicopterEntity::ApplySnapshot(Client& client,
  const ServerHelicopterState& state) {
	if (Current() && &Current()->client != &client)
		return;
	if (!state.present) {
		if (Current()) {
			Current()->dead = true;
			Current()->initialized = false;
		}
		return;
	}
	if (!client.GetWorld())
		return;
	if (!Current()) {
		std::unique_ptr<HelicopterEntity> entity(new HelicopterEntity(client));
		Current() = entity.get();
		client.AddLocalEntity(std::move(entity));
	}
	Current()->Apply(state);
}

bool HelicopterEntity::RayCast(World& world, const Vector3& origin,
  const Vector3& dir, float reach, Vector3& hitPos) {
	HelicopterEntity* entity = Current();
	if (!entity || entity->client.GetWorld() != &world || entity->dead ||
	    !entity->initialized || !Finite(origin) || !Finite(dir) || reach <= 0.0F)
		return false;
	const float fx = std::cos(entity->yaw), fy = std::sin(entity->yaw);
	const Vector3 bodyCentre = entity->position +
	  MakeVector3(fx * heli::kCollisionOffset, fy * heli::kCollisionOffset, 0.0F);
	const float bodyLower[3] = {-heli::kHalfLength, -heli::kHalfWidth, -heli::kHeight};
	const float bodyUpper[3] = {heli::kHalfLength, heli::kHalfWidth, 0.12F};
	float distance = reach;
	bool found = RayBox(origin, dir, bodyCentre, entity->yaw, bodyLower, bodyUpper,
	                    reach, distance);
	const Vector3 rotorCentre = entity->position -
	  MakeVector3(0.0F, 0.0F, heli::kRotorHeight);
	const float rotorLower[3] = {-heli::kRotorRadius, -heli::kRotorRadius,
	                             -heli::kRotorHalfThickness};
	const float rotorUpper[3] = {heli::kRotorRadius, heli::kRotorRadius,
	                             heli::kRotorHalfThickness};
	float rotorDistance = reach;
	if (RayBox(origin, dir, rotorCentre, entity->yaw, rotorLower, rotorUpper,
	           reach, rotorDistance) && (!found || rotorDistance < distance)) {
		distance = rotorDistance;
		found = true;
	}
	if (found)
		hitPos = origin + dir * distance;
	return found;
}

int HelicopterEntity::AimedSeat(Client& client, const Vector3& eye,
                                const Vector3& front) {
	World* world = client.GetWorld();
	HelicopterEntity* entity = Current();
	if (!world || !entity || entity->client.GetWorld() != world || entity->dead ||
	    !entity->initialized)
		return -1;
	auto local = world->GetLocalPlayer();
	if (!local || !local->IsAlive() || Mounted(client, local->GetId()))
		return -1;
	const Vector3 at = local->GetPosition();
	Vector3 hit;
	if (entity->BodyDistance(at) > heli::kBoardReach ||
	    !RayCast(*world, eye, front, kAimReach, hit))
		return -1;
	const float side = heli::LocalSide(at.x, at.y, entity->targetPosition.x,
	                                  entity->targetPosition.y, entity->targetYaw);
	return heli::SeatForSide(side);
}

bool HelicopterEntity::Mounted(Client& client, int playerId) {
	World* world = client.GetWorld();
	return world && Mounted(*world, playerId);
}

bool HelicopterEntity::Mounted(World& world, int playerId) {
	HelicopterEntity* entity = Current();
	if (!entity || entity->client.GetWorld() != &world || entity->dead || playerId < 0)
		return false;
	return entity->seats[0] == playerId || entity->seats[1] == playerId;
}

bool HelicopterEntity::LocalPlayerMounted(Client& client) {
	World* world = client.GetWorld();
	if (!world)
		return false;
	auto local = world->GetLocalPlayer();
	return local && local->IsAlive() && Mounted(client, local->GetId());
}

Vector3 HelicopterEntity::AimDirection(Client& client, Player& player) {
	(void)client;
	Vector3 front = player.GetFront();
	if (front.GetSquaredLength() < 0.000001F)
		front = MakeVector3(1.0F, 0.0F, 0.0F);
	else
		front = front.Normalize();

	const bool aiming = player.GetWeaponInput().secondary;
	const float pitch = (aiming ? static_cast<float>(cg_heliAimPitch)
	                            : static_cast<float>(cg_heliCamPitch)) * kPi / 180.0F;
	Vector3 right = -Vector3::Cross(MakeVector3(0.0F, 0.0F, -1.0F), front);
	if (right.GetSquaredLength() < 0.000001F) {
		Vector3 flat = MakeVector3(front.x, front.y, 0.0F);
		if (flat.GetSquaredLength() < 0.000001F)
			flat = MakeVector3(1.0F, 0.0F, 0.0F);
		else
			flat = flat.Normalize();
		right = MakeVector3(-flat.y, flat.x, 0.0F);
	} else {
		right = right.Normalize();
	}
	if (pitch != 0.0F)
		front = (front * std::cos(pitch) +
		         Vector3::Cross(right, front) * std::sin(pitch)).Normalize();
	return front;
}

void HelicopterEntity::Explode(Client& client, const Vector3& pos,
                               float radiusScale) {
	if (!Finite(pos) || !std::isfinite(radiusScale))
		return;
	const float scale = heli::Clamp(radiusScale, 0.5F, 4.0F);

	// Same visual family as RocketEntity::SpawnExplosionAt, with the
	// helicopter's amplified radius. The server owns all damage and block
	// removal; this entity only draws the burst and plays its single boom.
	IAudioDevice* audio = nullptr;
	Handle<IAudioChunk> explodeChunk;
	if (!client.IsMuted()) {
		audio = &client.GetAudioDevice();
		if (audio)
			explodeChunk = audio->RegisterSound("Sounds/Weapons/Grenade/Explode1.opus");
	}

	for (int i = 0; i < 8; ++i) {
		auto smoke = stmp::make_unique<SmokeSpriteEntity>(client,
		  MakeVector4(0.9F, 0.9F, 0.9F, 1.0F), 60.0F,
		  SmokeSpriteEntity::Type::Explosion);
		smoke->SetTrajectory(pos, RandomUnit() * 1.5F, 1.0F, 0.0F);
		smoke->SetRotation(SampleRandomFloat() * 2.0F * kPi);
		smoke->SetRadius((1.8F + SampleRandomFloat() * SampleRandomFloat() * 0.9F) * scale,
		                 4.5F * scale, 0.2F);
		smoke->SetLifeTime(8.1F + SampleRandomFloat() * 0.4F, 0.0F, 1.5F);
		smoke->SetBlockHitAction(BlockHitAction::Ignore);
		client.AddLocalEntity(std::move(smoke));
	}

	client.AddLocalEntity(stmp::make_unique<RocketFlashEntity>(
	  client, audio, std::move(explodeChunk), pos));

	for (int i = 0; i < 6; ++i) {
		Vector3 offset = RandomUnit();
		offset.z = 0.0F;
		auto smoke = stmp::make_unique<SmokeSpriteEntity>(client,
		  MakeVector4(0.18F, 0.18F, 0.18F, 0.95F), 60.0F,
		  SmokeSpriteEntity::Type::Steady);
		smoke->SetTrajectory(pos + offset * (0.4F * scale),
		  MakeVector3(0.0F, 0.0F, -2.7F), 1.0F, 0.0F);
		smoke->SetRotation(SampleRandomFloat() * 2.0F * kPi);
		smoke->SetRadius((2.2F + SampleRandomFloat() * 0.5F) * scale,
		                 0.12F * scale);
		smoke->SetLifeTime(2.5F + SampleRandomFloat() * 0.5F, 0.3F, 0.8F);
		smoke->SetBlockHitAction(BlockHitAction::Ignore);
		client.AddLocalEntity(std::move(smoke));
	}
}

void HelicopterEntity::ApplyCamera(Client& client, SceneDefinition& def) {
	HelicopterEntity* entity = Current();
	World* world = client.GetWorld();
	if (!entity || !world || entity->dead || !entity->initialized ||
	    !LocalPlayerMounted(client))
		return;
	auto maybeLocal = world->GetLocalPlayer();
	if (!maybeLocal)
		return;
	Player& local = maybeLocal.value();
	const bool aiming = local.GetWeaponInput().secondary;
	const float back = aiming ? static_cast<float>(cg_heliAimBack)
	                          : static_cast<float>(cg_heliCamBack);
	const float up = aiming ? static_cast<float>(cg_heliAimUp)
	                        : static_cast<float>(cg_heliCamUp);
	const float side = aiming ? static_cast<float>(cg_heliAimSide)
	                          : static_cast<float>(cg_heliCamSide);
	const float fx = std::cos(entity->yaw), fy = std::sin(entity->yaw);
	const Vector3 forward = MakeVector3(fx, fy, 0.0F);
	const Vector3 right = MakeVector3(-fy, fx, 0.0F);
	const Vector3 focus = entity->position -
	  MakeVector3(0.0F, 0.0F, heli::kHeight * 0.45F);
	Vector3 desired = focus - forward * back + right * side -
	  MakeVector3(0.0F, 0.0F, up);

	const auto& map = world->GetMap();
	if (map) {
		const Vector3 delta = desired - focus;
		const float length = delta.GetLength();
		if (length > 0.001F) {
			const Vector3 direction = delta / length;
			const auto ray = map->CastRay2(focus, direction, static_cast<int>(std::ceil(length)) + 2);
			if (ray.hit && !ray.startSolid &&
			    (ray.hitPos - focus).GetLength() < length)
				desired = ray.hitPos - direction * 0.25F;
		}
	}

	const Vector3 front = AimDirection(client, local);
	Vector3 viewRight = -Vector3::Cross(MakeVector3(0.0F, 0.0F, -1.0F), front);
	if (viewRight.GetSquaredLength() < 0.000001F)
		viewRight = right;
	else
		viewRight = viewRight.Normalize();
	def.viewOrigin = desired;
	def.viewAxis[0] = viewRight;
	def.viewAxis[1] = -Vector3::Cross(front, viewRight);
	def.viewAxis[2] = front;
}

} // namespace client
} // namespace spades
