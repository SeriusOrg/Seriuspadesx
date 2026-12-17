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
 along with OpenSpades.	 If not, see <http://www.gnu.org/licenses/>.

 */

#pragma once

#include <Core/Math.h>

#define GRENADE_DAMAGE_RADIUS 16
#define GRENADE_DAMAGE_SCALAR 4096

namespace spades {
	namespace client {
		class World;

		class Grenade {
			World& world;
			int ownerId;
			float fuse;
			Vector3 position;
			Vector3 velocity;
			// The loot mode's own word: a smoke tin flies and
			//	lands as a cloud, not a blast; a mine sits on
			//	a face, a watcher or a wick.
			int kind;
			// The mine owner's team, read once at the birth:
			// the watcher tells its walkers by it.
			int teamId;
			// The mine's own seat: the block its placing
			// ray met, whose leaving the map - torn by a
			// blast or dug away - ends the wait.
			IntVector3 support;
			bool supportSet = false;

			// FIXME: this actually shouldn't be here because
			//		  the orientation is actually not a part of grenade physics...
			Quaternion orientation;

			void Explode();

			// The watcher's own read: an enemy alive inside
			// the mine's reach, the three blocks the server's
			// watch reads as well.
			bool EnemyWithinReach() const;

		public:
			Grenade(World&, int ownerId, Vector3 pos, Vector3 vel,
			         float fuse, int kind = 0);
			~Grenade();

			/** @return true when exploded. */
			bool Update(float dt);

			/** @return -1 if dropped under water, 1 if bounced, 2 when sound should be played. */
			int MoveGrenade(float fsynctics);

			// adapted from: https://github.com/piqueserver/piqueserver/blob/master/pyspades/world.pyx#L368
			/** @return damage given to a player standing at ``playerPosition``.*/
			int GetDamage(const Vector3& playerPosition) const;

			int GetOwnerId() const { return ownerId; }
			Vector3 GetPosition() const { return position; }
			Vector3 GetVelocity() const { return velocity; }
			Quaternion GetOrientation() const { return orientation; }
			float GetFuse() const { return fuse; }
			bool IsSmoke() const { return kind == 1; }
			/** The loot mode's mine: no flight, a face holds
			 *  it - a watcher, or a wick. */
			bool IsMine() const { return kind == 2 || kind == 3; }
			bool IsWatchMine() const { return kind == 2; }
			bool IsWickMine() const { return kind == 3; }
			/** The loot mode's C4: the frag's own flight, then
			 *  a wait no fuse ever burns down - the remote's
			 *  word is the only end it has. */
			bool IsC4() const { return kind == 4; }
			/** The remote's press: the wait is over, the next
			 *  tick pays the blast. */
			void Blast() {
				if (kind == 4)
					fuse = 0.0F;
			}
			/** The mine's seat, the block its placing ray
			 *  met: the seat's taking damage is the mine's
			 *  own end. */
			void SetSupport(IntVector3 blk) {
				support = blk;
				supportSet = true;
			}
			/** The wait is over, whatever word ended it: the
			 *  next tick pays the blast. */
			void Trip() {
				if (kind == 2 || kind == 3)
					fuse = 0.0F;
			}
			int GetKind() const { return kind; }
		};
	} // namespace client
} // namespace spades