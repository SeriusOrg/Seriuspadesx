/*
 Copyright (c) 2013 yvt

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

// Drawing of the loot mode's containers: the Ztalkah extension sends the
// whole standing set every five seconds, and this file only draws what the
// packet says - the models it names, at the ground planes it places them on.

#include "ContainerEntity.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "Client.h"
#include "GameConstants.h"
#include "GameMap.h"
#include "IModel.h"
#include "ParticleSpriteEntity.h"
#include "Player.h"
#include "World.h"
#include "IRenderer.h"
#include "Stalkah.h"
#include <Core/Debug.h>
#include <Core/Settings.h>
#include <Core/TMPUtils.h>
#include <ScriptBindings/WeaponDress.h>
#include <Training/ContainerFootprint.h>

namespace spades {

	namespace client {

		std::vector<ContainerEntity *> &ContainerEntity::Registry() {
			static std::vector<ContainerEntity *> live;
			return live;
		}

		namespace {
			// The tone a kind breaks into, read off the model's
			// own name: the wood the crates and the furniture
			// are made of, and the one colour each soft kind
			// wears. Nothing of this leaves the client: the
			// wire carries the standing set alone, and the eye
			// reads the falls out of what it no longer names.
			Vector4 PropTone(const std::string &path) {
				if (path.find("BlueArmchair") != std::string::npos)
					return MakeVector4(80.0F / 255.0F,
					                   80.0F / 255.0F,
					                   252.0F / 255.0F, 1.0F);
				if (path.find("YellowArmchair") != std::string::npos)
					return MakeVector4(192.0F / 255.0F,
					                   152.0F / 255.0F,
					                   44.0F / 255.0F, 1.0F);
				if (path.find("PurpleArmchair") != std::string::npos)
					return MakeVector4(156.0F / 255.0F, 0.0F,
					                   152.0F / 255.0F, 1.0F);
				if (path.find("RedSofa") != std::string::npos)
					return MakeVector4(252.0F / 255.0F,
					                   92.0F / 255.0F,
					                   92.0F / 255.0F, 1.0F);
				if (path.find("OrangeSofa") != std::string::npos)
					return MakeVector4(212.0F / 255.0F,
					                   92.0F / 255.0F,
					                   8.0F / 255.0F, 1.0F);
				// The plain wood everything else answers with.
				return MakeVector4(135.0F / 255.0F,
				                   105.0F / 255.0F,
				                   75.0F / 255.0F, 1.0F);
			}

			// The frames' own three tones, for no one colour
			// is the picture: the pick walks them, two sprays
			// a fall.
			Vector4 FrameTone(int pick) {
				switch (pick % 3) {
				case 0:
					return MakeVector4(100.0F / 255.0F,
					                   80.0F / 255.0F,
					                   48.0F / 255.0F, 1.0F);
				case 1:
					return MakeVector4(112.0F / 255.0F,
					                   112.0F / 255.0F,
					                   252.0F / 255.0F, 1.0F);
				default:
					return MakeVector4(44.0F / 255.0F,
					                   96.0F / 255.0F,
					                   32.0F / 255.0F, 1.0F);
				}
			}
			int frame_pick = 0;

			// One fell prop's own burst of drops: the tone the
			// kind wears, thrown up to fall back and lie where
			// they land. The drops scatter across the box's own
			// half extents, that a big model speaks from all its
			// sides and not one point; the size halves the burst
			// a single hit throws. No bounce, a quick fade, and
			// the fog's
			// own economy cuts what the eye never sees.
			void PropDebris(Client &cli, Vector3 at, Vector4 colour,
			                int drops, Vector3 spread, float size) {
				SPADES_SETTING(cg_particles);
				if ((int)cg_particles == 0)
					return;
				const Vector3 gap =
				  at - cli.GetLastSceneDef().viewOrigin;
				if (gap.GetSquaredLength2D() > FOG_DISTANCE_SQ)
					return;
				Handle<IImage> img =
				  cli.GetRenderer().RegisterWhiteImage();
				for (int i = 0; i < drops; ++i) {
					auto ent = stmp::make_unique<
					  ParticleSpriteEntity>(cli, img, colour);
					const Vector3 dir =
					  RandomVector() +
					  MakeVector3(0.0F, 0.0F, -1.4F);
					  const Vector3 scatter = RandomVector();
					  const Vector3 spot = at +
					    Vector3(scatter.x * spread.x,
					             scatter.y * spread.y,
					             scatter.z * spread.z);
					ent->SetTrajectory(spot + dir * 0.2F,
					                 dir * 2.5F);
					ent->SetRadius((0.32F +
					  RandomVector().x * 0.18F) * size);
					ent->SetLifeTime(1.0F, 0.0F, 0.25F);
					ent->SetBlockHitAction(
					  BlockHitAction::Delete);
					cli.AddLocalEntity(std::move(ent));
				}
			}

			// The burst's own weight, read out of the box's
			// volume in blocks: the littlest frames speak
			// twice, the fullest sofas twelve times, and the
			// kinds between scale between.
			int DebrisCount(float volume) {
				int n = static_cast<int>(volume * 1.2F + 0.5F);
				if (n < 2)
					n = 2;
				if (n > 12)
					n = 12;
				return n;
			}

			// One box the last packet stood, kept for the next
			// one's read of what fell between them.
			struct StoodBox {
				std::string key, path;
				bool breakable = false;
				bool decoration = false;
				bool frame = false;
				bool drawn = false;
				Vector3 at;
				Vector3 half;  // the box's world half extents
			};
			// A whole map's turn, or a mass vanish no fall
			// explains, is no fall to read.
			constexpr int kMaxFellAtOnce = 24;

			// The falls the client itself brought down, between
			// the packets: the burst was already thrown where the
			// box stood, so the packet that agrees with the fall
			// reads it out of the set quietly, without a second
			// burst.
			std::set<std::string> locally_felled;
		} // namespace

		ContainerEntity::ContainerEntity(Client &client, Handle<IModel> model,
		                                  Vector3 position, float scale,
		                                  int face, int index, int hits,
		                                  Vector4 colour,
		                                  const std::string &name,
		                                  bool decoration,
		                                  float sink, float shot,
		                                  const std::string &key)
		    : client(client), model(std::move(model)), position(position),
		      scale(scale), face(face), index(index), hits(hits),
		      hits_left(hits),
		      colour(colour), name(name), decoration(decoration),
		      sink(sink), key(key) {
			// The drawn box, baked into world space: the
			// same turn and scale Render3D draws with, and a
			// quarter turn only ever swaps the x and y extents.
			// The box stands on the anchor's own centre, as the
			// Render3D draw does: a pivot the mesh's own file
			// sets at a corner would lean box, draw, aim and
			// every shot a block off the cells the map lent.
			if (model) {
				const AABB3 bb = model->GetBoundingBox();
				float ex = (bb.max.x - bb.min.x) * 0.5F * scale;
				float ey = (bb.max.y - bb.min.y) * 0.5F * scale;
				if (face & 1)
					std::swap(ex, ey);
				// The anchor is where the server's own cells stand:
				// the box keeps to it, whatever the mesh's own
				// pivot says - a corner pivot would lean box,
				// draw, aim and every shot off the cells the
				// map lent the kind. Render3D moves the draw
				// the same way, so the two still match.
				box.min = MakeVector3(position.x - ex,
				                      position.y - ey,
				                      position.z + sink * scale -
				                        (bb.max.z - bb.min.z) * scale);
				box.max = MakeVector3(position.x + ex,
				                      position.y + ey,
				                      position.z + sink * scale);

				// The shot's own box: the drawn box cut to the
				// kind's named depth - the air under a table's
				// plate swallows no bullet, and the aim keeps
				// the drawn box whole.
				shot_box = box;
				if (shot > 0.0F)
					shot_box.max.z =
					  std::min(box.max.z, box.min.z + shot * scale);
			}
			Registry().push_back(this);
		}

		ContainerEntity::~ContainerEntity() {
			auto &live = Registry();
			auto it = std::find(live.begin(), live.end(), this);
			if (it != live.end())
				live.erase(it);
		}

		bool ContainerEntity::Update(float dt) { clock += dt; return !dead; }

// The shudder of a hit the box survives: the shot names
// the index, the flinch is felt where the box stands.
void ContainerEntity::Flinch(int index) {
	for (ContainerEntity *e : Registry())
		if (e->index == index) {
			e->flinch_at = e->clock;
			return;
		}
}

// One pellet of the local player's own shot: the count the
// client keeps decides the fall, on the spot and at once -
// the same burst a packet-read fall throws, at the full
// size, and the box is gone from the standing set. True
// when the box fell: the server hears the word and agrees
// with its own standing set.
bool ContainerEntity::LocalShot(int index) {
	for (ContainerEntity *e : Registry())
		if (e->index == index && !e->dead) {
			// A kind no shot fells keeps its stand.
			if (e->hits <= 0)
				return false;
			if (e->hits_left > 0)
				--e->hits_left;
			if (e->hits_left > 0)
				return false;
			e->dead = true;
			// The fall's own burst, and the packet that
			// agrees with the fall reads it out of the set
			// without a second burst.
			locally_felled.insert(e->key);
			const Vector3 span = e->box.max - e->box.min;
			const Vector3 at =
			  (e->box.min + e->box.max) * 0.5F;
			const int drops =
			  DebrisCount(span.x * span.y * span.z);
			if (e->name.rfind("Frame ", 0) == 0) {
				const int each = drops > 2 ? drops / 2 : 1;
				PropDebris(e->client, at,
				           FrameTone(frame_pick++), each,
				           span * 0.35F, 1.0F);
				PropDebris(e->client, at,
				           FrameTone(frame_pick++), each,
				           span * 0.35F, 1.0F);
			} else {
				PropDebris(e->client, at, e->colour, drops,
				           span * 0.35F, 1.0F);
			}
			return true;
		}
	return false;
}

// The burst a surviving hit leaves where the shot went
// down: the kind's own tone, the same weight the fall
// throws, at half the fall's own size.
void ContainerEntity::HitDebris(int index, Vector3 pos) {
	for (ContainerEntity *e : Registry())
		if (e->index == index && !e->dead) {
			const Vector3 span = e->box.max - e->box.min;
			PropDebris(e->client, pos, e->colour,
			            DebrisCount(span.x * span.y * span.z),
			            span * 0.35F, 0.5F);
			return;
		}
}

		void ContainerEntity::Render3D() {
			SPADES_MARK_FUNCTION();

			if (!model)
				return;

			// The fog's own economy: the world draws neither map
			// nor player beyond its plane, and the standing set
			// runs two thousand strong - almost all of it always
			// somewhere else. Only the draw is cut here: the aim
			// and the shot keep the whole registry, and the near
			// boxes draw on as before.
			static constexpr float kCullDistanceSq = 100.0F * 100.0F;
			if (client.GetWorld()) {
				stmp::optional<Player&> seeing =
					client.GetWorld()->GetLocalPlayer();
				if (seeing) {
					const Vector3 gap =
						seeing->GetEye() - position;
					if (gap.GetSquaredLength() > kCullDistanceSq)
						return;
				}
			}

			ModelRenderParam param;
			// The kv6 pivot is defined by the file (the crate's sits at
			// the box's centre, not its feet), so the draw anchors on
			// the mesh's bounding box instead: the box's bottom edge
			// (z-down: its max) is dropped onto the ground plane,
			// whatever the pivot was. A quarter turn is applied between
			// the translate and the scale: the model's back (its +y
			// side, where the MetalCabinet wears its panel) ends up
			// against the wall the server placed, and the box's cells
			// swap with it - the same footprint swap the server makes.
			AABB3 bb = model->GetBoundingBox();
			// The kind's own sink drops it under the ground plane
			// still, the share the tuning names. The mesh's own
			// centre rides the turn the same way the box's extents
			// do, so a pivot the mesh's file sets at a corner
			// cannot lean the draw off the box: both stand on
			// the anchor.
			const float cx = (bb.max.x + bb.min.x) * 0.5F * scale;
			const float cy = (bb.max.y + bb.min.y) * 0.5F * scale;
			float ox = cx, oy = cy;
			if ((face & 3) == 1) {
				ox = -cy;
				oy = cx;
			} else if ((face & 3) == 2) {
				ox = -cx;
				oy = -cy;
			} else if ((face & 3) == 3) {
				ox = cy;
				oy = -cx;
			}
			// The hit's own answer in the legs: a quick hop off
			// the ground, two blocks at the crest and back inside
			// three quarters of a second, riding the same clock
			// the shudder nods on.
			static constexpr float kHopTime = 0.75F;
			static constexpr float kHopHeight = 2.0F;
			const float since = clock - flinch_at;
			float hop = 0.0F;
			if (since < kHopTime)
				hop = kHopHeight *
				  std::sin(since / kHopTime * 3.1415926F);
			Matrix4 matrix = Matrix4::Translate(
			  position - MakeVector3(ox, oy,
			                         (bb.max.z - sink) * scale +
			                         hop));
			if (face != 0) {
				static constexpr float kQuarterTurn = 1.5707963F;
				matrix = matrix *
				         Matrix4::Rotate(MakeVector3(0.f, 0.f, 1.f),
				                         face * kQuarterTurn);
			}
			// The furniture answers a hit it survives with a
			// shudder, a small nod about its anchor, that the
			// shooter sees where the swallowed shot went down.
			static constexpr float kFlinchTime = 0.25F;
			if (since < kFlinchTime) {
				const float t = since / kFlinchTime;
				matrix = matrix * Matrix4::Rotate(
				  MakeVector3(1.f, 0.f, 0.f),
				  0.06F * (1.0F - t) * std::cos(t * 9.0F));
			}
			param.matrix = matrix * Matrix4::Scale(scale);
			client.GetRenderer().RenderModel(*model, param);
		}

		void ContainerEntity::ApplyServerContainers(Client &cli,
		                                           const ServerContainerWorld &word) {
			// Nothing can be placed before the world exists; the whole
			// set comes again every five seconds, so this packet is
			// simply missed.
			if (!cli.GetWorld())
				return;
			// A Handle is no bool to MSVC's && : the raw pointers are.
			GameMap *map = cli.GetWorld()->GetMap().GetPointerOrNull();
			// The last packet's own stand, read against this one:
			// a breakable box the new set no longer names fell
			// since it was said, and the eye gets to answer with
			// nothing on the wire but the set itself.
			static GameMap *last_map = nullptr;
			static std::vector<StoodBox> last_stood;
			std::vector<StoodBox> now_stood;
			// Collision cells are replaced as a whole set: every cell
			// the old set lent comes back, and the new set's cells are
			// taken in their place.
			if (map)
				map->ClearExtraSolids();

			// What the packet does not name is not standing: every live
			// container comes down, and the packet's own stand in its
			// place.
			for (ContainerEntity *ent : Registry())
				ent->dead = true;

			for (std::size_t i = 0; i < word.containers.size(); ++i) {
				const ServerContainer &c = word.containers[i];
				if (c.model >= word.models.size())
					continue;
				// RegisterModel throws when the file is missing; the
				// container is then left undrawn, never the game down.
				Handle<IModel> model;
				try {
					model = cli.GetRenderer().RegisterModel(word.models[c.model].path.c_str());
				} catch (...) {
				}
				// The draw anchor and the occupied cells come from the
				// same arithmetic as the server's (ContainerFootprint.h):
				// the server walks its own copy of the player against the
				// same cells, so both simulations must compute them
				// alike.
				IModel *m = model.GetPointerOrNull();
				IntVector3 dims;
				if (m)
					dims = m->GetDimensions();
				const ServerContainerWorld::Model &word_model =
				  word.models[c.model];
				// A quarter turn swaps the box's cell spans the same way
				// the server does, so both sides derive the same cells
				// from the same data.
				const bool turned = (c.face & 1) != 0;
				// The drawn box's own half extents in the world, the
				// same quarter turn the footprint and the box apply,
				// that the burst scatters across the whole model it
				// fells.
				const float hx = (turned ? dims.y : dims.x) *
				  word_model.scale * 0.5F;
				const float hy = (turned ? dims.x : dims.y) *
				  word_model.scale * 0.5F;
				const float hz = dims.z * word_model.scale * 0.5F;
				// A wall-hugging model leans its anchor on the wall's
				// own face - the same flush the server's footprint
				// makes, so both sides lend the map the same cells.
				const int back =
				  word_model.wall != 0
				    ? (static_cast<int>(c.face) + 1) % 4
				    : -1;
				const training::ContainerFootprint f =
				  training::container_footprint(
				    turned ? dims.y : dims.x, turned ? dims.x : dims.y,
				    dims.z, word_model.scale, c.x, c.y, c.z,
				    static_cast<float>(word_model.hitbox) * 0.1F, back);
				const Vector3 pos(f.anchor_x, f.anchor_y,
				                  static_cast<float>(c.z));
				// A model that never loaded lends no collision cells - an
				// invisible container is no wall - and a decoration
				// lends none either, nor does a kind the packet says
				// collides with nothing: the tufts and the fallen lie
				// walked over and shot through - and map rays never see
				// these cells, so nothing digs or destroys them: the box
				// stands exactly as long as the packet names it.
				if (m && map && word_model.decoration == 0 &&
				    word_model.collide != 0)
					for (int bx = f.x0; bx <= f.x1; ++bx)
						for (int by = f.y0; by <= f.y1; ++by)
							for (int bz = f.z_top; bz < (int)c.z; ++bz)
								if (bx >= 0 && bx < 512 && by >= 0 && by < 512 &&
								    bz >= 0 && bz < 64)
									map->SetExtraSolid(bx, by, bz, true);
					// The tone the kind breaks into - the frames walk
				// their own three - and the box's own stand, kept
			// for the next packet's read of what fell.
				StoodBox stood;
				stood.key = word_model.name + "#" +
				  std::to_string(c.x) + "," +
				  std::to_string(c.y) + "," +
				  std::to_string(c.z) + "," +
				  std::to_string(c.face);
				stood.path = word_model.path;
				stood.breakable = word_model.hits > 0;
				stood.decoration = word_model.decoration != 0;
				stood.frame =
				  word_model.name.rfind("Frame ", 0) == 0;
				stood.drawn = m != nullptr;
				stood.at = pos + MakeVector3(
				  0.0F, 0.0F,
				  -dims.z * word_model.scale * 0.5F);
				stood.half = MakeVector3(hx, hy, hz);
				now_stood.push_back(stood);
				cli.AddLocalEntity(stmp::make_unique<ContainerEntity>(
					cli, std::move(model), pos, word_model.scale,
					static_cast<int>(c.face), static_cast<int>(i),
					static_cast<int>(word_model.hits),
					stood.frame
					  ? FrameTone(frame_pick)
					  : PropTone(word_model.path),
					word_model.name,
					word_model.decoration != 0,
					static_cast<float>(word_model.sink) * 0.1F,
					static_cast<float>(word_model.shot),
					stood.key));
			}
			// The falls, read out of the two sets: every breakable,
			// drawn box the last packet stood and this one no
			// longer names broke since it was said - a burst of
			// the kind's own tone where it stood. A whole map's
			// turn is no fall to read, and a mass vanish past
			// kMaxFellAtOnce is the map's own business, not a
			// demolition the eye must answer.
			if (last_map == map) {
				std::set<std::string> stood_now;
				for (const StoodBox &s : now_stood)
					stood_now.insert(s.key);
				int vanished = 0;
				for (const StoodBox &s : last_stood)
					if (stood_now.count(s.key) == 0 && s.breakable &&
					    !s.decoration && s.drawn)
						++vanished;
				if (vanished <= kMaxFellAtOnce)
					for (const StoodBox &s : last_stood) {
						if (stood_now.count(s.key) != 0)
							continue;
						if (!s.breakable || s.decoration ||
						    !s.drawn)
							continue;
						// A fall the client itself brought down
						// already spoke its burst where the box
						// stood: the packet that agrees reads
						// it out of the set quietly.
						if (locally_felled.count(s.key) != 0)
							continue;
						const int drops = DebrisCount(
						  s.half.x * s.half.y * s.half.z * 8.0F);
						if (s.frame) {
							const int each = drops > 2 ? drops / 2 : 1;
							PropDebris(cli, s.at,
							          FrameTone(frame_pick++), each,
							          s.half * 0.7F, 1.0F);
							PropDebris(cli, s.at,
							          FrameTone(frame_pick++), each,
							          s.half * 0.7F, 1.0F);
						} else {
							PropDebris(cli, s.at,
							          PropTone(s.path), drops,
							          s.half * 0.7F, 1.0F);
						}
					}
			}
			last_map = map;
			last_stood = std::move(now_stood);
			locally_felled.clear();

			// The breakable count names the boxes the shot test
			// answers: zero standing means every pellet flies through
			// the props it meets.
			int breakable = 0;
			for (const ContainerEntity *e : Registry())
				if (!e->dead && e->hits > 0) ++breakable;
			SPLog("Ztalkah: %d containers standing, %d kinds, "
			      "%d breakable",
			      static_cast<int>(word.containers.size()),
			      static_cast<int>(word.models.size()), breakable);
		}

		void Client::ApplyContainers(ServerContainerWorld word) {
			ContainerEntity::ApplyServerContainers(*this, word);
		}

		int ContainerEntity::ShotHit(const Vector3 &start,
		                           const Vector3 &dir, float maxDist,
		                           Vector3 *hitPos) {
			// The aim's own lesson: rays never see a container's
			// cells, so the shot's own boxes answer - and only
			// breakable ones, for a crate's cells are the map's
			// business, not a shot's.
			int best = -1;
			float bestDist = maxDist;
			Vector3 bestPos;
			for (const ContainerEntity *e : Registry()) {
				if (e->dead || e->hits <= 0 || !e->model)
					continue;
				// The slab test: the ray's reach through the box,
				// in on the nearest face and out on the far one -
				// an empty span is a miss.
				float tmin = 0.0F, tmax = maxDist;
				const float o[3] = {start.x, start.y, start.z};
				const float d[3] = {dir.x, dir.y, dir.z};
				const float lo[3] = {e->shot_box.min.x,
				                     e->shot_box.min.y,
				                     e->shot_box.min.z};
				const float hi[3] = {e->shot_box.max.x,
				                     e->shot_box.max.y,
				                     e->shot_box.max.z};
				bool miss = false;
				for (int i = 0; i < 3; ++i) {
					if (std::abs(d[i]) < 1.0E-8F) {
						if (o[i] < lo[i] || o[i] > hi[i]) {
							miss = true;
							break;
						}
						continue;
					}
					float t1 = (lo[i] - o[i]) / d[i];
					float t2 = (hi[i] - o[i]) / d[i];
					if (t1 > t2) std::swap(t1, t2);
					tmin = std::max(tmin, t1);
					tmax = std::min(tmax, t2);
					if (tmin > tmax) {
						miss = true;
						break;
					}
				}
				if (miss) continue;
				// A box the eye stands inside, or one whose near wall
				// starts within a breath of it, eats no shot: the
				// pellet starts in the box's own air and flies on to
				// whatever stands beyond the box.
				if (tmin < 0.1F) continue;
				const Vector3 p = start + dir * tmin;
				const float dist = (p - start).GetLength();
				if (dist <= bestDist) {
					best = e->index;
					bestDist = dist;
					bestPos = p;
				}
			}
			if (hitPos && best >= 0)
				*hitPos = bestPos;
			return best;
		}

		int ContainerEntity::AimedContainer(const Vector3 &eye,
		                                    const Vector3 &front,
		                                    float reach) {
			// The aim is measured against the boxes themselves, not the
			// map: rays never see a container's cells, so the standing
			// registry is the only thing that knows where a box is.
			int best = -1;
			float best_off = 0.0F;
			float best_along = 0.0F;
			for (const ContainerEntity *e : Registry()) {
				if (e->dead || e->decoration)
					continue;
				// The box's centre point, one block above the plane it
				// rests on.
				const Vector3 to =
				  e->position + MakeVector3(0.0F, 0.0F, -1.0F) - eye;
				const float along = Vector3::Dot(to, front);
				if (along <= 0.5F || along > reach)
					continue;
				const float off = std::sqrt(std::max(
				  0.0F, to.GetSquaredLength() - along * along));
				if (off > kLootAimRadius)
					continue;
				if (best < 0 || off < best_off ||
				    (off == best_off && along < best_along)) {
					best = e->index;
					best_off = off;
					best_along = along;
				}
			}
			return best;
		}

		std::string ContainerEntity::ContainerName(int index) {
			for (const ContainerEntity *e : Registry())
				if (!e->dead && e->index == index)
					return e->name;
			return {};
		}

		Vector4 ContainerEntity::PropColour(int index) {
			for (const ContainerEntity *e : Registry())
				if (!e->dead && e->index == index)
					return e->colour;
			// No such box stands: a plain grey answers.
			return MakeVector4(127.0F / 255.0F,
			                   127.0F / 255.0F,
			                   127.0F / 255.0F, 1.0F);
		}

		void Client::ApplyLootContents(
		  std::vector<std::vector<LootStack>> held) {
			lootState.held = std::move(held);
			lootState.contentsReceived = true;
		}

		void Client::ApplyLootInventory(std::vector<LootStack> items,
		                                std::uint8_t tier,
		                                LootStack helmet,
		                                LootStack vest,
		                                std::uint8_t spade) {
			lootState.pockets = std::move(items);
			lootState.tier = tier;
			lootState.helmet = helmet;
			lootState.vest = vest;
			lootState.spadeWorn = spade != 0;
			lootState.received = true;
			// The tool gates follow the packet at once: the spade's
			// own flag says whether the hands wear one, and a looted
			// gun is held when the pockets keep it.
			if (world) {
				auto p = world->GetLocalPlayer();
				if (p) {
					p.value().SetSpadeHeld(lootState.spadeWorn);
					p.value().SetWeaponHeld(lootState.hasWeapon());
					// The bricks ride their own word now, said at every rise,
					// dig and brick: the fifty a fresh body is born with
					// never stands on the hotbar. The grenades are the
					// pockets' stacks, the tin's count with the frag's, so
					// the tool throws what the loot gave.
					p.value().SetNumGrenades(
						lootState.stackCount(kLootItemGrenade));
					p.value().SetNumSmokes(
						lootState.stackCount(kLootItemSmokeGrenade));
					p.value().SetNumMines(
						lootState.stackCount(kLootItemMine));
					p.value().SetNumC4s(
						lootState.stackCount(kLootItemC4));
				}
			}
			// An armory gun wears its own dress, whose scripts the
			// start-up build leaves out: they load before the skins
			// are read, as the store's word does for its own. The
			// armory's paks are named first, so the same build joins
			// their own skin scripts.
			Stalkah::LootArmoryScripts();
			for (const LootStack& held : lootState.pockets)
				if (LootIsArmory(held.item)) {
					LoadWeaponDressScripts();
					break;
				}
			// The worn gun's rung follows the pockets at once: the first
			// gun kept is set on the loot ladder, at the tier its shelf
			// drew for it, and an armory gun on its own table.
			ApplyWeaponTiers();
		}

		void Client::ApplyLootBlocks(std::uint8_t blocks) {
			// The bricks the pouch carries, the server's own count:
			// it stands over the hand's own measure at every rise,
			// dig and brick, that the two never drift apart.
			if (world) {
				auto p = world->GetLocalPlayer();
				if (p)
					p.value().SetNumBlocks(blocks);
			}
		}

	} // namespace client
} // namespace spades
