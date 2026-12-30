#include "HelicopterEntity.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include "Client.h"
#include "IModel.h"
#include "IRenderer.h"
#include "Player.h"
#include "World.h"
#include <Core/Debug.h>
#include <Training/HelicopterFlight.h>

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

bool RayHitsBody(const Vector3& eye, const Vector3& front,
                 const Vector3& position, float yaw, float reach) {
	// Slab test in the aircraft's local frame. This is the same oriented box
	// used by BodyDistance, so aiming at the nose or tail works as well as the
	// centre, without the generous cone a small container can use.
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	const float rx = -fy, ry = fx;
	const float dx = eye.x - (position.x - fx * heli::kCollisionSetback);
	const float dy = eye.y - (position.y - fy * heli::kCollisionSetback);
	const float origins[3] = {dx * fx + dy * fy, dx * rx + dy * ry,
	                          eye.z - position.z};
	const float directions[3] = {front.x * fx + front.y * fy,
	                             front.x * rx + front.y * ry, front.z};
	const float lower[3] = {-heli::kHalfLength, -heli::kHalfWidth, -heli::kHeight};
	const float upper[3] = {heli::kHalfLength, heli::kHalfWidth, 0.0F};
	float tMin = 0.0F, tMax = reach;
	for (int axis = 0; axis < 3; ++axis) {
		if (std::fabs(directions[axis]) < 0.000001F) {
			if (origins[axis] < lower[axis] || origins[axis] > upper[axis])
				return false;
			continue;
		}
		float a = (lower[axis] - origins[axis]) / directions[axis];
		float b = (upper[axis] - origins[axis]) / directions[axis];
		if (a > b)
			std::swap(a, b);
		tMin = std::max(tMin, a);
		tMax = std::min(tMax, b);
		if (tMin > tMax)
			return false;
	}
	return tMax >= 0.0F && tMin <= reach;
}
}

HelicopterEntity*& HelicopterEntity::Current() {
	static HelicopterEntity* current = nullptr;
	return current;
}

HelicopterEntity::HelicopterEntity(Client& client) : client(client) {
	// Only the original prototypes are used. The non-free placeholders are
	// neither read nor redistributed by this feature.
	try {
		fuselage = client.GetRenderer().RegisterModel(
		  "Models/Vehicules/HeliCombatPrototype1.kv6");
	} catch (const std::exception& ex) {
		SPLog("Helicopter fuselage unavailable: %s", ex.what());
	}
	try {
		rotorModel = client.GetRenderer().RegisterModel(
		  "Models/Vehicules/HeliCombatPrototype2.kv6");
	} catch (const std::exception& ex) {
		SPLog("Helicopter rotor unavailable: %s", ex.what());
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
	const float dx = at.x - (position.x - fx * heli::kCollisionSetback);
	const float dy = at.y - (position.y - fy * heli::kCollisionSetback);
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
			player->SetWeaponInput(WeaponInput());
		}
	}
}

void HelicopterEntity::Apply(const ServerHelicopterState& state) {
	dead = false;
	targetPosition = state.position;
	targetYaw = state.yaw;
	targetRotor = std::max(0.0F, std::min(1.0F, state.rotor));
	seats = state.seats;
	if (!initialized) {
		position = targetPosition;
		yaw = targetYaw;
		rotor = targetRotor;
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
	rotor = heli::Approach(rotor, targetRotor, dt / 1.5F);
	rotorAngle = heli::WrapAngle(rotorAngle + dt * (2.0F + rotor * 35.0F));
	ApplyOccupants();
	return true;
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
		// Both original KV6 files share the mast pivot. The extra local Z turn
		// therefore spins the five-blade rotor without moving it off the fuselage.
		param.matrix = Matrix4::Translate(position) *
		  Matrix4::Rotate(MakeVector3(0.0F, 0.0F, 1.0F), yaw + kPi) *
		  Matrix4::Rotate(MakeVector3(0.0F, 0.0F, 1.0F), rotorAngle) *
		  Matrix4::Scale(heli::kModelScale);
		client.GetRenderer().RenderModel(*rotorModel, param);
	}
}

bool HelicopterEntity::ParseSnapshotBody(const std::uint8_t* body,
  std::size_t size, ServerHelicopterState& state) {
	// present(1), position(12), velocity(12), yaw(4), rotor(4), seats(2)
	if (!body || size != 35 || (body[0] != 0 && body[0] != 1))
		return false;
	ServerHelicopterState made;
	made.present = body[0] != 0;
	made.position = MakeVector3(ReadF32(body + 1), ReadF32(body + 5), ReadF32(body + 9));
	made.velocity = MakeVector3(ReadF32(body + 13), ReadF32(body + 17), ReadF32(body + 21));
	made.yaw = ReadF32(body + 25);
	made.rotor = ReadF32(body + 29);
	made.seats = {body[33] == 255 ? -1 : static_cast<int>(body[33]),
	              body[34] == 255 ? -1 : static_cast<int>(body[34])};
	if (!Finite(made.position) || !Finite(made.velocity) ||
	    !std::isfinite(made.yaw) || !std::isfinite(made.rotor) ||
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
		if (Current())
			Current()->dead = true;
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
	if (entity->BodyDistance(at) > heli::kBoardReach ||
	    !RayHitsBody(eye, front, entity->position, entity->yaw, kAimReach))
		return -1;
	// Use the latest authoritative snapshot for the side choice, while the ray
	// above follows the interpolated model the player actually sees.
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

} // namespace client
} // namespace spades
