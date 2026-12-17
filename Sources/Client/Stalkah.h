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

#include <Core/Math.h>

#include "GameMap.h"

namespace spades {
	namespace client {

		class Client;
		class Grenade;
		class World;

		/**
		 * The loot mode's client-side satellite.
		 *
		 * Every word the mode speaks on the client - the placed mines'
		 * beeps and seats, the smoke tin's shroud, the trips a blast or a
		 * shot speaks - lives in this pair of files, so the base sources
		 * keep only the one-line links that hand the mode its moments
		 * (Client and Grenade befriend it for the few private words
		 * those links cannot pass along).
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

			/** A pellet's own test: any mine the shot passes
			 *  within half a block of answers the next tick. */
			static void ShotVsMines(World&, const Vector3& muzzle,
				const Vector3& dir,
				const GameMap::RayCastResult&);
		};

	} // namespace client
} // namespace spades
