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

#include "Stalkah.h"

#include <unordered_map>

#include <Core/FileManager.h>
#include <Core/TMPUtils.h>

#include "Client.h"
#include "Grenade.h"
#include "IAudioChunk.h"
#include "IAudioDevice.h"
#include "SmokeSpriteEntity.h"
#include "World.h"

namespace {
	// The mines' two ledgers, keyed by each plate's own
	// pointer: the fuse each read the frame before, the
	// block each was sat on. A fresh placement overwrites
	// its own address; the frame's purge keeps both
	// honest when a plate leaves the field.
	std::unordered_map<const Grenade*, float> gBeepLedger;
	std::unordered_map<const Grenade*, IntVector3> gSeats;
}

namespace spades {
	namespace client {

		void Stalkah::MinesFrame(Client& c) {
			const auto& grenades =
			  c.world->GetAllGrenades();
			for (const auto& nade : grenades) {
				if (!nade->IsMine())
					continue;
				// The seat's own word: the block the placing ray
				// met leaving the map - torn by a blast or dug
				// away - ends the wait the next tick.
				auto seat = gSeats.find(nade.get());
				if (seat != gSeats.end()) {
					const Handle<GameMap>& m =
						  c.world->GetMap();
					if (m && !m->IsSolid(seat->second.x,
						                   seat->second.y,
						                   seat->second.z))
						nade->fuse = 0.0F;
				}
				// The plate speaks its tell: a beep a second
				// while it sits, the watcher's last second and
				// the wick's last two turning to the quick
				// word - the ear reads at the plate itself what
				// the red blink once said.
				const float fuse = nade->GetFuse();
				float& prev = gBeepLedger[nade.get()];
				int beep = 0; // 1 the quick word, 2 the slow
				if (nade->IsWickMine()) {
					// the wick burns its ten: a beep a second,
					// the last two the quick word, a third of a
					// second apart
					if (fuse > 2.0F) {
						if (static_cast<int>(fuse) <
							    static_cast<int>(prev))
							beep = 2;
					} else {
						static const float kLast[6] = {
							2.0F, 1.67F, 1.34F, 1.01F, 0.68F, 0.35F};
						for (float mark : kLast)
							if (prev > mark && fuse <= mark) {
								beep = 1;
								break;
							}
					}
				} else {
					// the watcher holds on its long fuse: a beep
					// a second it holds, the enemy's step snaps
					// it to a one-second triple
					if (fuse > 1.5F) {
						if (static_cast<int>(fuse) <
							    static_cast<int>(prev))
							beep = 2;
					} else {
						static const float kTrip[3] = {
							0.99F, 0.7F, 0.4F};
						for (float mark : kTrip)
							if (prev > mark && fuse <= mark) {
								beep = 1;
								break;
							}
					}
				}
				prev = fuse;
				if (beep != 0 && !c.IsMuted()) {
					Handle<IAudioChunk> ch =
						  c.audioDevice->RegisterSound(
							    beep == 1
								      ? "Sounds/Feedback/Beep1.opus"
								      : "Sounds/Feedback/Beep2.opus");
					c.audioDevice->Play(ch.GetPointerOrNull(),
						                    nade->GetPosition(),
						                    AudioParam());
				}
			}
			// The ledgers keep only the living: a plate gone
			// from the field takes its pages with it.
			for (auto it = gBeepLedger.begin();
				     it != gBeepLedger.end();) {
				bool found = false;
				for (const auto& nade : grenades) {
					if (nade.get() == it->first) {
						found = true;
						break;
					}
				}
				if (!found)
					it = gBeepLedger.erase(it);
				else
					++it;
			}
			for (auto it = gSeats.begin(); it != gSeats.end();) {
				bool found = false;
				for (const auto& nade : grenades) {
					if (nade.get() == it->first) {
						found = true;
						break;
					}
				}
				if (!found)
					it = gSeats.erase(it);
				else
					++it;
			}
		}

