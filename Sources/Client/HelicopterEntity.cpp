#include "HelicopterEntity.h"

#include <algorithm>
#include <array>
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

DEFINE_SPADES_SETTING(cg_heliCamBack, "7");
DEFINE_SPADES_SETTING(cg_heliCamUp, "5");
DEFINE_SPADES_SETTING(cg_heliCamSide, "0");
DEFINE_SPADES_SETTING(cg_heliCamPitch, "0");
DEFINE_SPADES_SETTING(cg_heliAimBack, "-6");
DEFINE_SPADES_SETTING(cg_heliAimUp, "-4");
DEFINE_SPADES_SETTING(cg_heliAimSide, "0");
DEFINE_SPADES_SETTING(cg_heliAimPitch, "0");
SPADES_SETTING(cg_hitFeedbackSoundGain);

namespace spades {
namespace client {
namespace {
namespace heli = ::training::helicopter;
constexpr float kPi = 3.14159265358979323846F;
// Visual bank limit: 52.5% of a right angle (47.25 degrees), 50% more
// than the original 35%, applied around the body CG.
constexpr float kMaxTilt = 0.525F * (kPi * 0.5F);
constexpr float kTiltResponse = kMaxTilt * 2.5F;
constexpr float kWobbleXY = 0.035F;
constexpr float kWobbleZ = 0.020F;
constexpr float kSmokeRadiusScale = 3.0F; // +200% on white/black smoke
constexpr float kFlameRadiusScale = 5.0F; // +400% on yellow/orange flames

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
	// The nose-mounted minigun is the armory's own M134 pak model. The pak
	// ships the body without its rotary cluster (WeaponNoMagazine.kv6) plus
	// a separate Barrels.kv6 that spins while firing; when only the merged
	// static Weapon.kv6 is present, that one is used alone and the barrels
	// simply do not spin. The barrels are loaded only on top of the
	// NoMagazine body, so the cluster is never drawn twice.
	bool splitBarrels = false;
	try {
		minigunModel = client.GetRenderer().RegisterModel(
		  "Armory/SMG-M134Minigun-SeriusSim/Models/Weapons/SMG/WeaponNoMagazine.kv6");
		splitBarrels = true;
	} catch (const std::exception&) {
		try {
			minigunModel = client.GetRenderer().RegisterModel(
			  "Armory/SMG-M134Minigun-SeriusSim/Models/Weapons/SMG/Weapon.kv6");
		} catch (const std::exception& ex) {
			SPLog("Mi-24V minigun model unavailable: %s", ex.what());
		}
	}
	if (splitBarrels) {
		try {
			// The pak carries the rotary cluster as Barrels.kv6 (verified
			// against Resources/Stalkah/Armory/SMG-M134Minigun-SeriusSim),
			// not WeaponBarrels.kv6.
			minigunBarrelsModel = client.GetRenderer().RegisterModel(
			  "Armory/SMG-M134Minigun-SeriusSim/Models/Weapons/SMG/Barrels.kv6");
		} catch (...) {
			minigunBarrelsModel = Handle<IModel>();
		}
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
	return heli::BodyDistance(at, position, yaw);
}

bool HelicopterEntity::PushBodyOut(World& world, Vector3& pos) {
	(void)world;
	HelicopterEntity* self = Current();
	if (!self || self->dead || !self->initialized)
		return false;
	constexpr float kPlayerRadius = 0.45F; // the server's own
	const float fx = std::cos(self->yaw), fy = std::sin(self->yaw);
	const float rx = -fy, ry = fx;
	// The rotor disk first, as on the server: a body caught under the
	// blades is pushed clear of the disk's plane, away from the hub.
	const float rdx = pos.x - self->position.x, rdy = pos.y - self->position.y;
	const float rdz = pos.z - (self->position.z - heli::kRotorHeight);
	const float diskR = heli::kRotorRadius + kPlayerRadius;
	const float diskZ = heli::kRotorHalfThickness + kPlayerRadius;
	if (rdx * rdx + rdy * rdy <= diskR * diskR && std::fabs(rdz) <= diskZ) {
		pos.z += (rdz >= 0.0F ? 1.0F : -1.0F) * (diskZ - std::fabs(rdz));
		return true;
	}
	// Then the hull box, minimum-penetration axis out, like the
	// server's collide_players.
	const float centreX = self->position.x + fx * heli::kCollisionOffset;
	const float centreY = self->position.y + fy * heli::kCollisionOffset;
	const float hl = heli::kHalfLength + kPlayerRadius;
	const float hw = heli::kHalfWidth + kPlayerRadius;
	const float zLow = -heli::kHeight - kPlayerRadius;
	const float zHigh = 0.12F + kPlayerRadius;
	const float dx = pos.x - centreX, dy = pos.y - centreY;
	const float along = dx * fx + dy * fy;
	const float side = dx * rx + dy * ry;
	const float z = pos.z - self->position.z;
	if (along < -hl || along > hl || side < -hw || side > hw ||
	    z < zLow || z > zHigh)
		return false;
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
	pos.x += fx * pushAlong + rx * pushSide;
	pos.y += fy * pushAlong + ry * pushSide;
	pos.z += pushZ;
	return true;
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
		tiltPitch = 0.0F;
		tiltRoll = 0.0F;
		wobble = MakeVector3(0.0F, 0.0F, 0.0F);
		wobbleTarget = wobble;
		wobbleTimer = 0.0F;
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

	World* world = client.GetWorld();
	auto lp = world ? world->GetLocalPlayer() : nullptr;
	// While the local pilot sights in (right mouse), the hull holds level:
	// no bank, matching the server's minimum-speed cap while aiming.
	const bool localPilotAiming = lp && seats[0] == static_cast<int>(lp->GetId()) &&
	  lp->IsAlive() && lp->GetWeaponInput().secondary;

	// Progressive visual bank toward the horizontal velocity, around the CG.
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float rx = -fy, ry = fx;
	const float forwardSpeed = velocity.x * fx + velocity.y * fy;
	const float sideSpeed = velocity.x * rx + velocity.y * ry;
	const float maxForward = 5.0F * heli::kSprintScale;
	const float maxSide = 3.0F * heli::kSprintScale;
	// The model's nose is local -X and its roof local -Z, so pitching the
	// roof toward the nose takes a positive rotation about local Y, and
	// rolling the roof toward local -Y (world right) a negative one about X.
	const float targetPitch = localPilotAiming ? 0.0F :
	  heli::Clamp(forwardSpeed / maxForward, -1.0F, 1.0F) * kMaxTilt;
	const float targetRoll = localPilotAiming ? 0.0F :
	  heli::Clamp(-sideSpeed / maxSide, -1.0F, 1.0F) * kMaxTilt;
	tiltPitch = heli::Approach(tiltPitch, targetPitch, kTiltResponse * dt);
	tiltRoll = heli::Approach(tiltRoll, targetRoll, kTiltResponse * dt);

	// Very light random wobble on all axes while the rotor is turning.
	wobbleTimer -= dt;
	if (rotor > 0.0F && health > 0.0F && clearance > 0.1F) {
		if (wobbleTimer <= 0.0F) {
			wobbleTimer = 0.12F;
			wobbleTarget = MakeVector3((SampleRandomFloat() - 0.5F) * 2.0F * kWobbleXY,
			                            (SampleRandomFloat() - 0.5F) * 2.0F * kWobbleXY,
			                            (SampleRandomFloat() - 0.5F) * 2.0F * kWobbleZ);
		}
		wobble += (wobbleTarget - wobble) * std::min(1.0F, dt * 8.0F);
	} else {
		wobbleTarget = MakeVector3(0.0F, 0.0F, 0.0F);
		wobble += (wobbleTarget - wobble) * std::min(1.0F, dt * 4.0F);
		if (wobble.GetSquaredLength() < 0.000001F)
			wobble = wobbleTarget;
	}

	// The nose minigun's barrels spin while the pilot holds the trigger
	// inside the sighted camera (the server only fires there, too).
	minigunFireTimer = std::max(0.0F, minigunFireTimer - dt);
	if (lp && seats[0] == static_cast<int>(lp->GetId()) && lp->IsAlive() &&
	    lp->GetWeaponInput().primary && lp->GetWeaponInput().secondary)
		minigunFireTimer = 0.30F;
	if (minigunFireTimer > 0.0F)
		minigunSpin = heli::WrapAngle(minigunSpin + dt * heli::kMinigunSpinSpeed);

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
		smoke->SetRadius(0.22F * kSmokeRadiusScale,
		                 (flames ? 0.75F : 0.48F) * kSmokeRadiusScale, 0.98F);
		smoke->SetBlockHitAction(BlockHitAction::Ignore);
		client.AddLocalEntity(std::move(smoke));

		if (flames) {
			for (int i = 0; i < 2; ++i) {
				auto flame = stmp::make_unique<SmokeSpriteEntity>(client,
				  i == 0 ? MakeVector4(1.0F, 0.82F, 0.08F, 0.95F)
				         : MakeVector4(1.0F, 0.28F, 0.025F, 0.9F),
				  18.0F, SmokeSpriteEntity::Type::Explosion);
				flame->SetAdditive(true);
				flame->SetLifeTime(0.60F, 0.04F, 0.50F);
				flame->SetTrajectory(mast + RandomOffset(0.28F),
				  MakeVector3(0.0F, 0.0F, -0.25F), 0.94F, -0.02F);
				flame->SetRadius(0.12F * kFlameRadiusScale, 1.25F * kFlameRadiusScale, 0.96F);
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
			criticalBeepTimer = 0.50F + 1.00F * remaining;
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

	const Vector3 renderPos = position + wobble;
	// Tilt runs around the body CG: middle of the hull, below the rotor mast.
	const Vector3 cgOffset = MakeVector3(0.0F, 0.0F, -heli::kHeight * 0.5F);
	// The yaw, though, turns around the main rotor's own axis: the hub sits
	// at kRotorForwardVoxels in the model frame, not at the kv6 pivot, and
	// rotating around the pivot made the hull visibly swing around a point
	// behind the mast, toward the tail.
	const Vector3 mastXY = MakeVector3(heli::kRotorForwardVoxels * heli::kModelScale,
	                                   0.0F, 0.0F);
	// Local axes: nose is -X, roof is -Z, so pitch runs about local Y and roll
	// about local X (swapping them made forward flight bank to the right).
	const Matrix4 tilt = Matrix4::Rotate(MakeVector3(0.0F, 1.0F, 0.0F), tiltPitch) *
	  Matrix4::Rotate(MakeVector3(1.0F, 0.0F, 0.0F), tiltRoll);
	const Matrix4 frame = Matrix4::Translate(renderPos) *
	  Matrix4::Translate(mastXY) *
	  Matrix4::Rotate(MakeVector3(0.0F, 0.0F, 1.0F), yaw + kPi) *
	  Matrix4::Translate(-mastXY) *
	  Matrix4::Translate(cgOffset) *
	  tilt *
	  Matrix4::Translate(-cgOffset);
	const Matrix4 base = frame * Matrix4::Scale(heli::kModelScale);
	if (fuselage.GetPointerOrNull()) {
		ModelRenderParam param;
		param.matrix = base;
		client.GetRenderer().RenderModel(*fuselage, param);
	}
	if (rotorModel.GetPointerOrNull()) {
		ModelRenderParam param;
		// The rotor rides forward by a quarter of the engine nacelles and
		// is lifted by only half its model thickness (world Z grows down,
		// so the lift is negative Z).
		param.matrix = frame *
		  Matrix4::Translate(MakeVector3(heli::kRotorForwardVoxels * heli::kModelScale,
		                                 0.0F,
		                                 -heli::kRotorLiftVoxels * heli::kModelScale)) *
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

	// Nose-mounted minigun: the armory's own M134, body flipped so its
	// underside faces up, aimed where the pilot points (the server fires
	// along the pilot's orientation, so GetFront() is the shared aim).
	if (minigunModel.GetPointerOrNull()) {
		const Vector3 mountLocal = MakeVector3(
		  -heli::kMinigunMountForward, 0.0F, heli::kMinigunMountZ);
		// Matrix4 * Vector3 yields a Vector4 (w included): drop w.
		const Vector4 mount4 = frame * mountLocal;
		const Vector3 mountWorld = MakeVector3(mount4.x, mount4.y, mount4.z);
		// The hull nose is local -X, which the yaw+pi frame maps to world
		// (cos yaw, sin yaw): that is the gun's forward, not its negative.
		Vector3 gFwd = MakeVector3(std::cos(yaw), std::sin(yaw), 0.0F);
		World* world = client.GetWorld();
		if (world && seats[0] >= 0) {
			auto pilot = world->GetPlayer(static_cast<unsigned int>(seats[0]));
			if (pilot) {
				const Vector3 f = pilot->GetFront();
				if (f.GetSquaredLength() > 0.000001F)
					gFwd = f.Normalize();
			}
		}
		// The rendered barrel follows the server's fire line: never
		// above the hull's own horizon (the camera itself stays free).
		gFwd = heli::ClampAimAtHorizon(gFwd);
		// Near the ground the barrel may not dip into the terrain either.
		gFwd = heli::ClampAimAboveGround(gFwd, clearance);
		// World Z grows down, so world up is -Z: building the frame from
		// that reference keeps the rotation proper (det +1).
		const Vector3 worldUp = MakeVector3(0.0F, 0.0F, -1.0F);
		const Vector3 ref = std::fabs(gFwd.z) > 0.999F
		                  ? MakeVector3(0.0F, 1.0F, 0.0F)
		                  : worldUp;
		const Vector3 gRight = Vector3::Cross(gFwd, ref).Normalize();
		const Vector3 gUp = Vector3::Cross(gRight, gFwd).Normalize();
		// Weapon kv6: muzzle along local +Y, underside along local +Z (the
		// thrown gun renders FromAxis(-right, front, -up)), so mapping Z to
		// world-up shows the body flipped, underside to the sky. Both parts
		// use the pak's own world scale (first-person models at half the
		// standard weapon scale), never a per-part bounding-box fit.
		const Matrix4 gun = Matrix4::FromAxis(gRight, gFwd, gUp, mountWorld) *
		                    Matrix4::Scale(heli::kMinigunModelScale);
		ModelRenderParam param;
		param.matrix = gun;
		client.GetRenderer().RenderModel(*minigunModel, param);
		// Spinning barrels, when the pak carries them as a separate model:
		// same assembly as the pak's own third-person skin, rolled around
		// the true barrel axis (local Y) through the pivot offset.
		if (minigunBarrelsModel.GetPointerOrNull()) {
			param.matrix = gun *
			  Matrix4::Translate(MakeVector3(heli::kMinigunBarrelAttach[0],
			                                 heli::kMinigunBarrelAttach[1],
			                                 heli::kMinigunBarrelAttach[2])) *
			  Matrix4::Translate(MakeVector3(heli::kMinigunBarrelPivot[0],
			                                 heli::kMinigunBarrelPivot[1],
			                                 heli::kMinigunBarrelPivot[2])) *
			  Matrix4::Rotate(MakeVector3(0.0F, 1.0F, 0.0F), minigunSpin) *
			  Matrix4::Translate(MakeVector3(-heli::kMinigunBarrelPivot[0],
			                                 -heli::kMinigunBarrelPivot[1],
			                                 -heli::kMinigunBarrelPivot[2]));
			client.GetRenderer().RenderModel(*minigunBarrelsModel, param);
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
	if (!heli::Finite(made.position) || !heli::Finite(made.velocity) ||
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
	    !entity->initialized || !heli::Finite(origin) || !heli::Finite(dir) || reach <= 0.0F)
		return false;
	const float fx = std::cos(entity->yaw), fy = std::sin(entity->yaw);
	const Vector3 bodyCentre = entity->position +
	  MakeVector3(fx * heli::kCollisionOffset, fy * heli::kCollisionOffset, 0.0F);
	const float bodyLower[3] = {-heli::kHalfLength, -heli::kHalfWidth, -heli::kHeight};
	const float bodyUpper[3] = {heli::kHalfLength, heli::kHalfWidth, 0.12F};
	float distance = reach;
	bool found = heli::RayBox(origin, dir, bodyCentre, entity->yaw, bodyLower, bodyUpper,
	                          reach, distance);
	const Vector3 rotorCentre = entity->position -
	  MakeVector3(0.0F, 0.0F, heli::kRotorHeight);
	const float rotorLower[3] = {-heli::kRotorRadius, -heli::kRotorRadius,
	                             -heli::kRotorHalfThickness};
	const float rotorUpper[3] = {heli::kRotorRadius, heli::kRotorRadius,
	                             heli::kRotorHalfThickness};
	float rotorDistance = reach;
	if (heli::RayBox(origin, dir, rotorCentre, entity->yaw, rotorLower, rotorUpper,
	                 reach, rotorDistance) && (!found || rotorDistance < distance)) {
		distance = rotorDistance;
		found = true;
	}
	if (found)
		hitPos = origin + dir * distance;
	return found;
}

bool HelicopterEntity::PointOnHull(World& world, const Vector3& at) {
	HelicopterEntity* entity = Current();
	if (!entity || entity->client.GetWorld() != &world || entity->dead ||
	    !entity->initialized || !heli::Finite(at))
		return false;
	if (entity->BodyDistance(at) <= 0.6F)
		return true;
	// Main-rotor disk, mirroring the server's grenade_hits.
	const float dx = at.x - entity->position.x, dy = at.y - entity->position.y;
	const float dz = at.z - (entity->position.z - heli::kRotorHeight);
	return dx * dx + dy * dy <= heli::kRotorRadius * heli::kRotorRadius &&
	       std::fabs(dz) <= heli::kRotorHalfThickness + 0.3F;
}

bool HelicopterEntity::RayCastShot(World& world, int playerId, const Vector3& muzzle,
                                    const Vector3& dir, float& dist2D, Vector3& hitPos) {
	if (Mounted(world, playerId))
		return false;
	if (!RayCast(world, muzzle, dir, 256.0F, hitPos))
		return false;
	dist2D = (hitPos - muzzle).GetLength2D();
	return true;
}

void HelicopterEntity::NotifyShotHit(IWorldListener* listener, Player& shooter,
                                    const Vector3& hitPos) {
	auto* client = dynamic_cast<Client*>(listener);
	if (client)
		client->BulletHitHelicopter(hitPos, shooter);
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
	// The pilot seat is offered first whatever side the player approaches
	// from; the passenger seat only replaces the prompt once the pilot
	// seat is already taken.
	if (entity->seats[0] < 0)
		return 0;
	if (entity->seats[1] < 0)
		return 1;
	return -1;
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

bool HelicopterEntity::AimAllowed(Player& player) {
	if (!player.GetWeaponInput().secondary)
		return false;
	const HelicopterEntity* entity = Current();
	// The sight needs the same ground clearance as the shot: under
	// kAimGroundClearance there is no aim camera and no aim direction,
	// only the chase camera, so the pilot is never offered an aim the
	// server would refuse to fire from.
	return entity && !entity->dead &&
	       entity->clearance >= heli::kAimGroundClearance;
}

Vector3 HelicopterEntity::AimDirection(Client& client, Player& player) {
	(void)client;
	Vector3 front = player.GetFront();
	if (front.GetSquaredLength() < 0.000001F)
		front = MakeVector3(1.0F, 0.0F, 0.0F);
	else
		front = front.Normalize();

	// One rule for the camera, the sent orientation and the sight: the
	// aim only exists with the clearance the shot needs.
	const bool aiming = AimAllowed(player);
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
	if (!heli::Finite(pos) || !std::isfinite(radiusScale))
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

void HelicopterEntity::NoteMinigunShot(const Vector3& muzzle) {
	HelicopterEntity* self = Current();
	if (!self || !heli::Finite(muzzle))
		return;
	Client& client = self->client;
	// The barrels spin while the belt is firing.
	self->minigunFireTimer = 0.30F;
	// Muzzle flash at the barrel tip: a wide warm additive burst plus a
	// small white-hot core, and a short point light - the same family the
	// TD sentries use, sized to stay readable at the gun's 2.2-block scale.
	auto flash = stmp::make_unique<SmokeSpriteEntity>(client,
	  MakeVector4(1.0F, 0.88F, 0.5F, 1.0F), 60.0F,
	  SmokeSpriteEntity::Type::Explosion);
	flash->SetAdditive(true);
	flash->SetTrajectory(muzzle, MakeVector3(0.0F, 0.0F, 0.0F), 1.0F, 0.0F);
	flash->SetRadius(0.55F, 2.4F, 0.5F);
	flash->SetLifeTime(0.10F, 0.0F, 0.06F);
	flash->SetBlockHitAction(BlockHitAction::Ignore);
	client.AddLocalEntity(std::move(flash));
	auto core = stmp::make_unique<SmokeSpriteEntity>(client,
	  MakeVector4(1.0F, 1.0F, 0.85F, 1.0F), 60.0F,
	  SmokeSpriteEntity::Type::Explosion);
	core->SetAdditive(true);
	core->SetTrajectory(muzzle, MakeVector3(0.0F, 0.0F, 0.0F), 1.0F, 0.0F);
	core->SetRadius(0.25F, 0.9F, 0.5F);
	core->SetLifeTime(0.06F, 0.0F, 0.04F);
	core->SetBlockHitAction(BlockHitAction::Ignore);
	client.AddLocalEntity(std::move(core));
	DynamicLightParam light;
	light.type = DynamicLightTypePoint;
	light.origin = muzzle;
	light.radius = 6.0F;
	light.color = MakeVector3(1.0F, 0.8F, 0.5F);
	client.SubmitTdLight(light);
}

void HelicopterEntity::SpawnContactEffect(Client& client, const Vector3& pos) {
	if (!heli::Finite(pos))
		return;
	// The same square 2D fragments a bullet kicks out of a block
	// (Client::EmitBlockFragments), colored like the touching block.
	World* world = client.GetWorld();
	const auto& map = world ? world->GetMap() : Handle<GameMap>();
	Vector4 color = MakeVector4(0.72F, 0.72F, 0.72F, 1.0F);
	if (map.GetPointerOrNull()) {
		const int cx = static_cast<int>(std::floor(pos.x));
		const int cy = static_cast<int>(std::floor(pos.y));
		const int cz = static_cast<int>(std::floor(pos.z));
		bool found = false;
		for (int ox = -1; ox <= 1 && !found; ++ox)
			for (int oy = -1; oy <= 1 && !found; ++oy)
				for (int oz = -1; oz <= 1 && !found; ++oz) {
					const int bx = cx + ox, by = cy + oy, bz = cz + oz;
					if (bx < 0 || by < 0 || bz < 0 || bx >= 512 || by >= 512 || bz >= 64)
						continue;
					if (!map->ClipBox(bx + 0.5F, by + 0.5F, bz + 0.5F))
						continue;
					const std::uint32_t c = map->GetColor(bx, by, bz);
					color = MakeVector4(((c >> 16) & 0xFFu) / 255.0F,
					                    ((c >> 8) & 0xFFu) / 255.0F,
					                    (c & 0xFFu) / 255.0F,
					                    ((c >> 24) & 0xFFu) / 255.0F);
					found = true;
				}
	}
	Handle<IImage> img = client.GetRenderer().RegisterWhiteImage();
	for (int i = 0; i < 4; ++i) {
		auto ent = stmp::make_unique<ParticleSpriteEntity>(client, img, color);
		const Vector3 dir = RandomUnit();
		ent->SetTrajectory(pos + dir * 0.2F, dir * 8.0F);
		ent->SetRadius(0.8F);
		ent->SetLifeTime(3.0F, 0.0F, 1.0F);
		ent->SetBlockHitAction(BlockHitAction::BounceWeak);
		client.AddLocalEntity(std::move(ent));
	}
	for (int i = 0; i < 8; ++i) {
		auto ent = stmp::make_unique<ParticleSpriteEntity>(client, img, color);
		ent->SetTrajectory(pos, RandomUnit() * 12.0F, 1.0F, 0.9F);
		ent->SetRotation(SampleRandomFloat() * 2.0F * kPi);
		ent->SetRadius(0.4F + SampleRandomFloat() * SampleRandomFloat() * 0.5F);
		ent->SetLifeTime(3.0F, 0.0F, 1.0F);
		ent->SetBlockHitAction(BlockHitAction::BounceWeak);
		client.AddLocalEntity(std::move(ent));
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
	// The sight camera itself is gated, not only its direction: under
	// kAimGroundClearance the secondary never opens it.
	const bool aiming = AimAllowed(local);
	const float back = aiming ? static_cast<float>(cg_heliAimBack)
	                          : static_cast<float>(cg_heliCamBack);
	const float up = aiming ? static_cast<float>(cg_heliAimUp)
	                        : static_cast<float>(cg_heliCamUp);
	const float side = aiming ? static_cast<float>(cg_heliAimSide)
	                          : static_cast<float>(cg_heliCamSide);
	const float fx = std::cos(entity->yaw), fy = std::sin(entity->yaw);
	const Vector3 forward = MakeVector3(fx, fy, 0.0F);
	const Vector3 right = MakeVector3(-fy, fx, 0.0F);
	// Orbit the main rotor mast (its attachment point), not the hull
	// center: this also lines the aim camera up with the server-side
	// minigun muzzle origin.
	const Vector3 focus = entity->position -
	  MakeVector3(0.0F, 0.0F, heli::kRotorHeight);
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

	Vector3 front = AimDirection(client, local);
	if (aiming) {
		// Same flight-line clamps as the rendered barrel (Render3D) and the
		// server's fire line: never above the hull's own horizon. The sight
		// only opens with kAimGroundClearance (AimAllowed), so the ground
		// clamp stays a guard rather than the gate.
		front = heli::ClampAimAboveGround(heli::ClampAimAtHorizon(front),
		                                  entity->clearance);
	}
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

void Client::BulletHitHelicopter(Vector3 hitPos, Player& by) {
	SPADES_MARK_FUNCTION();

	const bool byLocalPlayer = by.IsLocalPlayer();
	if (byLocalPlayer) {
		activeNet->SendHit(::training::helicopter::kHitPacketTarget, HitTypeTorso);
		weaponStats.hits[by.GetWeaponType()]++;
		hitFeedbackIconState = 1.0F;
		hitFeedbackFriendly = false;
		VRPulse(VRToolHand(), 0.3F, 0.025F);
	}

	if (!IsMuted()) {
		static constexpr std::array<const char*, 4> snds = {
		  "Sounds/Weapons/Impacts/Ricochet1.opus", "Sounds/Weapons/Impacts/Ricochet2.opus",
		  "Sounds/Weapons/Impacts/Ricochet3.opus", "Sounds/Weapons/Impacts/Ricochet4.opus"
		};
		Handle<IAudioChunk> c = audioDevice->RegisterSound(SampleRandomElement(snds));
		AudioParam param;
		param.volume = 2.0F;
		param.pitch = 0.9F + SampleRandomFloat() * 0.2F;
		if (c.GetPointerOrNull())
			audioDevice->Play(c.GetPointerOrNull(), hitPos, param);

		if (byLocalPlayer) {
			c = audioDevice->RegisterSound("Sounds/Feedback/HitFeedback.opus");
			param = AudioParam();
			param.volume = cg_hitFeedbackSoundGain;
			if (c.GetPointerOrNull())
				audioDevice->PlayLocal(c.GetPointerOrNull(), param);
		}
	}
}

} // namespace client
} // namespace spades
