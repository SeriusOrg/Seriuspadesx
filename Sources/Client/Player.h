/*
 Copyright (c) 2013 yvt
 based on code of pysnip (c) Mathias Kaerlev 2011-2012.

 This file is part of OpenSpades.

 OpenSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 OpenSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with OpenSpades.  If not, see <http://www.gnu.org/licenses/>.

 */

#pragma once

#include <memory>

#include "GameConstants.h"
#include <Core/Math.h>

namespace spades {
	namespace client {
		class World;
		class Weapon;

		struct PlayerInput {
			bool moveForward : 1;
			bool moveBackward : 1;
			bool moveLeft : 1;
			bool moveRight : 1;
			bool jump : 1;
			bool crouch : 1;
			bool sneak : 1;
			bool sprint : 1;

			PlayerInput()
			    : moveForward(false),
			      moveBackward(false),
			      moveLeft(false),
			      moveRight(false),
			      jump(false),
			      crouch(false),
			      sneak(false),
			      sprint(false) {}
		};

		struct WeaponInput {
			bool primary : 1;
			bool secondary : 1;
			WeaponInput() : primary(false), secondary(false) {}
		};

		class Player {
		public:
			enum ToolType { ToolSpade = 0, ToolBlock, ToolWeapon, ToolGrenade, ToolFists = 4 };
			struct HitBoxes {
				OBB3 torso;
				OBB3 limbs[3];
				OBB3 head;
			};

		private:
			World& world;

			Vector3 position;
			Vector3 velocity;
			Vector3 orientation;
			Vector3 orientationSmoothed;
			bool hasNetworkOrientation;
			Vector3 eye;
			PlayerInput input;
			WeaponInput weapInput;
			bool alive;
			bool airborne;
			bool wade;
			bool flashlightOn;
			float flashlightOnTime;
			ToolType tool;

			WeaponType weaponType;
			std::unique_ptr<Weapon> weapon;
			// The Tower Defense spade's ladder, set by the client from
			// the store's word (the local player only): the reach of
			// the swing, and how hard it bites a block. 1.0F for
			// the stock spade and every world the store never stood in.
			float spadeRangeScale = 1.0F;
			float spadeDamageScale = 1.0F;
			// True when the local player wears the RPG dress on the
			// grenade tool: the tool's press and release fire a
			// rocket instead of throwing a grenade. Set from the
			// store's word with the tiers, in ApplyWeaponTiers.
			bool rocketLauncher = false;
			// Ztalkah: whether this player carries a spade at all. The
			// loot mode's rise starts bare-handed and the spade is the
			// loot's to give; every other world owns it from the start.
			bool spadeHeld = true;
			// The same for a looted gun: none is worn until a box hands
			// one over; every other world owns one from the start.
			bool weaponHeld = true;
			// Ztalkah: whether the weapon tool asks for rounds at
			// all. A looted gun stays in the hands at zero rounds -
			// the swap key works from the weapon tool, so the tool
			// must stay reachable with an empty magazine. Every
			// other world keeps the classic gate: no rounds, no
			// selecting the gun.
			bool weaponNeedsRounds = true;
			int playerId;
			int teamId;

			int health;
			int grenades;
			// Ztalkah: the smoke tins and the mines, spent from
			// the same tool. The frag's own count keeps the
			// classic field.
			int smokes = 0;
			int mines = 0;
			int c4s = 0;
			// Ztalkah: which kind the grenade tool spends: zero
			// the frag, one the tin, two the mine, three the
			// C4. The tool's key turns it.
			int grenadeKind = 0;
			int blockStocks;
			IntVector3 blockColor;

			int pendingHealth;
			int pendingGrenades;
			int pendingBlocks;
			bool pendingRestock;
			bool pendingRestockHealth;

			int pendingAmmo;
			int pendingAmmoStock;
			bool pendingWeaponReload;

			// for making footsteps
			float moveDistance;
			int moveSteps;

			float lastClimbTime;
			float lastJumpTime;
			bool lastJump;

			// tools
			float nextSpadeTime;
			float nextDigTime;
			bool firstDig;
			float nextBlockTime;
			float nextGrenadeTime;
			bool cookingGrenade;
			float grenadeTime;
			bool blockCursorActive;
			bool blockCursorDragging;
			IntVector3 blockCursorPos;
			IntVector3 blockCursorDragPos;
			IntVector3 blockLineAnchor;
			bool hasBlockLineAnchor = false;
			bool lastSingleBlockBuildSeqDone;