		void Stalkah::GrowSmoke(Client& c, const Grenade& g) {
			const Vector4 gray =
				  MakeVector4(0.78F, 0.78F, 0.78F, 0.85F);
			// The spread: a wide ring of low sprites,
			// swelling fast at first, damped to rest at
			// the reach - the low ones living just past
			// ten seconds, thinning away first from the
			// ground.
			for (int i = 0; i < 24; ++i) {
				auto ent = stmp::make_unique<SmokeSpriteEntity>(
					  c, gray, 12.0F,
					  SmokeSpriteEntity::Type::Steady);
				const Vector3 jitter =
					  MakeVector3(
						    (SampleRandomFloat() - 0.5F) * 9.0F,
						    (SampleRandomFloat() - 0.5F) * 9.0F,
						    -SampleRandomFloat() * 2.5F);
				ent->SetTrajectory(
					  g.GetPosition() + jitter,
					  MakeVector3(
						    (SampleRandomFloat() - 0.5F) * 0.1F,
						    (SampleRandomFloat() - 0.5F) * 0.1F,
						    -(0.03F + SampleRandomFloat() * 0.04F)),
						  0.4F, 0.0F);
				ent->SetRotation(SampleRandomFloat() * kTwoPi);
				ent->SetRadius(
					  2.6F + SampleRandomFloat() * 0.6F,
					  1.2F, 0.5F);
				ent->SetLifeTime(
					  13.0F + SampleRandomFloat() * 0.5F,
					  0.4F, 3.0F);
				ent->SetBlockHitAction(BlockHitAction::Ignore);
				c.AddLocalEntity(std::move(ent));
			}
			// The climb: the sprites stand the column, each
			// higher one waking later than the one below,
			// so the shroud reads as rising slow - and the
			// crown outlives the ground, the fade working
			// its way up.
			for (int i = 0; i < 14; ++i) {
				const float h = i / 13.0F; // ground to crown
				auto ent = stmp::make_unique<SmokeSpriteEntity>(
					  c, gray, 12.0F,
					  SmokeSpriteEntity::Type::Steady);
				ent->SetTrajectory(
					  g.GetPosition() +
						    MakeVector3(
							      (SampleRandomFloat() - 0.5F) * 2.5F,
							      (SampleRandomFloat() - 0.5F) * 2.5F,
							      -1.5F - h * 13.0F),
						    MakeVector3(
							      (SampleRandomFloat() - 0.5F) * 0.05F,
							      (SampleRandomFloat() - 0.5F) * 0.05F,
							      -(0.06F + SampleRandomFloat() * 0.05F)),
							    0.3F, 0.0F);
				ent->SetRotation(SampleRandomFloat() * kTwoPi);
				ent->SetRadius(
					  2.2F + SampleRandomFloat() * 0.6F,
					  0.25F, 0.9F);
				ent->SetLifeTime(
					  13.0F + h * 3.0F,
					  0.4F + h * 7.0F, 3.0F);
				ent->SetBlockHitAction(BlockHitAction::Ignore);
				c.AddLocalEntity(std::move(ent));
			}
			// The hiss, when the set carries one, is the
			// whole sound of it.
			if (!c.IsMuted() && FileManager::FileExists(
				      "Sounds/Weapons/Grenade/Smoke.opus")) {
				Handle<IAudioChunk> ch =
					  c.audioDevice->RegisterSound(
						    "Sounds/Weapons/Grenade/Smoke.opus");
				const float blocks =
					  (c.lastSceneDef.viewOrigin - g.GetPosition())
					    .GetLength();
				AudioParam param;
				param.volume = 6.0F / (1.0F + blocks / 10.0F);
				c.audioDevice->PlayLocal(ch.GetPointerOrNull(),
					                       param);
			}
		}

		void Stalkah::BlastTripsMines(World& w, const Vector3& origin) {
			// The shock is a word any plate within five
			// blocks answers the next tick, the same the
			// shot and the dug-away seat speak.
			for (const auto& nade : w.GetAllGrenades()) {
				if (!nade->IsMine())
					continue;
				if ((nade->GetPosition() - origin)
					      .GetSquaredLength() < 25.0F)
					nade->fuse = 0.0F;
			}
		}

		void Stalkah::SeatMine(Grenade& nade, IntVector3 seat) {
			// A fresh placement overwrites its own address,
			// so a recycled pointer never inherits a seat.
			gSeats[&nade] = seat;
		}

		void Stalkah::ShotVsMines(World& w, const Vector3& muzzle,
			const Vector3& dir,
			const GameMap::RayCastResult& result) {
			// A pellet passing within the plate's own width
			// trips it, the map's word still standing - a
			// face between the muzzle and the plate keeps
			// it seated.
			const float rayLen = result.hit
				  ? (result.hitPos - muzzle).GetLength()
				  : 256.0F;
			for (const auto& held : w.GetAllGrenades()) {
				if (!held->IsMine())
					continue;
				const Vector3 rel =
					  held->GetPosition() - muzzle;
				float along = Dot(rel, dir);
				if (along < 0.0F)
					along = 0.0F;
				if (along > rayLen)
					along = rayLen;
				if ((muzzle + dir * along -
					     held->GetPosition())
					       .GetSquaredLength() < 0.25F)
					held->fuse = 0.0F;
			}
		}

	} // namespace client
} // namespace spades
