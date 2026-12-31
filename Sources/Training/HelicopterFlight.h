/*
 Copyright (c) 2026 Simon Laik

 Shared, dependency-free flight constants and integration for the STALKAH
 helicopter. The server owns the authoritative state; clients use the same
 constants for seats, hit boxes and model placement.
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

// Occupied X spans are 184 intervals for V7 and 101 for the old prototype.
// 184*0.07852 = 14.44768 blocks, exactly 30% more than the previous 11.1136.
constexpr float kModelScale = 0.07852F;

// The body pivot is the mast foot. The simplified collision hull contains the
// fuselage, wings, rocket pods and tail. The main rotor is a second, thin disk.
// Every world-unit attachment and hull dimension is 1.3x its previous value.
constexpr float kCollisionOffset = 0.64246F;  // forward of the mast
constexpr float kHalfLength = 7.63789F; // includes the tail rotor's swept disc
constexpr float kHalfWidth = 3.85463F;
constexpr float kHeight = 5.13955F;
// Raise the complete main rotor by its full 12-voxel model thickness.
// Rendering, collision and effects share this height so they stay aligned.
constexpr float kRotorMastHeight = 43.0F * kModelScale;
constexpr float kRotorModelThickness = 12.0F * kModelScale;
constexpr float kRotorHeight = kRotorMastHeight + kRotorModelThickness;
constexpr float kRotorRadius = 96.0F * kModelScale;
constexpr float kRotorHalfThickness = 0.47112F;

// Eye positions measured from the V7 seat cushions. The pilot sits in the
// raised rear seat; the passenger occupies the lower front seat.
constexpr float kPilotForward = 3.99737F;
constexpr float kPassengerForward = 6.13886F;
constexpr float kPilotEyeAboveMast = 3.21217F;
constexpr float kPassengerEyeAboveMast = 2.71245F;
constexpr float kBoardReach = 12.0F;

constexpr float kMaxHealth = 3000.0F;
constexpr float kWhiteSmokeHealth = kMaxHealth * 0.80F; // 2400 HP
constexpr float kBlackSmokeHealth = kMaxHealth * 0.50F; // 1500 HP
constexpr float kCriticalHealth = kMaxHealth * 0.30F;   // 900 HP
constexpr float kVerticalContactDamagePerSecond = 250.0F;
constexpr float kGearUpClearance = 15.0F;
constexpr float kGearDownClearance = 5.0F;
constexpr float kLowClearance = 10.0F;
constexpr float kCruiseScale = 3.0F;
constexpr float kSprintScale = 6.0F;
constexpr float kAccelerationSeconds = 2.5F;

// Model attachment points, relative to the body pivot and in voxel units.
// The renderer applies these before kModelScale. Gear retraction is local -Z.
constexpr float kFrontGearOffset[3] = {-70.0F, 0.0F, -13.0F};
// The single uploaded gear is the 13-voxel-high front model. All three
// anchors use Z=-13 so every tyre has the same ground contact height.
constexpr float kRearLeftGearOffset[3] = {0.0F, -18.0F, -13.0F};
constexpr float kRearRightGearOffset[3] = {0.0F, 18.0F, -13.0F};
constexpr float kTailRotorOffset[3] = {70.0F, -4.0F, -41.0F};
constexpr float kGearRetractVoxels = 11.0F;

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

inline float WrapAngle(float angle) {
	constexpr float kPi = 3.14159265358979323846F;
	while (angle > kPi)
		angle -= 2.0F * kPi;
	while (angle < -kPi)
		angle += 2.0F * kPi;
	return angle;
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
};

inline void Step(State& s, const Input& input, float dt) {
	constexpr float kPi = 3.14159265358979323846F;
	const float oldYaw = s.yaw;

	// Any occupant spins both rotors. With nobody aboard they stop at once.
	s.rotor = input.occupied ? 1.0F : 0.0F;

	if (input.piloted) {
		const float yawDelta = WrapAngle(input.yaw - s.yaw);
		const float maxYawStep = (85.0F * kPi / 180.0F) * dt;
		s.yaw = WrapAngle(s.yaw + Clamp(yawDelta, -maxYawStep, maxYawStep));
	}
	s.yawRate = dt > 0.0F ? WrapAngle(s.yaw - oldYaw) / dt : 0.0F;

	const float fx = std::cos(s.yaw);
	const float fy = std::sin(s.yaw);
	const float rx = -fy;
	const float ry = fx;
	const bool moving = input.piloted &&
	  (std::fabs(input.forward) > 0.01F || std::fabs(input.strafe) > 0.01F ||
	   std::fabs(input.lift) > 0.01F);
	const float requestedScale = !moving ? 1.0F :
	  (s.clearance < kLowClearance ? 1.0F :
	   (input.sprint ? kSprintScale : kCruiseScale));
	// Acceleration from the minimum to the requested maximum takes 2.5 s.
	// Releasing the input uses the linear sprint-rate deceleration.
	const float scaleRate = requestedScale >= s.speedScale
	  ? (requestedScale - 1.0F) / kAccelerationSeconds
	  : (kSprintScale - 1.0F) / kAccelerationSeconds;
	s.speedScale = Approach(s.speedScale, requestedScale, scaleRate * dt);
	if (s.clearance < kLowClearance)
		s.speedScale = 1.0F;

	const float forwardBase = input.forward >= 0.0F ? 5.0F : 2.5F;
	const float forwardSpeed = forwardBase * s.speedScale;
	const float strafeSpeed = 3.0F * s.speedScale;
	const float liftBase = input.lift >= 0.0F ? 2.5F : 3.0F;
	const float liftSpeed = liftBase * s.speedScale;
	float targetVx = 0.0F;
	float targetVy = 0.0F;
	float targetVz = 0.0F;

	if (input.piloted) {
		targetVx = fx * input.forward * forwardSpeed + rx * input.strafe * strafeSpeed;
		targetVy = fy * input.forward * forwardSpeed + ry * input.strafe * strafeSpeed;
		// Game Z grows downward: a positive collective input climbs.
		targetVz = -input.lift * liftSpeed;
	} else {
		// An unoccupied aircraft settles instead of hovering indefinitely.
		s.vz = std::min(s.vz + 8.0F * dt, 8.0F);
	}

	if (input.piloted && moving) {
		// speedScale is the single acceleration ramp. Tracking it directly
		// avoids a second smoothing lag: every effective axis speed reaches
		// its requested x3/x6 maximum after exactly 2.5 seconds.
		s.vx = targetVx;
		s.vy = targetVy;
		s.vz = targetVz;
	} else {
		const float horizontalRate = input.piloted
		  ? (5.0F * kSprintScale) / kAccelerationSeconds
		  : 1.5F;
		s.vx = Approach(s.vx, targetVx, horizontalRate * dt);
		s.vy = Approach(s.vy, targetVy, horizontalRate * dt);
		if (input.piloted) {
			const float verticalRate = (3.0F * kSprintScale) / kAccelerationSeconds;
			s.vz = Approach(s.vz, targetVz, verticalRate * dt);
		}
	}

	if (s.clearance < kLowClearance) {
		// The low-altitude limit is a hard clamp, including while slowing
		// from a sprint, not merely a lower target for the next approach.
		float forwardVelocity = s.vx * fx + s.vy * fy;
		float sideVelocity = s.vx * rx + s.vy * ry;
		forwardVelocity = Clamp(forwardVelocity, -2.5F, 5.0F);
		sideVelocity = Clamp(sideVelocity, -3.0F, 3.0F);
		s.vx = fx * forwardVelocity + rx * sideVelocity;
		s.vy = fy * forwardVelocity + ry * sideVelocity;
		s.vz = Clamp(s.vz, -2.5F, 3.0F);
	}

	s.x += s.vx * dt;
	s.y += s.vy * dt;
	s.z += s.vz * dt;
	s.z = std::max(3.0F, s.z);

	if (input.occupied) {
		// Climbing adds main-rotor speed, descending removes it. Yaw rate adds
		// tail-rotor speed in either direction.
		const float collective = Clamp(-s.vz, -6.0F, 18.0F);
		const float mainSpeed = std::max(8.0F, 35.0F + collective * 2.2F);
		const float tailSpeed = 18.0F + std::fabs(s.yawRate) * 2.5F;
		s.rotorAngle = WrapAngle(s.rotorAngle + dt * mainSpeed);
		s.tailRotorAngle = WrapAngle(s.tailRotorAngle + dt * tailSpeed);
	}

	if (s.clearance > kGearUpClearance)
		s.gear = Approach(s.gear, 1.0F, dt / 1.2F);
	else if (s.clearance <= kGearDownClearance)
		s.gear = Approach(s.gear, 0.0F, dt / 1.2F);
}

inline void SeatOffset(int seat, float& forward, float& side, float& up) {
	forward = seat == 0 ? kPilotForward : kPassengerForward;
	side = 0.0F;
	up = seat == 0 ? -kPilotEyeAboveMast : -kPassengerEyeAboveMast;
}

} // namespace helicopter
} // namespace training