			bool pendingPlaceBlock;
			bool canPending;
			IntVector3 pendingPlaceBlockPos;

			float respawnTime;

			// VR, local player only: the tools act from the hand holding them rather
			// than from the eye. The offset is from the eye, so it rides along with
			// the physics between the frames that set it.
			bool hasVRToolRay = false;
			Vector3 vrToolOffset{0.0F, 0.0F, 0.0F};
			Vector3 vrToolDirection{1.0F, 0.0F, 0.0F};
			// VR: the next grenade leaves with the hand's velocity instead of along
			// the facing.
			bool hasVRThrowVelocity = false;
			Vector3 vrThrowVelocity{0.0F, 0.0F, 0.0F};

			void MoveCorpse(float fsynctics);
			void MovePlayer(float fsynctics);
			void BoxClipMove(float fsynctics);
			bool TryUncrouch();

			void UseSpade(bool dig);
			void FireWeapon();

			void CookGrenade();
			void ThrowGrenade();
			/** The mine: placed on the aimed face, the watcher
			 *  for a left press, the wick for a right. */
			void PlaceMine(bool wick);

			/** The C4's remote: the right press that asks the
			 *  server to set off every charge this hand threw. */
			void BlastC4s();
			/** True when a charge this hand threw still waits
			 *  in the world: the remote's own claim on the
			 *  tool, the pockets emptied of spares. */
			bool HasLiveC4() const;
			/** The emptied kind's hand-over: the next kind the
			 *  tool can still wear, else the gun, else the
			 *  melee the hands keep. The C4 stays - its
			 *  remote still owes a word. */
			void HandOverEmptyKind();

		public:
			Player(World&, int pId, WeaponType wType, int tId);
			Player(const Player&) = delete;
			void operator=(const Player&) = delete;

			~Player();

			int GetId() { return playerId; }
			Weapon& GetWeapon();
			WeaponType GetWeaponType() { return weaponType; }
			/** The Tower Defense spade's ladder, set by the client from
			 * the store's word (the local player only): the reach of
			 * the swing and how hard it bites a block, as shares
			 * of the stock spade's. */
			void SetSpadeScales(float range, float damage) {
				spadeRangeScale = range;
				spadeDamageScale = damage;
			}
			/** Ztalkah: whether a spade is carried at all. The loot's
			 * own word sets it; every other world leaves it true. */
			void SetSpadeHeld(bool held) { spadeHeld = held; }
			/** Ztalkah: whether a looted gun is worn. The loot's own word
			 * sets it; every other world leaves it true. */
			void SetWeaponHeld(bool held) { weaponHeld = held; }
			/** Ztalkah: false when a worn gun stays selectable at zero
			 * rounds; every other world leaves it true. */
			void SetWeaponNeedsRounds(bool needs) { weaponNeedsRounds = needs; }
			/** True when this player's grenade tool is dressed as the
			 * RPG and fires rockets (the local player only). */
			void SetRocketLauncher(bool rocket) { rocketLauncher = rocket; }
			int GetTeamId() { return teamId; }
			bool IsTeammate(Player& p) { return teamId == p.teamId; }
			bool IsSpectator() { return teamId >= 2; }
			/** Edit Mode (extension 0x36): the server lifted this player's building
			 * limits. See `editMode`. */
			bool IsEditing() const { return editMode; }
			void SetEditMode(bool on) { editMode = on; }
			/** Returns true if this player belongs to a zombie team (see `World::IsZombieTeam`). */
			bool IsZombie();
			std::string GetTeamName();
			std::string GetName();
			int GetScore();
			IntVector3 GetColor();
			IntVector3 GetBlockColor() { return blockColor; }
			ToolType GetTool() { return tool; }
			bool IsLocalPlayer();

