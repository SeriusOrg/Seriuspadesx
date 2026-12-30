/*
 Copyright (c) 2026 Simon Laik

 Shared, dependency-free flight constants and integration for the STALKAH
 helicopter. The server owns the authoritative state; clients use the same
 constants for seat placement and model scale.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace training {
namespace helicopter {

constexpr int kSeatCount = 2;
constexpr int kNoPlayer = -1;
constexpr float kModelScale = 0.11F;
constexpr float kHalfLength = 5.5F;
constexpr float kHalfWidth = 1.8F;
constexpr float kHeight = 4.5F;
constexpr float kCollisionSetback = 1.8F;
constexpr float kPilotForward = 2.6F;
constexpr float kPassengerForward = 0.9F;
constexpr float kSeatHipBelowMast = 2.3F;
constexpr float kBoardReach = 4.0F;
constexpr int kLeaveSeat = 255;

// Positive is the aircraft's right side, negative its left side. The pie menu
// offers the pilot seat from the left and the passenger seat from the right.
inline float LocalSide(float x, float y, float centerX, float centerY, float yaw) {
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float dx = x - (centerX - fx * kCollisionSetback);
	const float dy = y - (centerY - fy * kCollisionSetback);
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
	float rotor = 0.0F;
	float rotorAngle = 0.0F;
};

struct Input {
	float forward = 0.0F; // -1 .. 1
	float strafe = 0.0F;  // -1 .. 1
	float lift = 0.0F;    // -1 .. 1, positive climbs
	float yaw = 0.0F;     // desired absolute yaw, radians
	bool piloted = false;
};

inline void Step(State &s, const Input &input, float dt) {
	constexpr float kPi = 3.14159265358979323846F;
	s.rotor = Approach(s.rotor, input.piloted ? 1.0F : 0.0F, dt / 1.5F);

	if (input.piloted) {
		const float yawDelta = WrapAngle(input.yaw - s.yaw);
		const float maxYawStep = (85.0F * kPi / 180.0F) * dt;
		s.yaw = WrapAngle(s.yaw + std::max(-maxYawStep,
		                                   std::min(maxYawStep, yawDelta)));
	}

	const float fx = std::cos(s.yaw);
	const float fy = std::sin(s.yaw);
	const float rx = -fy;
	const float ry = fx;
	const float forwardSpeed = input.forward >= 0.0F ? 5.0F : 2.5F;
	float targetVx = 0.0F;
	float targetVy = 0.0F;
	float targetVz = 0.0F;

	if (input.piloted) {
		targetVx = (fx * input.forward * forwardSpeed) +
		           (rx * input.strafe * 3.0F);
		targetVy = (fy * input.forward * forwardSpeed) +
		           (ry * input.strafe * 3.0F);
		// Game Z grows downward: a positive collective input climbs.
		targetVz = input.lift >= 0.0F ? -input.lift * 2.5F
		                              : -input.lift * 3.0F;
	} else {
		// An unoccupied aircraft settles instead of hovering indefinitely.
		s.vz = std::min(s.vz + 8.0F * dt, 8.0F);
	}

	const float acceleration = input.piloted ? 4.0F : 1.5F;
	s.vx = Approach(s.vx, targetVx, acceleration * dt);
	s.vy = Approach(s.vy, targetVy, acceleration * dt);
	if (input.piloted)
		s.vz = Approach(s.vz, targetVz, acceleration * dt);

	s.x += s.vx * dt;
	s.y += s.vy * dt;
	s.z += s.vz * dt;
	s.z = std::max(3.0F, s.z);
	s.rotorAngle = WrapAngle(s.rotorAngle + dt * (2.0F + s.rotor * 35.0F));
}

inline void SeatOffset(int seat, float &forward, float &side, float &up) {
	forward = seat == 0 ? kPilotForward : kPassengerForward;
	side = 0.0F;
	up = -kSeatHipBelowMast;
}

} // namespace helicopter
} // namespace training
