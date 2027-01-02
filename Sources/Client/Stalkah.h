/*
 Copyright (c) 2026 ZeroSpades developers.

 This file is part of ZeroSpades, a fork of OpenSpades.

 ZeroSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 ZeroSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with ZeroSpades.  If not, see <http://www.gnu.org/licenses/>.

 */

#pragma once

#include <memory>
#include <string>
#include <vector>

#include <Core/Math.h>

#include "GameMap.h"
#include "IModel.h"
#include "NetProtocol.h"
#include "PieMenu.h"

class asIScriptObject;

namespace spades {
	class Grenade;

	namespace client {

		class Client;
		class Grenade;
		class IWorldListener;
		class Player;
		class World;
		struct SceneDefinition;

		/**
		 * The loot mode's client-side satellite.
		 *
		 * Every word the mode speaks on the client - the placed mines'
		 * beeps and seats, the smoke tin's shroud, the trips a blast or a
		 * shot speaks - lives in this pair of files, so the base sources
		 * keep only the one-line links that hand the mode its moments
		 * (Client, Player and Grenade befriend it for the few private
		 * words those links cannot pass along).
		 */
		struct Stalkah {
			/** A frame of the placed mines' life: seats watched,
			 *  beeps spoken, both ledgers purged of the dead. */
			static void MinesFrame(Client&);

			/** The smoke tin's landing: a shroud that grows wide,
			 *  then tall, and thins away from the ground up. */
			static void GrowSmoke(Client&, const Grenade&);

			/** A blast's shock: any mine sitting within five
			 *  blocks of it answers the next tick. */
			static void BlastTripsMines(World&, const Vector3& origin);

			/** The mine's seat, the block its placing ray met. */
			static void SeatMine(Grenade&, IntVector3 seat);

			/** The face a placed mine rests on: the seat's
			 *  own word, the ground's when none is held. */
			static Vector3 MineRest(const Grenade&);

			/** A pellet's own test: any mine the shot passes
			 *  within half a block of answers the next tick. The
			 *  places it trips come back out: the shot's own
			 *  word to the server. */
			static void ShotVsMines(World&, const Vector3& muzzle,
				const Vector3& dir,
				const GameMap::RayCastResult&,
				std::vector<Vector3>* tripped = nullptr);

			/** The kinds the loot mode's grenades are born with:
			 *  no byte the frag, one the tin, two the watcher,
			 *  three the wick, four the C4 charge. The pages live
			 *  in this file's own ledger, not on the grenade: the
			 *  base Grenade stays stock. */
			static int KindOf(const Grenade&);
			static bool IsSmoke(const Grenade&);
			static bool IsMine(const Grenade&);
			static bool IsWatchMine(const Grenade&);
			static bool IsWickMine(const Grenade&);
			static bool IsC4(const Grenade&);
			/** The remote's press on a charge: the wait ends, the
			 *  next tick pays the blast. */
			static void Blast(Grenade&);

			/** The births: a grenade booked with its kind and,
			 *  when a watcher, the team its owner stood on. */
			static std::unique_ptr<Grenade> NewGrenade(
				World&, int ownerId, Vector3 pos, Vector3 vel,
				float fuse, int kind);
			/** Fires a looted rocket launcher, or returns false for a bullet gun. */
			static bool FireRocket(Player&, const Vector3& muzzle,
				const Vector3& dir);
			static std::unique_ptr<Grenade> NetGrenade(
				World&, int ownerId, Vector3 pos, Vector3 vel,
				float fuse, NetPacketReader&);
			/** The C4-blast word off the wire: every charge the
			 *  named hand threw goes off together. */
			static void WireBlastC4(World*, NetPacketReader&);
			/** The shot-mine word off the wire: the plate the
			 *  place names goes off on this eye as well. */
			static void WireShotMine(World*, NetPacketReader&);
			/** The Ztalkah packet's whole reading: the word the
			 *  base client only hands over. */
			static void ZtalkahWord(Client*, NetPacketReader&,
				bool hasExtension);
			// The aircraft's small base-client links. Its seat registry, mounted
			// input path and rendering otherwise live in the mode's own files.
			static bool HelicopterMounted(Client&, int playerId);
			static bool HelicopterMounted(World&, int playerId);
			static bool HelicopterLocalMounted(Client&);
			static void ApplyHelicopterCamera(Client&, SceneDefinition&);
			static bool HelicopterLocalUpdate(Client&, Player&);
			static void PushLocalPlayerOutOfHelicopter(Player&, World&);
			static bool HelicopterRayCastShot(World&, int playerId,
				const Vector3& muzzle, const Vector3& dir,
				float& dist2D, Vector3& hitPos);
			static void NotifyHelicopterShotHit(IWorldListener*, Player&,
				const Vector3& hitPos);
			/** Returns the first map or hull hit along one rocket step. */
			static bool RocketHit(Client&, const Handle<GameMap>& map,
				const Vector3& prevPos, const Vector3& position,
				const Vector3& stepVec, float step, bool podRocket,
				bool& hullCollisionArmed, Vector3& hitPos);