			PlayerInput GetInput() { return input; }
			WeaponInput GetWeaponInput() { return weapInput; }
			void SetInput(PlayerInput);
			void SetWeaponInput(WeaponInput);
			void SetTool(ToolType);
			void SetHeldBlockColor(const IntVector3& c) { blockColor = c; }
			void PlayerJump();
			bool IsBlockCursorActive() { return blockCursorActive; }
			bool IsBlockCursorDragging() { return blockCursorDragging; }
			void SetBlockCursorDragging(bool value) { blockCursorDragging = value; }
			IntVector3 GetBlockCursorPos() { return blockCursorPos; }
			IntVector3 GetBlockCursorDragPos() { return blockCursorDragPos; }
			/** Where a line begins when the button that starts it is held back
			 * a moment (a VR grip near a holster waits to see which it is, and
			 * a press during the block delay waits for it): the cursor at the
			 * press, used by the next start of a line. */
			void SetBlockLineAnchor(const IntVector3& pos) {
				blockLineAnchor = pos;
				hasBlockLineAnchor = true;
			}
			void ClearBlockLineAnchor() { hasBlockLineAnchor = false; }
			bool IsReadyToUseTool();
			bool IsToolSelectable(ToolType);

			// ammo counts
			int GetNumBlocks() { return blockStocks; }
			/** The grenades the tool spends: the selected kind's
			 *  own count, the tin's or the mine's when the tool
			 *  wears that kind. */
			int GetNumGrenades() { return GrenadeKindCount(grenadeKind); }
			/** The tins the pockets carry, whichever kind the
			 *  tool wears. */
			int GetNumSmokes() { return smokes; }
			/** The mines the pockets carry, whichever kind the
			 *  tool wears. */
			int GetNumMines() { return mines; }
			/** The C4 charges the pockets carry, whichever kind
			 *  the tool wears. */
			int GetNumC4s() { return c4s; }
			/** The server's own word for the pouch, said without a
			 * restock's side effects. */
			void SetNumGrenades(int n) { grenades = std::max(0, n); }
			/** The loot's own word for the tins: the stacks the
			 *  pockets keep. */
			void SetNumSmokes(int n) { smokes = std::max(0, n); }
			/** The loot's own word for the mines. */
			void SetNumMines(int n) { mines = std::max(0, n); }
			/** The loot's own word for the C4. */
			void SetNumC4s(int n) { c4s = std::max(0, n); }
			/** Which kind the grenade tool spends: zero the frag,
			 *  one the tin, two the mine, three the C4. The
			 *  tool's key turns it. */
			int GetGrenadeKind() const { return grenadeKind; }
			void SetGrenadeKind(int kind) { grenadeKind = kind; }
			/** One kind's own count: the frag, the tin, the
			 *  mine, the C4. */
			int GrenadeKindCount(int kind) const {
				switch (kind) {
					case 1: return smokes;
					case 2: return mines;
					case 3: return c4s;
					default: return grenades;
				}
			}
			/** The kinds the tool can still wear: the stacks
			 *  the pockets carry, plus a live C4's remote. */
			int CountGrenadeKinds() const {
				return (grenades > 0) + (smokes > 0) +
					(mines > 0) + (c4s > 0 || HasLiveC4());
			}
			/** The key's own round trip: the next kind that
			 *  carries a stack, frag, tin, mine, C4, back to
			 *  the frag. */
			int NextGrenadeKind() const {
				for (int step = 1; step <= 4; ++step) {
					const int kind = (grenadeKind + step) % 4;
					if (GrenadeKindCount(kind) > 0 ||
					    (kind == 3 && HasLiveC4()))
						return kind;
				}
				return grenadeKind;
			}
		/** The server's own word for the bricks; Ztalkah's rise carries
		 * none, whatever the birth put there. */
		void SetNumBlocks(int n) { blockStocks = std::max(0, n); }
			void Reload();
			void ReloadDone(int clip, int stock);
			void Restock(int hp, int grenades, int blocks);
			void Restock();
			void GotBlock() { blockStocks = std::min(blockStocks + 1, 50); }
			void UseBlocks(int c) { blockStocks = std::max(blockStocks - c, 0); }
			// The Tower Defense range stands its builders in a standing
			// fifty: the store's first word tops the local count back up.
			void RefillBlocks() { blockStocks = std::max(blockStocks, 50); }

			bool IsToolSpade() { return tool == ToolSpade; }
			bool IsToolBlock() { return tool == ToolBlock; }
			bool IsToolWeapon() { return tool == ToolWeapon; }
			bool IsToolGrenade() { return tool == ToolGrenade; }
			/** Ztalkah's bare hands: the whole kit until loot says otherwise. */
			bool IsToolFists() { return tool == ToolFists; }

