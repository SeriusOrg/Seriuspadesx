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

#include <chrono>
#include <cmath>
#include <unordered_map>
#include <utility>

#include <Gui/TrainingHost.h>
#include <Core/Debug.h>
#include <Core/FileManager.h>
#include <Core/TMPUtils.h>
#include <ScriptBindings/ScriptFunction.h>
#include <ScriptBindings/ScriptManager.h>
#include <Training/Armory.h>
#include <Training/WeaponTiers.h>

#include "Client.h"
#include "ClientUI.h"
#include "ContainerEntity.h"
#include "ContainersParser.h"
#include "Grenade.h"
#include "HelicopterEntity.h"
#include "IAudioChunk.h"
#include "IAudioDevice.h"
#include "IRenderer.h"
#include "NetClient.h"
#include "Player.h"
#include "SmokeSpriteEntity.h"
#include "Tracer.h"
#include "Weapon.h"
#include "World.h"


namespace spades {
	namespace client {

		namespace {
			constexpr int kZtalkahSubCorpseBindings = 10;
			constexpr int kZtalkahSubHelicopterState = 11;
			constexpr int kZtalkahSubHelicopterShot = 12;
			constexpr int kZtalkahSubHelicopterExplosion = 13;
constexpr int kZtalkahSubHelicopterContact = 14;

			// The mines' two ledgers, keyed by each plate's own
			// pointer: the fuse each read the frame before, the
			// block each was sat on. A fresh placement overwrites
			// its own address; the frame's purge keeps both
			// honest when a plate leaves the field.
			std::unordered_map<const Grenade*, float> gBeepLedger;
			std::unordered_map<const Grenade*, IntVector3> gSeats;
			// The births' ledger, the same keying: the kind each
			// grenade was born with, and the team its watcher
			// reads its walkers by - booked at the birth, purged
			// with the rest each frame. A fresh birth overwrites
			// its own address; a grenade born outside the mode's
			// own word keeps no page, and reads as the frag's
			// zero.
			std::unordered_map<const Grenade*,
			                  std::pair<int, int>> gBirths;

			int BirthKind(const Grenade& g) {
				const auto it = gBirths.find(&g);
				return it == gBirths.end() ? 0 : it->second.first;
			}
			int BirthTeam(const Grenade& g) {
				const auto it = gBirths.find(&g);
				return it == gBirths.end() ? -1 : it->second.second;
			}

			// The plate's own rest: the turn that stands the
			// model's lying face - the base a plate draws flat
			// on the ground - against the wall or the ceiling
			// it was placed on. The face's own normal names it.
			Quaternion FaceTurn(const Vector3& normal) {
				if (normal.x > 0.5F)
					return Quaternion{0.0F, -0.707106781F, 0.0F, 0.707106781F};
				if (normal.x < -0.5F)
					return Quaternion{0.0F, 0.707106781F, 0.0F, 0.707106781F};
				if (normal.y > 0.5F)
					return Quaternion{0.707106781F, 0.0F, 0.0F, 0.707106781F};
				if (normal.y < -0.5F)
					return Quaternion{-0.707106781F, 0.0F, 0.0F, 0.707106781F};
				if (normal.z > 0.5F)
					return Quaternion{1.0F, 0.0F, 0.0F, 0.0F};
				return Quaternion{0.0F, 0.0F, 0.0F, 1.0F};
			}

			class StalkahWeaponSkinRegistrar : public ScriptObjectRegistrar {
			public:
				StalkahWeaponSkinRegistrar()
				    : ScriptObjectRegistrar("StalkahWeaponSkin") {}
				virtual void Register(ScriptManager* manager, Phase phase) {
					asIScriptEngine* eng = manager->GetEngine();
					eng->SetDefaultNamespace("spades");
					int r;
					switch (phase) {
						case PhaseObjectType:
							r = eng->RegisterInterface("IStalkahWeaponSkin");
							manager->CheckError(r);
							break;
						case PhaseObjectMember:
							r = eng->RegisterInterfaceMethod("IStalkahWeaponSkin",
							                                "void SetCharm(int)");
							manager->CheckError(r);
							break;
						default: break;
					}
				}
			};
			static StalkahWeaponSkinRegistrar stalkahWeaponSkinRegistrar;
		}

		void Stalkah::SetWeaponCharm(asIScriptObject* obj, int index) {
			if (!obj || !obj->GetObjectType())
				return;
			asIScriptEngine* eng = obj->GetEngine();
			eng->SetDefaultNamespace("spades");
			asITypeInfo* type = eng->GetTypeInfoByName("IStalkahWeaponSkin");
			if (!type || !obj->GetObjectType()->Implements(type))
				return;
			SPADES_MARK_FUNCTION_DEBUG();
			static ScriptFunction func("IStalkahWeaponSkin", "void SetCharm(int)");
			ScriptContextHandle ctx = func.Prepare();
			int r;
			r = ctx->SetObject((void*)obj);
			ScriptManager::CheckError(r);
			r = ctx->SetArgDWord(0, (asDWORD)index);
			ScriptManager::CheckError(r);
			ctx.ExecuteChecked();
		}