			/** The mode's own word on this client: the host's, or
			 *  the wire's for a second client over the LAN. */
			static bool IsMode(Client&);
			/** The waves: the loot mode's own minimap cue. */
			static void Wave(Client&, Vector3 pos, float radius);
			/** How far the followed player's noises carry, in
			 *  blocks: the ranges the minimap's waves travel.
			 *  The zombies' own hearing, when it lands on the
			 *  server, mirrors these words. Only the plainly
			 *  audible noises carry a wave; the quiet ones
			 *  stay off the minimap and out of the aggro. */
			static constexpr float kWaveRangeFootstep = 8.0F;
			static constexpr float kWaveRangeSprint = 12.0F;
			static constexpr float kWaveRangeLand = 12.0F;
			static constexpr float kWaveRangeSpadeHit = 36.0F;
			static constexpr float kWaveRangeGrenadeExplode = 24.0F;

			/** The waits the placed mines keep: the wick burns
			 *  its ten down, the watcher holds until an enemy
			 *  walks its reach, then pays the same one second
			 *  the server books for the blast. */
			static bool HoldsTheWait(const Grenade&);
			static bool WaitFrame(Grenade&, float dt);
			static bool EnemyWithinReach(const Grenade&);

			/** The tool's own presses: the mine's plant, the
			 *  remote's word, the throws and their pockets, the
			 *  emptied kind's hand-over. */
			static bool MineToolSelected(const Player&);
			static void MinePresses(Player&, bool watcher, bool wick);
			static void RemotePress(Player&, bool pressed);
			static bool StrayThrowPlants(Player&);
			static std::unique_ptr<Grenade> ThrownGrenade(
				Player&, Vector3 muzzle, Vector3 vel, float fuse);
			static void PayThrown(Player&);
			static bool HasLiveC4(const Player&);
			static void PlaceMine(Player&, bool wick);
			static void HandOverEmptyKind(Player&);

			/** The loot windows' pages, moved off the base
			 *  client: the pie's own page, the chat's tiles,
			 *  the dress and the rungs a worn gun stands on. */
			static void LootPiePage(Client&, std::vector<Pie>&,
				PieContext);
			static bool LootChatWord(Client&,
				const std::string& text);
			static std::string LootDressFor(const Client&,
				int gun);
			static int LootDressTierFor(const Client&, int gun);
			static void LootRungs(const Client&, bool td, int gun,
				int& rung, int& armory);
			static void LootWeapon(Client&, Player&, bool td, int gun, int rung);

			/** Names the armory's paks to the script manager,
			 * before the dress scripts load, so their own
			 * skins join the build. */
			static void LootArmoryScripts();

			/** The charm a worn gun carries, passed only to a view
			 * skin that opted into the mode's own interface. */
			static void SetWeaponCharm(asIScriptObject* skin, int index);

			/** The loot items' flights: the models they fly,
			 *  the scales they draw at, the words the base
			 *  scene only hands over. */
			static void LootFlightSkin(Client&, const Grenade&,
				Handle<IModel>& model, float& scale,
				float usualScale, const char*& skinSaid,
				bool& mineSkin);
			static void LootFragSkin(Client&, const Grenade&,
				Handle<IModel>& model, float& scale,
				float usualScale, const char*& skinSaid,
				bool spitFlight, int throwerId);
		};

	} // namespace client
} // namespace spades