			/**
			 * Whether this player's flashlight is lit.
			 *
			 * With the *Flashlight* extension the server switches it for every player;
			 * without it, only the local player switches its own. It starts off with
			 * each new player object and goes off on Kill Action.
			 */
			bool IsFlashlightOn() { return flashlightOn; }
			void SetFlashlightOn(bool on);

			/** World time at which the flashlight last changed state, for the fade-in. */
			float GetFlashlightOnTime() { return flashlightOnTime; }

			bool IsZoomed() { return tool == ToolWeapon && weapInput.secondary; }
			bool IsWalking() { return input.moveForward || input.moveBackward || input.moveLeft || input.moveRight; }

			void RepositionPlayer(const Vector3&);
			void SetPosition(const Vector3&);
			void SetOrientation(const Vector3&);
			void SetVelocity(const Vector3&);
			void Turn(float longitude, float latitude);

			void SetHP(int hp, HurtType, Vector3);

			void SetWeaponType(WeaponType weap);
			void SetTeam(int tId) { teamId = tId; }

			/** makes player's health 0. */
			void KilledBy(KillType, Player& killer, int respawnTime);

			bool IsAlive() { return alive; }
			/** @return world time to respawn */
			float GetTimeToRespawn();
			/** Returns player's health (local player only) */
			int GetHealth() { return health; }

			Vector3 GetPosition() { return position; }
			Vector3 GetFront(bool interpolate = false);
			Vector3 GetFront2D();
			Vector3 GetRight();
			Vector3 GetUp();
			Vector3 GetEye() { return eye; }
			Vector3 GetOrigin(); // actually not origin at all!
			Vector3 GetVelocity() { return velocity; }

			World& GetWorld() { return world; }

			bool GetWade() { return GetOrigin().z > 62.0F; }
			bool IsOnGroundOrWade() {
				return (velocity.z >= 0.0F && velocity.z < 0.017F) && !airborne;
			}

			void UpdateSmooth(float dt);
			void Update(float dt);

			float GetTimeToNextSpade();
			float GetTimeToNextDig();
			float GetTimeToNextBlock();
			float GetTimeToNextGrenade();

			float GetGrenadeCookTime();
			bool IsCookingGrenade() { return cookingGrenade; }
			
			float GetToolPrimaryDelay(ToolType);
			float GetToolSecondaryDelay(ToolType);
			bool IsFirstDig() const { return firstDig; }

			float GetWalkAnimationProgress();

			// hit tests
			HitBoxes GetHitBoxes(bool interpolate);

			/** Does approximated ray casting.
			 * @param dir normalized direction vector.
			 * @return true if ray may hit the player. */
			bool RayCastApprox(Vector3 start, Vector3 dir, float tolerance = 3.0F);

			/** Where the held tool acts from, and which way: the hand in VR, the eye
			 * and facing otherwise. */
			Vector3 GetToolOrigin() { return hasVRToolRay ? eye + vrToolOffset : eye; }
			Vector3 GetToolDirection() { return hasVRToolRay ? vrToolDirection : GetFront(); }
			void SetVRToolRay(const Vector3& offsetFromEye, const Vector3& direction) {
				hasVRToolRay = true;
				vrToolOffset = offsetFromEye;
				vrToolDirection = direction;
			}
			void ClearVRToolRay() { hasVRToolRay = false; }
			bool HasVRToolRay() const { return hasVRToolRay; }
			void SetVRThrowVelocity(const Vector3& v) {
				hasVRThrowVelocity = true;
				vrThrowVelocity = v;
			}
			void ClearVRThrowVelocity() { hasVRThrowVelocity = false; }

			/** Room-scale: moves the body sideways by `delta` as far as the map
			 * allows, per axis like BoxClipMove, never up or down.
			 * @return how far it actually moved */
			Vector3 VRPushBody(const Vector3& delta);

			AABB3 GetBox();
			bool OverlapsWith(const AABB3&);
			bool OverlapsWithBlock(const IntVector3&);
			float GetDistanceToBlock(const spades::IntVector3&);
			bool InBuildRange(const IntVector3&);
			/** Edit Mode (aosprotocol extensions/edit-mode.md): no running out of
			 * blocks, building and digging at any distance, in the air and at
			 * z 62, and builds and hits as fast as the button allows. */
			bool editMode = false;
		};
	} // namespace client
} // namespace spades