		void Stalkah::MinesFrame(Client& c) {
			const auto& grenades =
			  c.world->GetAllGrenades();
			for (const auto& nade : grenades) {
				if (!IsMine(*nade))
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
				// the red flare says again.
				const float fuse = nade->GetFuse();
				float& prev = gBeepLedger[nade.get()];
				int beep = 0; // 1 the quick word, 2 the slow
				if (IsWickMine(*nade)) {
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
				// The eye's own tell as well: the red flare lights
				// at the plate on every word it speaks, as far
				// as the distance fog stands.
				const Vector3 at = nade->GetPosition();
				const float tellDistSqr =
					  (at - c.lastSceneDef.viewOrigin)
					    .GetSquaredLength2D();
				if (beep != 0 && tellDistSqr < FOG_DISTANCE_SQ) {
					DynamicLightParam l;
					l.type = DynamicLightTypePoint;
					l.origin = at - MakeVector3(0, 0, 0.1F);
					l.radius = 3.0F;
					l.color = MakeVector3(2.2F, 0.2F, 0.1F);
					c.flashDlights.push_back(l);
				}
				// The ear's word never carries past ten blocks:
				// the beep keeps to the plate's own grounds.
				if (beep != 0 && !c.IsMuted() &&
					    tellDistSqr < 10.0F * 10.0F) {
					Handle<IAudioChunk> ch =
						  c.audioDevice->RegisterSound(
							    beep == 1
								      ? "Sounds/Feedback/Beep1.opus"
								      : "Sounds/Feedback/Beep2.opus");
					c.audioDevice->Play(ch.GetPointerOrNull(),
						                    at,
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
		// The births keep only the living as well: the
		// frag's own pages go with the plates'.
		for (auto it = gBirths.begin(); it != gBirths.end();) {
			bool found = false;
			for (const auto& nade : grenades) {
				if (nade.get() == it->first) {
					found = true;
					break;
				}
			}
			if (!found)
				it = gBirths.erase(it);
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
				if (!IsMine(*nade))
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

		Vector3 Stalkah::MineRest(const Grenade& g) {
			// The face the plate was sat on: the seat's own
			// word, read off the block's centre. A plate no
			// seat holds rests the way the ground holds it.
			const auto seat = gSeats.find(&g);
			if (seat == gSeats.end())
				return Vector3(0.0F, 0.0F, -1.0F);
			const Vector3 centre(
				static_cast<float>(seat->second.x) + 0.5F,
				static_cast<float>(seat->second.y) + 0.5F,
				static_cast<float>(seat->second.z) + 0.5F);
			const Vector3 rel = g.GetPosition() - centre;
			if (rel.GetSquaredLength() < 0.01F)
				return Vector3(0.0F, 0.0F, -1.0F);
			return rel.Normalize();
		}

		void Stalkah::ShotVsMines(World& w, const Vector3& muzzle,
			const Vector3& dir,
			const GameMap::RayCastResult& result,
		std::vector<Vector3>* tripped) {
			// A pellet passing within the plate's own width
			// trips it, the map's word still standing - a
			// face between the muzzle and the plate keeps
			// it seated.
			const float rayLen = result.hit
				  ? (result.hitPos - muzzle).GetLength()
				  : 256.0F;
			for (const auto& held : w.GetAllGrenades()) {
				if (!IsMine(*held))
					continue;
				const Vector3 rel =
					  held->GetPosition() - muzzle;
				float along = Vector3::Dot(rel, dir);
				if (along < 0.0F)
					along = 0.0F;
				if (along > rayLen)
					along = rayLen;
				if ((muzzle + dir * along -
					     held->GetPosition())
					       .GetSquaredLength() < 0.25F &&
					held->fuse > 0.0F) {
					held->fuse = 0.0F;
						if (tripped)
							tripped->push_back(held->GetPosition());
					}
			}
		}

		int Stalkah::KindOf(const Grenade& g) {
			return BirthKind(g);
		}
		bool Stalkah::IsSmoke(const Grenade& g) {
			return BirthKind(g) == 1;
		}
		bool Stalkah::IsMine(const Grenade& g) {
			const int kind = BirthKind(g);
			return kind == 2 || kind == 3;
		}
		bool Stalkah::IsWatchMine(const Grenade& g) {
			return BirthKind(g) == 2;
		}
		bool Stalkah::IsWickMine(const Grenade& g) {
			return BirthKind(g) == 3;
		}
		bool Stalkah::IsC4(const Grenade& g) {
			return BirthKind(g) == 4;
		}
		void Stalkah::Blast(Grenade& g) {
			// The remote's press: the wait is over, the next
			// tick pays the blast.
			if (BirthKind(g) == 4)
				g.fuse = 0.0F;
		}

		std::unique_ptr<Grenade> Stalkah::NewGrenade(
		  World& w, int ownerId, Vector3 pos, Vector3 vel,
		  float fuse, int kind) {
			auto nade = stmp::make_unique<Grenade>(
			  w, ownerId, pos, vel, fuse);
			// The mine's watch reads the owner's team once at
			// the birth: the walkers are told by it.
			int teamId = -1;
			if (ownerId >= 0 &&
			    ownerId <
			      static_cast<int>(w.GetNumPlayerSlots())) {
				auto owner = w.GetPlayer(
				  static_cast<unsigned int>(ownerId));
				if (owner)
					teamId = owner->GetTeamId();
			}
			// The births' own page: the kind, the team, booked
			// at the birth and read by the waits and the walks.
			gBirths[nade.get()] = {kind, teamId};
			return nade;
		}
		bool Stalkah::FireRocket(Player& p, const Vector3& muzzle,
		                          const Vector3& dir) {
			if (!p.GetWeapon().IsRocket())
				return false;
			if (p.IsLocalPlayer()) {
				auto rocket = NewGrenade(p.world, p.playerId,
				  muzzle + dir * 1.2F, dir, -1.0F, 0);
				if (p.world.GetListener())
					p.world.GetListener()->PlayerThrewGrenade(p, *rocket);
			}
			return true;
		}

		std::unique_ptr<Grenade> Stalkah::NetGrenade(
		  World& w, int ownerId, Vector3 pos, Vector3 vel,
		  float fuse, NetPacketReader& r) {
			// The trailing kind byte, when the word carries
			// one: a smoke tin, or a mine - a watcher, or a
			// wick.
			const int kind =
			  r.GetNumRemainingBytes() >= 1
				? r.ReadByte() : 0;
			auto nade = NewGrenade(w, ownerId, pos, vel, fuse, kind);
			// The mine rides the face the word itself names:
			// the velocity a plate never flies on is the
			// face's own normal, and the plate takes both
			// its stand and its seat from it.
			if (kind == 2 || kind == 3) {
				const float len = vel.GetLength();
				if (len > 0.5F) {
					const Vector3 normal(
						vel.x / len, vel.y / len, vel.z / len);
					nade->orientation = FaceTurn(normal);
					const IntVector3 seat(
						static_cast<int>(pos.x - normal.x * 0.5F),
						static_cast<int>(pos.y - normal.y * 0.5F),
						static_cast<int>(pos.z - normal.z * 0.5F));
					const Handle<GameMap>& map = w.GetMap();
					if (map && map->IsSolid(seat.x, seat.y, seat.z))
						SeatMine(*nade, seat);
				}
			}
			return nade;
		}

		bool Stalkah::HoldsTheWait(const Grenade& g) {
			const int kind = BirthKind(g);
			return kind == 2 || kind == 3;
		}

		bool Stalkah::MineToolSelected(const Player& p) {
			return p.grenadeKind == 2;
		}
		void Stalkah::MinePresses(Player& p, bool watcher,
		                          bool wick) {
			if (watcher)
				PlaceMine(p, false);
			if (wick)
				PlaceMine(p, true);
		}

		void Stalkah::ZtalkahWord(Client* c, NetPacketReader& r,
		                          bool hasExtension) {
		SPADES_MARK_FUNCTION();

		if (!hasExtension) {
			SPLog("Ignoring a Ztalkah packet from a server that did not negotiate "
			      "the extension");
			return;
		}
		if (r.GetNumRemainingBytes() < 1)
			return;
		const int sub = r.ReadByte();
		if (sub == kZtalkahSubContainers) {
			// The containers' whole word. The packet id and this sub packet
			// byte have both been eaten already - the dispatcher took the
			// id, and this switch took the sub - so what is left is the
			// word's body, and that is what is read (the store's own
			// lesson, Smoke.cpp).
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
				// The word's own mark: the whole standing set comes
				// again every five seconds, and a word that comes
				// again the same is the same word - the boxes it
				// names stand as they stood, none rebuilt.
				std::uint64_t mark = 1469598103934665603ull;
				for (std::size_t i = 0; i < body_len; ++i) {
					mark ^= body[i];
					mark *= 1099511628211ull;
				}
				if (c->lootState.containers_stood &&
				    mark == c->lootState.containers_word) {
					++c->lootState.words_skipped;
					return;
				}
			ServerContainerWorld word;
			if (!ParseContainersBody(body, body_len, word)) {
				SPLog("Dropped a Containers word the client could not read");
				return;
			}
			// The clock says what a taken word costs, and the
			// skip count what the skipping saves: the eye that
			// reads the log reads both at once.
			const auto took = std::chrono::steady_clock::now();
			const std::size_t boxes = word.containers.size();
			c->ApplyContainers(std::move(word));
			const int ms = static_cast<int>(
			  std::chrono::duration_cast<std::chrono::milliseconds>(
			    std::chrono::steady_clock::now() - took).count());
			SPLog("Ztalkah: standing word taken, %d boxes, %u "
			       "identical skipped, %d ms",
			       static_cast<int>(boxes),
			       static_cast<unsigned>(
			         c->lootState.words_skipped),
			       ms);
			c->lootState.words_skipped = 0;
				// A word the world could not take yet is a word
				// missed - the next one stands in for it - so
				// only a word the world took leaves its mark.
				if (c->GetWorld()) {
					c->lootState.containers_word = mark;
					c->lootState.containers_stood = true;
				}
		} else if (sub == kZtalkahSubContents) {
			// What every box holds, said the standing set's way: the same
			// extraction, for the body is what is left past the two bytes
			// every word of this packet starts with.
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			std::vector<std::vector<LootStack>> held;
			if (!ParseContentsBody(body, body_len, held)) {
				SPLog("Dropped a Contents word the client could not read");
				return;
			}
			c->ApplyLootContents(std::move(held));
		} else if (sub == kZtalkahSubInventory) {
			// This player's pockets, said to this player alone.
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			std::vector<LootStack> items;
			std::uint8_t tier = 1;
			LootStack helmet, vest;
			std::uint8_t spade = 0;
			if (!ParseInventoryBody(body, body_len, items, tier,
			                        helmet, vest, spade)) {
				SPLog("Dropped an Inventory word the client could not read");
				return;
			}
			c->ApplyLootInventory(std::move(items), tier, helmet,
			                           vest, spade);
		} else if (sub == kZtalkahSubBlocks) {
			// The bricks the pouch carries, said to this player
			// alone at every rise, dig and brick: the server's own
			// count stands over the hand's measure.
			if (r.GetNumRemainingBytes() < 1)
				return;
			c->ApplyLootBlocks(r.ReadByte());
		} else if (sub == kZtalkahSubSilencedFlags) {
			// Instance flags for the pockets the previous Inventory
			// word named. Older clients have no branch for this sub
			// packet and ignore it; older servers simply never send it.
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			std::vector<std::uint8_t> flags;
			if (!ParseSilencedFlagsBody(body, body_len, flags)) {
				SPLog("Dropped a SilencedFlags word the client could not read");
				return;
			}
			c->ApplyLootSilencedFlags(flags);
		} else if (sub == kZtalkahSubContainerSilencedFlags) {
			// Instance flags for the boxes the previous Contents word named.
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			proto::ContainerSilencedFlagsState state;
			if (!ParseContainerSilencedFlagsBody(body, body_len, state)) {
				SPLog("Dropped a ContainerSilencedFlags word the client could not read");
				return;
			}
			for (const auto& held : state.held)
				c->ApplyLootContainerSilencedFlags(held.container, held.flags);
		} else if (sub == kZtalkahSubCharmFlags) {
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			std::vector<std::uint8_t> charms;
			if (!ParseCharmFlagsBody(body, body_len, charms)) {
				SPLog("Dropped a CharmFlags word the client could not read");
				return;
			}
			c->ApplyLootCharmFlags(charms);
		} else if (sub == kZtalkahSubContainerCharmFlags) {
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			proto::ContainerCharmFlagsState state;
			if (!ParseContainerCharmFlagsBody(body, body_len, state)) {
				SPLog("Dropped a ContainerCharmFlags word the client could not read");
				return;
			}
			for (const auto& held : state.held)
				c->ApplyLootContainerCharmFlags(held.container, held.flags);
		} else if (sub == kZtalkahSubScrapState) {
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			proto::ScrapState state;
			if (!ParseScrapStateBody(body, body_len, state)) {
				SPLog("Dropped a ScrapState word the client could not read");
				return;
			}
			c->lootState.scraps = state.scraps;
			c->lootState.scrapItems.fill(ScrapItemState{});
			for (const auto& value : state.values)
				c->lootState.scrapItems[value.item] =
				  ScrapItemState{value.craft, value.recycle};
		} else if (sub == kZtalkahSubActionState) {
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t body_len = r.GetNumRemainingBytes();
			proto::ActionState state;
			if (!ParseActionStateBody(body, body_len, state)) {
				SPLog("Dropped an ActionState word the client could not read");
				return;
			}
			c->lootState.actionActive = state.active;
			c->lootState.actionSerial = state.serial;
			c->lootState.actionKind = state.kind;
			c->lootState.actionItem = state.item;
			c->lootState.actionDuration =
			  static_cast<float>(state.duration_cs) / 100.0F;
		} else if (sub == kZtalkahSubHelicopterState) {
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			ServerHelicopterState state;
			if (!HelicopterEntity::ParseSnapshotBody(body, r.GetNumRemainingBytes(), state)) {
				SPLog("Dropped a malformed HelicopterState word");
				return;
			}
			HelicopterEntity::ApplySnapshot(*c, state);
		} else if (sub == kZtalkahSubHelicopterShot) {
			if (r.GetNumRemainingBytes() < 28)
				return;
			const Vector3 origin = r.ReadVector3();
			const Vector3 end = r.ReadVector3();
			const float soundRadius = r.ReadFloat();
			c->RegisterMinimapSound(origin, soundRadius);
			c->AddLocalEntity(stmp::make_unique<Tracer>(*c, origin, end, 360.0F, false));
			// The server already placed the origin at the barrel tip:
			// flash and spin the nose minigun from there.
			HelicopterEntity::NoteMinigunShot(origin);
			if (!c->IsMuted()) {
				// Match the M134 pak's own samples and third-person mix. The
				// server has already applied its live Armory stats, including
				// soundRadius; this aircraft shot adds no camera recoil.
				static const char* const localSamples[4] = {
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2Local1.opus",
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2Local2.opus",
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2Local3.opus",
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2Local4.opus"};
				static const char* const reverbSamples[4] = {
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2AmbienceLarge1.opus",
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2AmbienceLarge2.opus",
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2AmbienceLarge3.opus",
				  "Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/V2AmbienceLarge4.opus"};
				const int sample = SampleRandomInt(0, 3);
				auto play = [&c, &origin](const char* path, float volume, float referenceDistance) {
					Handle<IAudioChunk> chunk = c->audioDevice->RegisterSound(path);
					if (!chunk.GetPointerOrNull())
						return;
					AudioParam param;
					param.volume = volume;
					param.referenceDistance = referenceDistance;
					c->audioDevice->Play(chunk.GetPointerOrNull(), origin, param);
				};
				play(localSamples[sample], 20.0F, 1.0F);
				play(reverbSamples[sample], 20.0F, 1.0F);
				play("Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/FireFar.opus",
				     1.0F, 26.0F);
				play("Armory/SMG-M134Minigun-SeriusSim/Sounds/Weapons/SMG/FireStereo.opus",
				     1.0F, 4.0F);
			}
		} else if (sub == kZtalkahSubHelicopterExplosion) {
			if (r.GetNumRemainingBytes() < 16)
				return;
			const Vector3 pos = r.ReadVector3();
			const float radiusScale = r.ReadFloat();
			if (!std::isfinite(pos.x) || !std::isfinite(pos.y) ||
			    !std::isfinite(pos.z) || !std::isfinite(radiusScale))
				return;
			HelicopterEntity::Explode(*c, pos, radiusScale);
		} else if (sub == kZtalkahSubHelicopterContact) {
			if (r.GetNumRemainingBytes() < 12)
				return;
			const Vector3 pos = r.ReadVector3();
			if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
				return;
			HelicopterEntity::SpawnContactEffect(*c, pos);
		} else if (sub == kZtalkahSubCorpseBindings) {
			const std::size_t from = r.GetPosition();
			const std::uint8_t *body =
			  reinterpret_cast<const std::uint8_t *>(r.GetData().data()) + from;
			const std::size_t len = r.GetNumRemainingBytes();
			if (len < 2)
				return;
			const std::size_t count = static_cast<std::size_t>(body[0]) |
			  (static_cast<std::size_t>(body[1]) << 8);
			if (len != 2 + count * 7)
				return;
			std::vector<ServerCorpseBinding> bindings;
			bindings.reserve(count);
			for (std::size_t i = 0; i < count; ++i) {
				const std::size_t at = 2 + i * 7;
				ServerCorpseBinding b;
				b.container = static_cast<std::uint16_t>(body[at]) |
				  (static_cast<std::uint16_t>(body[at + 1]) << 8);
				b.corpse = static_cast<std::uint32_t>(body[at + 2]) |
				  (static_cast<std::uint32_t>(body[at + 3]) << 8) |
				  (static_cast<std::uint32_t>(body[at + 4]) << 16) |
				  (static_cast<std::uint32_t>(body[at + 5]) << 24);
				b.player = body[at + 6];
				if (b.corpse == 0 || b.player == 255) {
					SPLog("Dropped a CorpseBindings word with an invalid entry");
					return;
				}
				bindings.push_back(b);
			}
			ContainerEntity::ApplyCorpseBindings(*c, bindings);
		}
		}

		void Stalkah::WireBlastC4(World* w, NetPacketReader& r) {
			SPADES_MARK_FUNCTION();

			// The owner's id rides the word: every charge that
			// hand threw is set off together. Nothing of the
			// press was predicted - every eye, the pressing
			// player's own with them, waits on this word.
			if (!w)
				return;
			const int ownerId = r.ReadByte();
			for (const auto& g : w->GetAllGrenades()) {
				if (IsC4(*g) && g->GetOwnerId() == ownerId)
					Blast(*g);
			}
		}

		void Stalkah::WireShotMine(World* w, NetPacketReader& r) {
			SPADES_MARK_FUNCTION();

			// The place rides the word: the plate the shot met
			// goes off here as well - the shooter's own eye
			// already saw it, the broadcast keeps every other
			// eye the same.
			if (!w)
				return;
			const Vector3 pos = r.ReadVector3();
			for (const auto& g : w->GetAllGrenades()) {
				if (!IsMine(*g))
					continue;
				if ((g->GetPosition() - pos).GetSquaredLength() < 1.0F)
					g->fuse = 0.0F;
			}
		}

		bool Stalkah::HelicopterMounted(Client& c, int playerId) {
			return HelicopterEntity::Mounted(c, playerId);
		}

		bool Stalkah::HelicopterMounted(World& world, int playerId) {
			return HelicopterEntity::Mounted(world, playerId);
		}

		bool Stalkah::HelicopterLocalMounted(Client& c) {
			return HelicopterEntity::LocalPlayerMounted(c);
		}

		void Stalkah::ApplyHelicopterCamera(Client& c, SceneDefinition& def) {
			HelicopterEntity::ApplyCamera(c, def);
		}

		void Stalkah::PushLocalPlayerOutOfHelicopter(Player& p, World& world) {
			if (!p.IsLocalPlayer())
				return;
			const Vector3 before = p.position;
			if (HelicopterEntity::PushBodyOut(world, p.position))
				p.eye += p.position - before;
		}

		bool Stalkah::HelicopterRayCastShot(World& world, int playerId,
		                                      const Vector3& muzzle,
		                                      const Vector3& dir, float& dist2D,
		                                      Vector3& hitPos) {
			return HelicopterEntity::RayCastShot(world, playerId, muzzle, dir,
			                                        dist2D, hitPos);
		}

		void Stalkah::NotifyHelicopterShotHit(IWorldListener* listener,
		                                        Player& shooter,
		                                        const Vector3& hitPos) {
			HelicopterEntity::NotifyShotHit(listener, shooter, hitPos);
		}

		bool Stalkah::RocketHit(Client& client, const Handle<GameMap>& map,
		                          const Vector3& prevPos,
		                          const Vector3& position,
		                          const Vector3& stepVec, float step,
		                          bool podRocket, bool& hullCollisionArmed,
		                          Vector3& hitPos) {
			bool hasHit = false;
			float bestDist = step + 1.0F;
			Vector3 bestHit = position;
			if (map) {
				// Extra DDA iterations prevent diagonal steps from skipping a voxel.
				GameMap::RayCastResult res =
				  map->CastRay2(prevPos, stepVec / step,
				                (int)(step * 2.0F) + 4);
				if (res.startSolid) {
					hitPos = position;
					return true;
				}
				if (res.hit) {
					bestHit = res.hitPos;
					bestDist = (res.hitPos - prevPos).GetLength();
					hasHit = true;
				}
			}
			if (World* world = client.GetWorld()) {
				// Only pod rockets disarm their own hull until they leave it.
				if (podRocket && !hullCollisionArmed &&
				    !HelicopterEntity::PointOnHull(*world, prevPos))
					hullCollisionArmed = true;
				if (hullCollisionArmed) {
					Vector3 hullHit;
					if (HelicopterEntity::RayCast(*world, prevPos, stepVec / step,
					                              step, hullHit)) {
						const float d = (hullHit - prevPos).GetLength();
						if (!hasHit || d < bestDist) {
							bestHit = hullHit;
							hasHit = true;
						}
					}
				}
			}
			if (hasHit)
				hitPos = bestHit;
			return hasHit;
		}

		bool Stalkah::HelicopterLocalUpdate(Client& c, Player& player) {
			if (!HelicopterEntity::LocalPlayerMounted(c))
				return false;

			// The server owns the aircraft and the seated body. Send only the
			// collective/cyclic input and the pilot's facing; never PositionData.
			Weapon& weapon = player.GetWeapon();
			PlayerInput inp = c.playerInput;
			inp.sneak = false;
			WeaponInput winp = c.weapInput;
			player.SetInput(inp);
			player.SetWeaponInput(winp);
			player.SetTool(Player::ToolFists);
			weapon.AbortReload();
			// The HUD follows the sight camera's own rule: no aim under the
			// ground clearance the shot needs.
			c.aimingDownSight = HelicopterEntity::AimAllowed(player);
			c.reloadKeyPressed = false;
			player.SetBlockCursorDragging(false);
			if (c.activeNet) {
				c.activeNet->SendPlayerInput(inp);
				c.activeNet->SendWeaponInput(winp);
			}

			const Vector3 front = HelicopterEntity::AimDirection(c, player);
			if (c.activeNet && front != c.lastFrontSent &&
			    c.time - c.lastOriSentTime > 1.0F / 120.0F) {
				c.lastOriSentTime = c.time;
				c.lastFrontSent = front;
				c.activeNet->SendOrientation(front);
			}
			return true;
		}

		bool Stalkah::IsMode(Client& c) {
			// The wire says the mode too, for a second client over the
			// LAN where no training host runs; the host alone says it
			// before the handshake does.
			return gui::TrainingHost::Get().IsZtalkah() ||
			       (c.net && c.net->IsZtalkahServer());
		}

		void Stalkah::Wave(Client& c, Vector3 pos, float radius) {
			// The waves are the loot mode's own cue: where a noise ends
			// is where the zombies' hearing ends, so the other modes
			// keep their map quiet.
			if (!IsMode(c))
				return;
			c.soundFeedbackIndicators.push_back({2.0F, pos, radius, false});
		}

		bool Stalkah::WaitFrame(Grenade& g, float dt) {
			// The loot mode's mine: no flight and no spin - the
			// face it was placed on holds it. The wick burns its
			// ten seconds down; the watcher holds until an enemy
			// walks its reach, then pays the same one second the
			// server books for the blast. The C4 takes the
			// grenade's own flight below, its fuse a wait only
			// the remote's word ends.
			if (BirthKind(g) == 2 && g.fuse > 1.5F &&
			    EnemyWithinReach(g))
				g.fuse = 1.0F;
			g.fuse -= dt;
			if (g.fuse < 0.0F) {
				g.Explode();
				return true;
			}
			return false;
		}

		bool Stalkah::EnemyWithinReach(const Grenade& g) {
			SPADES_MARK_FUNCTION();

			const int teamId = BirthTeam(g);
			if (teamId < 0)
				return false;
			const size_t slots = g.world.GetNumPlayerSlots();
			for (size_t i = 0; i < slots; ++i) {
				auto pp = g.world.GetPlayer(
				  static_cast<unsigned int>(i));
				if (!pp || !pp->IsAlive())
					continue;
				if (pp->GetTeamId() == teamId)
					continue;
				if ((pp->GetEye() - g.GetPosition()).GetSquaredLength() <
				    3.0F * 3.0F)
					return true;
			}
			return false;
		}

		void Stalkah::RemotePress(Player& p, bool pressed) {
			SPADES_MARK_FUNCTION();

			if (!pressed || p.grenadeKind != 3)
				return;
			// The word crosses whether or not a charge waits:
			// the server knows the hand, and a press with
			// nothing thrown moves nothing anywhere.
			if (p.world.GetListener())
				p.world.GetListener()->PlayerBlastedC4(p);
		}

		bool Stalkah::StrayThrowPlants(Player& p) {
			// The mine never rides a cook: a stray throw word
			// plants it instead, the watcher its own left
			// press plants.
			if (p.grenadeKind != 2)
				return false;
			p.cookingGrenade = false;
			PlaceMine(p, false);
			return true;
		}

		std::unique_ptr<Grenade> Stalkah::ThrownGrenade(
		  Player& p, Vector3 muzzle, Vector3 vel, float fuse) {
			// The kind the tool wears rides the throw: the tin
			// leaves as a tin, the C4 as a waiting charge, and
			// the pockets' own count of that kind pays for it.
			// The C4's fuse is no burn: the remote's word is
			// the only thing that ever ends its wait.
			const bool c4 = p.grenadeKind == 3;
			const int kind = p.grenadeKind == 1 ? 1 : (c4 ? 4 : 0);
			auto nade = NewGrenade(
				p.world, p.playerId, muzzle, vel,
				c4 ? 3600.0F : fuse, kind);
			return nade;
		}

		void Stalkah::PayThrown(Player& p) {
			if (p.grenadeKind == 1) {
				if (p.smokes > 0)
					p.smokes--;
			} else if (p.grenadeKind == 3) {
				if (p.c4s > 0)
					p.c4s--;
			} else if (p.grenades > 0) {
				p.grenades--;
			}
			// The emptied kind's hand-over.
			HandOverEmptyKind(p);
		}

		bool Stalkah::HasLiveC4(const Player& p) {
			SPADES_MARK_FUNCTION_DEBUG();
			for (const auto& held : p.world.GetAllGrenades())
				if (IsC4(*held) &&
				    held->GetOwnerId() == p.playerId)
					return true;
			return false;
		}

		void Stalkah::PlaceMine(Player& p, bool wick) {
			SPADES_MARK_FUNCTION();

			if (p.mines <= 0)
				return;
			if (p.world.GetTime() < p.nextGrenadeTime)
				return;
			// The aimed face holds it: a cast the arm's own
			// reach long, the mine sat on the face it meets.
			const Handle<GameMap>& map = p.world.GetMap();
			if (!map)
				return;
			const Vector3 muzzle = p.GetToolOrigin();
			const Vector3 dir = p.GetToolDirection();
			const GameMap::RayCastResult hit =
				map->CastRay2(muzzle, dir, 8);
			if (!hit.hit)
				return;
			const Vector3 blockCenter(
				static_cast<float>(hit.hitBlock.x) + 0.5F,
				static_cast<float>(hit.hitBlock.y) + 0.5F,
				static_cast<float>(hit.hitBlock.z) + 0.5F);
			const Vector3 normal(
				static_cast<float>(hit.normal.x),
				static_cast<float>(hit.normal.y),
				static_cast<float>(hit.normal.z));
			const Vector3 pos = blockCenter + normal * 0.5F;
			// The face's own word rides the throw's velocity -
			// a plate never flies - so the server and every
			// other eye read the rest off it, and the model
			// takes its stand against the wall or the ceiling
			// the same as the ground.
			auto nade = NewGrenade(
				p.world, p.playerId, pos, normal,
				wick ? 10.0F : 3600.0F, wick ? 3 : 2);
			nade->orientation = FaceTurn(normal);
				// The mine remembers the block it was sat on:
				// the seat lives in Stalkah's own ledger.
				SeatMine(*nade, hit.hitBlock);
			if (p.world.GetListener())
				p.world.GetListener()->PlayerThrewGrenade(p, *nade);
			p.world.AddGrenade(std::move(nade));
			p.mines--;
			p.nextGrenadeTime = p.world.GetTime() + 1.0F;
			// The emptied kind's hand-over.
			HandOverEmptyKind(p);
		}

		void Stalkah::HandOverEmptyKind(Player& p) {
			SPADES_MARK_FUNCTION();
			// The remote holds its post while one of its own
			// waits in the field or a spare rides the pockets;
			// both gone, its hand goes over like any other
			// emptied kind's.
			if (p.GrenadeKindCount(p.grenadeKind) > 0 ||
			    (p.grenadeKind == 3 && HasLiveC4(p)))
				return;
			if (p.CountGrenadeKinds() > 0) {
				p.SetGrenadeKind(p.NextGrenadeKind());
				return;
			}
			if (p.IsToolSelectable(Player::ToolWeapon))
				p.SetTool(Player::ToolWeapon);
			else if (p.IsToolSelectable(Player::ToolSpade))
				p.SetTool(Player::ToolSpade);
			else
				p.SetTool(Player::ToolFists);
		}

		void Stalkah::LootPiePage(Client& c, std::vector<Pie>& pies,
		                        PieContext context) {
			std::vector<Pie> kept;
			for (Pie& p : pies)
				if (p.theme == "Social")
					kept.push_back(std::move(p));
			pies = std::move(kept);
			Pie loot;
			loot.contexts = context;

			// The aircraft borrows the container's top tile, but only when its
			// oriented body is actually under the aim ray and the player is near.
			// A mounted player gets Leave instead, without having to aim at the
			// cockpit from inside it. Left side offers pilot, right side passenger.
			const bool mounted = HelicopterEntity::LocalPlayerMounted(c);
			const int heliSeat = mounted ? -1 : HelicopterEntity::AimedSeat(
			  c, c.pieMenuAim.origin, c.pieMenuAim.direction);
			if (mounted) {
				loot.theme = "Helicopter";
				loot.slices[0].text = "/heli leave";
				loot.slices[0].label = "Leave helicopter";
			} else if (heliSeat >= 0) {
				loot.theme = "Helicopter";
				loot.slices[0].text = heliSeat == 0 ? "/heli pilot" : "/heli passenger";
				loot.slices[0].label = heliSeat == 0 ? "Board : pilot seat"
				                                                   : "Board : passenger seat";
			} else {
				loot.theme = "Loot";
				// The top tile names the box under the eye, when one is.
				const int aimed = ContainerEntity::AimedContainer(
				  c.pieMenuAim.origin, c.pieMenuAim.direction,
				  ContainerEntity::kLootReach);
				SPLog("Ztalkah: pie page, aimed=%d", aimed);
				if (aimed >= 0) {
					std::string name = ContainerEntity::ContainerName(aimed);
					if (name.empty())
						name = "container";
					loot.slices[0].text = "/loot";
					loot.slices[0].label = "Loot " + name;
				}
			}
			// The bottom tile opens the backpack whatever the eye
			// is on.
			loot.slices[3].text = "/backpack";
			loot.slices[3].label = "Backpack";
			pies.insert(pies.begin(), std::move(loot));
		}

		bool Stalkah::LootChatWord(Client& c,
		                           const std::string& text) {
			if (text == "/loot") {
				// The tile never reaches the chat: it opens the loot
				// window on the box the eye was on when the menu opened.
				const int aimed = ContainerEntity::AimedContainer(
				  c.pieMenuAim.origin, c.pieMenuAim.direction,
				  ContainerEntity::kLootReach);
				if (aimed >= 0) {
					c.lootContainerIndex = aimed;
					c.lootContainerName = ContainerEntity::ContainerName(aimed);
					if (c.scriptedUI)
						c.scriptedUI->OpenLootWindow();
				}
				return true;
			}
			if (text == "/backpack") {
				// The tile never reaches the chat either: it opens the
				// loot page on the backpack alone, no box named.
				c.lootContainerIndex = -1;
				c.lootContainerName.clear();
				if (c.scriptedUI)
					c.scriptedUI->OpenLootWindow();
				return true;
			}
			return false;
		}

namespace {
// The pockets can hold several guns. ChangeWeapon carries the worn
// entry and tier, so dress only that exact stack; the first-gun fallback
// is only for older words that predate the armory byte.
const LootStack* WornLootGun(const Client& c) {
	int armory = -1;
	int tier = 0;
	if (World* world = c.GetWorld()) {
		stmp::optional<Player&> local = world->GetLocalPlayer();
		if (local) {
			armory = local->GetWeapon().GetArmory();
			tier = local->GetWeapon().GetTier();
		}
	}
	for (const LootStack& held : c.GetLootState().pockets) {
		if (!LootIsGun(held.item))
			continue;
		if (armory < 0)
			return &held;
		if (LootIsArmory(held.item) &&
		    LootArmoryIndex(held.item) == armory &&
		    LootItemTier(held.item) == tier)
			return &held;
	}
	return nullptr;
}
} // namespace

void Stalkah::LootWeapon(Client& c, Player& p, bool td, int gun,
                          int rung) {
	int armory = -1;
	const int receivedArmory = p.GetWeapon().GetArmory();
	const int receivedTier = p.GetWeapon().GetTier();
	if (!td && receivedArmory >= 0 &&
	    receivedArmory < training::armory::kWeaponCount &&
	    receivedTier >= 1 && receivedTier <= training::armory::kTierCount) {
		// ChangeWeapon identifies the exact worn stack.
		armory = receivedArmory;
		rung = receivedTier;
	} else {
		// Tower Defense and older packets use the mode's rung fallback.
		LootRungs(c, td, gun, rung, armory);
	}
	p.GetWeapon().SetArmory(armory);
	p.GetWeapon().SetTier(rung);
	const LootStack* held = WornLootGun(c);
	p.GetWeapon().SetSilenced(held ? held->silenced : false);
	p.GetWeapon().SetCharm(held ? held->charm : 0);
	p.GetWeapon().SetUnlimited(td);
}

std::string Stalkah::LootDressFor(const Client& c, int gun) {
	const LootStack* held = WornLootGun(c);
	if (!held || !LootIsArmory(held->item))
		return "";
	const int index = LootArmoryIndex(held->item);
	const auto& w = training::armory::kWeapons[index];
	// The RPG fights as a rifle (kind 0), so its dress belongs to the
	// weapon slot too. Its rocket behavior comes from the worn weapon,
	// not from moving the skin to the grenade tool.
	const bool matches = training::armory::Kind(index) == gun;
	return matches ? w.dress : "";
}

int Stalkah::LootDressTierFor(const Client& c, int gun) {
	const LootStack* held = WornLootGun(c);
	if (!held || !LootIsArmory(held->item))
		return 0;
	const int index = LootArmoryIndex(held->item);
	const auto& w = training::armory::kWeapons[index];
	const bool matches = training::armory::Kind(index) == gun;
	return matches ? 10 + index : 0;
}

		void Stalkah::LootArmoryScripts() {
			// The armory's paks, named to the script manager before
			// the dress scripts load: the build joins their own skin
			// sections, and the pickers the mode ships tell them
			// apart by the tier a worn gun's entry hands out.
			std::vector<std::string> paks;
			for (const auto& w : training::armory::kWeapons)
				paks.push_back(w.dress);
			ScriptManager::GetInstance()->SetDressPaks(paks,
			                                           "Armory/Skins.as");
		}

		void Stalkah::LootRungs(const Client& c, bool td, int gun,
		                        int& rung, int& armory) {
			// Ztalkah's own rungs: the gun the hands wear - the first
			// gun the pockets keep - stands on the loot ladder, five
			// above the store's, at the tier its shelf drew for it.
			// An armory weapon stands on its own table instead:
			// its row, its loot tier.
			if (td || !c.lootState.received)
				return;
				for (const LootStack& held : c.lootState.pockets) {
					if (!LootIsGun(held.item))
						continue;
					if (LootIsArmory(held.item)) {
						armory = LootArmoryIndex(held.item);
						rung = LootItemTier(held.item);
					} else {
						rung = training::tiers::loot_rung(LootItemTier(held.item));
					}
					break;
				}
		}

		void Stalkah::LootFlightSkin(Client& c, const Grenade& g,
		                        Handle<IModel>& model, float& scale,
		                        float usualScale, const char*& skinSaid,
		                        bool& mineSkin) {
			// The loot mode's smoke tin flies its own skin: the
			// items' own model, when the pak carries it, the usual
			// steel when it does not. No set's dress and no spit's
			// green paints it - the tin is the loot's alone.
			if (IsSmoke(g)) {
				static const char *const kSmokeTin =
					"Models/Items/SmokeGrenade.kv6";
				if (FileManager::FileExists(kSmokeTin)) {
					model = c.renderer->RegisterModel(kSmokeTin);
					// The tin draws at its own factor of the
					// usual scale, back at the steel's size.
					scale = usualScale * 0.45F;
					skinSaid = "the loot mode's smoke tin";
				}
			}
			// The loot mode's mine rides its own skin the same
			// way: the items' own model when the pak carries
			// it, the usual steel when it does not.
			if (IsMine(g)) {
				static const char *const kMine =
					"Models/Items/Mine.kv6";
				if (FileManager::FileExists(kMine)) {
					model = c.renderer->RegisterModel(kMine);
					mineSkin = true;
					skinSaid = "the loot mode's mine";
				}
			}
			// The loot mode's C4 charge rides its own skin the
			// same way: the items' own model when the pak
			// carries it, the usual steel when it does not.
			if (IsC4(g)) {
				static const char *const kC4 =
					"Models/Items/C4.kv6";
				if (FileManager::FileExists(kC4)) {
					model = c.renderer->RegisterModel(kC4);
					// The charge draws at its own factor of
					// the usual scale, back at the steel's size.
					scale = usualScale * 0.6F;
					skinSaid = "the loot mode's C4";
				}
			}
		}

		void Stalkah::LootFragSkin(Client& c, const Grenade& g,
		                       Handle<IModel>& model, float& scale,
		                       float usualScale, const char*& skinSaid,
		                       bool spitFlight, int throwerId) {
			// The loot mode's own frag flies the detailed tin
			// the items' pak carries, at the tin's own size:
			// four tenths of a block the tall way, of its
			// twenty-eight voxels. The usual steel stays for
			// any install the pak has not reached. A spit in
			// its own skin, the wire's own two ids and the
			// other loot items keep their flights.
			if (!spitFlight && !IsSmoke(g) && !IsMine(g) &&
			    !IsC4(g) && throwerId != 254 &&
			    throwerId != 255) {
				static const char *const kFragTin =
				  "Models/Items/Grenade.kv6";
				if (FileManager::FileExists(kFragTin)) {
					model = c.renderer->RegisterModel(kFragTin);
					// The tin draws at its own factor of the
					// usual scale, close to the steel's size.
					scale = usualScale * 0.26F;
					skinSaid = "the loot mode's frag tin";
				}
			}
		}

	} // namespace client
} // namespace spades
