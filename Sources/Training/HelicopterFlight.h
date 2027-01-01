/*
 Copyright (c) 2026 Simon Laik

 Shared, dependency-free flight model for the STALKAH Mi-24V. The server owns
 the authoritative state; clients reuse the same constants and hull math so
 rendering, collision and effects cannot drift apart.

 Historical decisions kept here: the V7 model is 1.3x the old prototype in every
 occupied span, the whole main rotor is lifted by its 12-voxel model
 thickness, and the simplified collision hull is a box plus one thin rotor
 disk rather than a second flight model.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace training {
namespace helicopter {

constexpr int kSeatCount = 2;
constexpr int kNoPlayer = -1;
constexpr int kLeaveSeat = 255;
constexpr int kHitPacketTarget = 32; // player ids used by the game are 0..31

// V7 spans are exactly 30% larger than the old prototype (184 vs 101 X voxels).
constexpr float kModelScale = 0.07852F;

// Body pivot at the mast foot; hull includes fuselage, wings, pods and tail.
constexpr float kCollisionOffset = 0.64246F;
constexpr float kHalfLength = 7.63789F;
constexpr float kHalfWidth = 3.85463F;
constexpr float kHeight = 5.13955F;
constexpr float kRotorMastHeight = 43.0F * kModelScale;
constexpr float kRotorModelThickness = 12.0F * kModelScale;
constexpr float kRotorHeight = kRotorMastHeight + kRotorModelThickness;
constexpr float kRotorRadius = 96.0F * kModelScale;
constexpr float kRotorHalfThickness = 0.47112F;

// Eye positions from the V7 seat cushions; pilot is the raised rear seat.
constexpr float kPilotForward = 3.99737F;
constexpr float kPassengerForward = 6.13886F;
constexpr float kPilotEyeAboveMast = 3.21217F;
constexpr float kPassengerEyeAboveMast = 2.71245F;
constexpr float kBoardReach = 12.0F;

constexpr float kMaxHealth = 3000.0F;
constexpr float kWhiteSmokeHealth = kMaxHealth * 0.80F; // 2400 HP
constexpr float kBlackSmokeHealth = kMaxHealth * 0.50F; // 1500 HP
constexpr float kCriticalHealth = kMaxHealth * 0.30F;   // 900 HP
constexpr float kContactDamageMin = 500.0F;  // rubbing at a standstill
constexpr float kContactDamageMax = 1900.0F; // rubbing at full speed
// Belly/gear/rotor rubbing on terrain (any non-crash contact) damages the
// hull at this fixed rate, whatever the hull's speed.
constexpr float kGroundRubDamagePerSecond = 450.0F;
constexpr float kGearUpClearance = 15.0F;
constexpr float kGearDownClearance = 5.0F;
constexpr float kLowClearance = 5.0F; // low-altitude speed limit starts here
constexpr float kNoTurnClearance = 3.0F; // below this the hull cannot yaw
constexpr float kBurnDrainPerSecond = 15.0F; // HP/s drained while burning (critical)
constexpr float kForcedDescentHealth = 400.0F; // at or below, the hull sinks at minimum speed
constexpr float kClimbSpeed = 2.5F * 1.45F;   // 3.625 blocks/s collective climb (+45%)
constexpr float kDescentSpeed = 3.0F * 1.45F; // 4.35 blocks/s collective descent (+45%)
constexpr float kCruiseScale = 3.0F;
constexpr float kSprintScale = 15.0F; // max speed = 15x the minimum speeds
constexpr float kAccelerationSeconds = 5.0F;
constexpr float kDecelerationSeconds = 4.0F; // max speed to full stop

// Model attachment points in voxel units, before kModelScale. Gear retracts -Z.
constexpr float kFrontGearOffset[3] = {-70.0F, 0.0F, -13.0F};
constexpr float kRearLeftGearOffset[3] = {0.0F, -18.0F, -13.0F};
constexpr float kRearRightGearOffset[3] = {0.0F, 18.0F, -13.0F};
// Tail rotor hub measured against the body: file (170,47,22), with the
// body pivot at (100,48,63). The grey cross in the capture belongs on
// the fin's grey mounting plot, three voxels above the old attachment.
constexpr float kTailRotorOffset[3] = {70.0F, -1.0F, -41.0F};
constexpr float kGearRetractVoxels = 11.0F;

// Nose minigun mount, shared by the client renderer and the server's
// muzzle origin: forward offset from the mast foot (the hull nose is
// local -X, so the mount sits just behind it) and hull-local Z
// (world Z grows down, so negative is up), plus the gun's muzzle reach.
// The mount hangs the gun under the nose: at the mount's file x (~12)
// the hull underside is z=51, i.e. (51-63)*kModelScale = -0.942 blocks,
// and the M134's own top sits 14.5 voxels above its pivot (pivot z=-1.5,
// top z=13), so the pivot rests at -0.942 + 14.5*kMinigunModelScale
// = -0.43 blocks: gun top flush with the hull bottom, body below it.
constexpr float kMinigunMountForward = kCollisionOffset + kHalfLength - 1.4F;
constexpr float kMinigunMountZ = -0.43F;
// The M134 pak's kv6 models are first-person double-resolution; the pak's
// own third-person skin draws them at half the standard weapon scale
// (0.071 / 2), so the nose gun uses that world scale, not a bounding-box fit.
constexpr float kMinigunModelScale = 0.0355F;
// Barrel tip along the muzzle axis in model voxels (the pak's View.as
// muzzle attachment y = 40), converted to world blocks.
constexpr float kMinigunMuzzleVoxels = 40.0F;
constexpr float kMinigunLength = kMinigunMuzzleVoxels * kMinigunModelScale;
// Barrels attachment and spin pivot in the same model units (the pak's
// ThirdPerson.as): the barrels ride at this offset and spin about local Y.
constexpr float kMinigunBarrelAttach[3] = {0.0F, -2.0F, 9.5F};
constexpr float kMinigunBarrelPivot[3] = {-0.5F, 0.0F, -0.5F};
// Main rotor placement in the body frame, in voxels before kModelScale
// (body file x = 100 + kRotorForwardVoxels, the nose is local -X). The
// hub sits at file x=78, forward of the engine nacelles (x 156..167):
// the blades of Mi24V-MainRotor.kv6 reach 95.85 voxels from their pivot
// (100,100), so the rear tip stops at 78 + 95.85 = 173.85, just before
// the tail fin's leading edge at x=175. Lifted clear of the mast
// by 8 voxels: half the rotor model's 12-voxel thickness plus the
// 2 extra blocks asked for, so the blades never graze the canopy.
constexpr float kRotorForwardVoxels = -22.0F;
constexpr float kRotorLiftVoxels = 8.0F;

// Nose minigun barrel spin while the belt fires: 200% of the original
// 90 rad/s.
constexpr float kMinigunSpinSpeed = 180.0F;

// The nose mount in world space, in the same yaw-about-the-mast frame
// the client renderer builds in Render3D (the hull holds level while
// the pilot sights in, so tilt is zero there):
//   world = pos + mastXY + Rz(yaw+pi) * (mountLocal - mastXY),
// with mountLocal = (-kMinigunMountForward, 0, kMinigunMountZ). Rz(yaw+pi)
// maps local -X to (cos yaw, sin yaw), so this reduces to
//   pos + fwd*(kMinigunMountForward + mast) + (mast, 0, kMinigunMountZ).
// The server's tracer origin and the client's rendered gun then share
// the exact same mount point.
template <class V>
inline V MinigunMountWorld(const V& pos, float yaw) {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float mast = kRotorForwardVoxels * kModelScale;
	const float eff = kMinigunMountForward + mast;
	V out;
	out.x = pos.x + fx * eff + mast;
	out.y = pos.y + fy * eff;
	out.z = pos.z + kMinigunMountZ;
	return out;
}

// The sighted aim camera's origin in world space, mirroring the client's
// ApplyCamera in aim mode (cg_heliAimBack -6, cg_heliAimUp -4,
// cg_heliAimSide 0): kAimSightForward blocks ahead of the pivot along the
// hull forward, and (kRotorHeight - kAimSightDown) above it (world Z
// grows down). The crosshair is this camera's forward ray, so the shot's
// impact is cast from here along the aim, not from the muzzle.
constexpr float kAimSightForward = 6.0F;
constexpr float kAimSightDown = 4.0F;
template <class V>
inline V AimSightOrigin(const V& pos, float yaw) {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	V out;
	out.x = pos.x + fx * kAimSightForward;
	out.y = pos.y + fy * kAimSightForward;
	out.z = pos.z - kRotorHeight + kAimSightDown;
	return out;
}

// B-8V20 rocket pods under the outer wings, in body voxels before
// kModelScale. Read off Mi24V-Body.kv6 (V7) itself, not guessed: the two
// pod clusters sit at file y 8..16 and 80..88 (centres 12 and 84), their
// tube faces at file x=74 spanning z 49..57 (centre 53); the canvas
// pivot is (100,48,63), the nose is file x=0. The muzzle sits one voxel
// ahead of the tube face: 27 voxels forward of the mast foot, 36 voxels
// out to the pod's side, 10 voxels up (world Z grows down).
constexpr float kRocketPodForwardVoxels = 27.0F;
constexpr float kRocketPodSideVoxels = 36.0F;
constexpr float kRocketPodUpVoxels = 10.0F;
// One rocket every 0.8 s, alternating pods.
constexpr float kRocketIntervalSeconds = 0.8F;

// The wing pod's muzzle in the hull frame, in world blocks: forward
// along the nose, side out to the pod, up against the sinking Z.
inline void RocketPodOffset(int side, float& forward, float& sideOut, float& up) {
	forward = kRocketPodForwardVoxels * kModelScale;
	sideOut = (side == 0 ? kRocketPodSideVoxels : -kRocketPodSideVoxels) * kModelScale;
	up = kRocketPodUpVoxels * kModelScale;
}

inline float LocalSide(float x, float y, float centerX, float centerY, float yaw) {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float dx = x - (centerX + fx * kCollisionOffset);
	const float dy = y - (centerY + fy * kCollisionOffset);
	return dx * -fy + dy * fx;
}

inline int SeatForSide(float side) {
	return side > 0.0F ? 1 : 0;
}

inline float Approach(float value, float target, float delta) {
	if (value < target)
		return std::min(value + delta, target);
	return std::max(value - delta, target);
}

inline float Clamp(float value, float low, float high) {
	return std::max(low, std::min(high, value));
}

// The nose gun never rises above the hull's own horizon: the aircraft
// has no pitch, so "the horizon of the aircraft" is the world's level
// plane. World Z grows down, so an aim is clamped to z >= 0 (level or
// downward) and renormalized. Shared by the server's fire direction and
// the client's rendered gun; the pilot's camera stays free.
template <class V>
inline V ClampAimAtHorizon(const V& dir) {
	V out = dir;
	if (out.z < 0.0F)
		out.z = 0.0F;
	const float len = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
	if (len > 0.000001F) {
		out.x /= len;
		out.y /= len;
		out.z /= len;
	}
	return out;
}

// Below this clearance the nose gun may not be aimed into the terrain:
// the downward part of the aim is dropped (world Z grows down, so aiming
// down is z > 0), leaving the shot level or above. Combined with
// ClampAimAtHorizon, the aim is then pinned exactly to the horizon.
constexpr float kAimGroundClearance = 10.0F;
template <class V>
inline V ClampAimAboveGround(const V& dir, float clearance) {
	V out = dir;
	if (clearance < kAimGroundClearance && out.z > 0.0F)
		out.z = 0.0F;
	const float len = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
	if (len > 0.000001F) {
		out.x /= len;
		out.y /= len;
		out.z /= len;
	}
	return out;
}

// Contact damage scales with the hull's speed: 500 HP/s at a standstill,
// 1900 HP/s at full sprint (the reference speed is a full-throttle run).
constexpr float kContactSpeedMax = 5.0F * kSprintScale;
inline float ContactDamagePerSecond(float speed) {
	return kContactDamageMin + (kContactDamageMax - kContactDamageMin) *
	       Clamp(speed / kContactSpeedMax, 0.0F, 1.0F);
}

inline float WrapAngle(float angle) {
	constexpr float kPi = 3.14159265358979323846F;
	while (angle > kPi)
		angle -= 2.0F * kPi;
	while (angle < -kPi)
		angle += 2.0F * kPi;
	return angle;
}

// Scalar helpers shared by the server's Vec3 and the client's Vector3.
template <class V>
inline bool Finite(const V& v) {
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

template <class V>
inline bool RayBox(const V& origin, const V& dir, const V& centre, float yaw,
                   const float lower[3], const float upper[3], float reach,
                   float& hitDistance) {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float rx = -fy, ry = fx;
	const float ox = origin.x - centre.x, oy = origin.y - centre.y;
	const float o[3] = {ox * fx + oy * fy, ox * rx + oy * ry, origin.z - centre.z};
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

template <class V>
inline float BodyDistance(const V& at, const V& pos, float yaw) {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float rx = -fy, ry = fx;
	const float dx = at.x - (pos.x + fx * kCollisionOffset);
	const float dy = at.y - (pos.y + fy * kCollisionOffset);
	const float along = dx * fx + dy * fy;
	const float side = dx * rx + dy * ry;
	const float closestAlong = std::max(-kHalfLength, std::min(kHalfLength, along));
	const float closestSide = std::max(-kHalfWidth, std::min(kHalfWidth, side));
	const float closestZ = std::max(pos.z - kHeight, std::min(pos.z, at.z));
	const float ex = along - closestAlong;
	const float ey = side - closestSide;
	const float ez = at.z - closestZ;
	return std::sqrt(ex * ex + ey * ey + ez * ez);
}

struct State {
	float x = 0.0F;
	float y = 0.0F;
	float z = 0.0F;
	float vx = 0.0F;
	float vy = 0.0F;
	float vz = 0.0F;
	float yaw = 0.0F;
	float yawRate = 0.0F;
	float rotor = 0.0F;
	float rotorAngle = 0.0F;
	float tailRotorAngle = 0.0F;
	float clearance = 0.0F;
	float gear = 0.0F; // 0 extended, 1 retracted
	float speedScale = 1.0F;
	float health = kMaxHealth;
};

struct Input {
	float forward = 0.0F; // -1 .. 1
	float strafe = 0.0F;  // -1 .. 1
	float lift = 0.0F;    // -1 .. 1, positive climbs
	float yaw = 0.0F;     // desired absolute yaw, radians
	bool piloted = false;
	bool occupied = false;
	bool sprint = false;
	// Right mouse held: sighting in caps the hull at the minimum speed,
	// the same way sighting a rifle slows the player on foot.
	bool aiming = false;
};

inline void UpdateYaw(State& s, const Input& input, float dt) {
	constexpr float kPi = 3.14159265358979323846F;
	const float oldYaw = s.yaw;
	// Below 3 blocks of clearance the hull cannot yaw: turning would dig
	// the skids into the ground.
	if (input.piloted && s.clearance >= kNoTurnClearance) {
		const float yawDelta = WrapAngle(input.yaw - s.yaw);
		const float maxYawStep = (85.0F * kPi / 180.0F) * dt;
		s.yaw = WrapAngle(s.yaw + Clamp(yawDelta, -maxYawStep, maxYawStep));
	}
	s.yawRate = dt > 0.0F ? WrapAngle(s.yaw - oldYaw) / dt : 0.0F;
}

inline bool MovingInput(const Input& input) {
	return input.piloted &&
	  (std::fabs(input.forward) > 0.01F || std::fabs(input.strafe) > 0.01F ||
	   std::fabs(input.lift) > 0.01F);
}

inline void UpdateSpeedScale(State& s, const Input& input, bool moving, float dt) {
	const float requestedScale = (!moving || input.aiming) ? 1.0F :
	  (s.clearance < kLowClearance ? 1.0F :
	   (input.sprint ? kSprintScale : kCruiseScale));
	// Acceleration reaches any requested scale in 5 s; releasing decelerates
	// from the current scale to the minimum in 4 s.
	const float scaleRate = requestedScale >= s.speedScale
	  ? (requestedScale - 1.0F) / kAccelerationSeconds
	  : (s.speedScale - 1.0F) / kDecelerationSeconds;
	s.speedScale = Approach(s.speedScale, requestedScale, scaleRate * dt);
	if (s.clearance < kLowClearance)
		s.speedScale = 1.0F;
}

inline void UpdateVelocity(State& s, const Input& input, bool moving, float dt) {
	const float fx = std::cos(s.yaw), fy = std::sin(s.yaw);
	const float rx = -fy, ry = fx;
	const float forwardBase = input.forward >= 0.0F ? 5.0F : 2.5F;
	const float forwardSpeed = forwardBase * s.speedScale;
	const float strafeSpeed = 3.0F * s.speedScale;
	// While burning (critical health) the climb is blocked; at 400 HP or
	// less the hull loses altitude at the minimum descent speed, whatever
	// the pilot asks for.
	float lift = input.lift;
	if (s.health <= kCriticalHealth)
		lift = std::min(lift, 0.0F);
	const float liftBase = lift >= 0.0F ? kClimbSpeed : kDescentSpeed;
	const float liftSpeed = liftBase * s.speedScale;
	float targetVx = 0.0F, targetVy = 0.0F, targetVz = 0.0F;
	if (input.piloted) {
		targetVx = fx * input.forward * forwardSpeed + rx * input.strafe * strafeSpeed;
		targetVy = fy * input.forward * forwardSpeed + ry * input.strafe * strafeSpeed;
		targetVz = -lift * liftSpeed; // game Z grows downward
		if (s.health <= kForcedDescentHealth)
			targetVz = kDescentSpeed; // minimum descent speed (scale 1.0)
	} else if (!input.occupied) {
		// A completely empty aircraft comes down at its minimum collective
		// speed instead of accelerating into an 8-block/s drop. Once it has
		// reached the ground, do not keep driving it into the surface.
		s.vz = s.clearance <= 0.10F
		  ? 0.0F : Approach(s.vz, kDescentSpeed, 8.0F * dt);
	} else {
		// A passenger without a pilot keeps the original settling behaviour.
		s.vz = std::min(s.vz + 8.0F * dt, 8.0F);
	}
	// The hull always keeps inertia, even at full input: velocity now
	// approaches the target instead of snapping, at half the previous
	// rate, so every direction change feels heavier.
	(void)moving;
	const float horizontalRate = input.piloted
	  ? (5.0F * kSprintScale) / (kDecelerationSeconds * 2.0F) : 1.5F;
	const float horizontalStep = horizontalRate * dt;
	const float desiredLength = std::sqrt(targetVx * targetVx + targetVy * targetVy);
	const float directionDot = s.vx * targetVx + s.vy * targetVy;
	if (input.piloted && directionDot < 0.0F && desiredLength > 0.0001F) {
		// Counter-thrust: add the player's desired unit direction to the
		// inertial velocity for one normal approach step, then approach
		// the target as usual. Opposing input therefore compensates up
		// to twice as fast, without changing same-direction acceleration,
		// the target speeds, or the low-altitude clamps below.
		const float counterVx = s.vx + (targetVx / desiredLength) * horizontalStep;
		const float counterVy = s.vy + (targetVy / desiredLength) * horizontalStep;
		s.vx = Approach(counterVx, targetVx, horizontalStep);
		s.vy = Approach(counterVy, targetVy, horizontalStep);
	} else {
		s.vx = Approach(s.vx, targetVx, horizontalStep);
		s.vy = Approach(s.vy, targetVy, horizontalStep);
	}
	if (input.piloted) {
		const float verticalRate = (3.0F * kSprintScale) / (kDecelerationSeconds * 2.0F);
		s.vz = Approach(s.vz, targetVz, verticalRate * dt);
	}
	if (s.clearance < kLowClearance) {
		float forwardVelocity = Clamp(s.vx * fx + s.vy * fy, -2.5F, 5.0F);
		float sideVelocity = Clamp(s.vx * rx + s.vy * ry, -3.0F, 3.0F);
		s.vx = fx * forwardVelocity + rx * sideVelocity;
		s.vy = fy * forwardVelocity + ry * sideVelocity;
		s.vz = Clamp(s.vz, -kClimbSpeed, kDescentSpeed);
	}
}

inline void UpdatePosition(State& s, float dt) {
	s.x += s.vx * dt;
	s.y += s.vy * dt;
	s.z += s.vz * dt;
	s.z = std::max(3.0F, s.z);
}

inline void UpdateRotors(State& s, const Input& input, float dt) {
	if (!input.occupied) return;
	const float collective = Clamp(-s.vz, -6.0F, 18.0F);
	s.rotorAngle = WrapAngle(s.rotorAngle + dt * std::max(8.0F, 35.0F + collective * 2.2F));
	s.tailRotorAngle = WrapAngle(s.tailRotorAngle + dt * (18.0F + std::fabs(s.yawRate) * 2.5F));
}

inline void UpdateGear(State& s, float dt) {
	if (s.clearance > kGearUpClearance)
		s.gear = Approach(s.gear, 1.0F, dt / 1.2F);
	else if (s.clearance <= kGearDownClearance)
		s.gear = Approach(s.gear, 0.0F, dt / 1.2F);
}

inline void Step(State& s, const Input& input, float dt) {
	s.rotor = input.occupied ? 1.0F : 0.0F;
	UpdateYaw(s, input, dt);
	const bool moving = MovingInput(input);
	UpdateSpeedScale(s, input, moving, dt);
	UpdateVelocity(s, input, moving, dt);
	UpdatePosition(s, dt);
	UpdateRotors(s, input, dt);
	UpdateGear(s, dt);
	// Burning (critical health) drains the HP pool, 15 HP/s until the
	// wreck is down; snapshots carry health, so every client sees it.
	if (s.health > 0.0F && s.health <= kCriticalHealth)
		s.health = std::max(0.0F, s.health - kBurnDrainPerSecond * dt);
}

inline void SeatOffset(int seat, float& forward, float& side, float& up) {
	forward = seat == 0 ? kPilotForward : kPassengerForward;
	side = 0.0F;
	up = seat == 0 ? -kPilotEyeAboveMast : -kPassengerEyeAboveMast;
}

} // namespace helicopter
} // namespace training
