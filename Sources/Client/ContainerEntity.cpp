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

// The loot mode's containers, drawn: the Ztalkah extension says the whole
// standing set every five seconds, and this file only draws what the wire
// says - the models the word names, at the ground planes it rests them on.

#include "ContainerEntity.h"

#include <algorithm>
#include <cmath>

#include "Client.h"
#include "GameMap.h"
#include "IModel.h"
#include "World.h"
#include "IRenderer.h"
#include <Core/Debug.h>
#include <Core/TMPUtils.h>

namespace spades {

	namespace client {

		std::vector<ContainerEntity *> &ContainerEntity::Registry() {
			static std::vector<ContainerEntity *> live;
			return live;
		}

		ContainerEntity::ContainerEntity(Client &client, Handle<IModel> model,
		                                  Vector3 position, float scale)
		    : client(client), model(std::move(model)), position(position),
		      scale(scale) {
			Registry().push_back(this);
		}

		ContainerEntity::~ContainerEntity() {
			auto &live = Registry();
			auto it = std::find(live.begin(), live.end(), this);
			if (it != live.end())
				live.erase(it);
		}

		bool ContainerEntity::Update(float) { return !dead; }

		void ContainerEntity::Render3D() {
			SPADES_MARK_FUNCTION();

			if (!model)
				return;
			ModelRenderParam param;
			// The kv6 pivot is the file's own (the crate's sits at the
			// box's centre, not its feet), so the draw anchors on the
			// mesh's bounding box instead: the box's bottom edge
			// (z-down: its max) drops onto the ground plane, and the
			// model stands however its pivot was placed.
			AABB3 bb = model->GetBoundingBox();
			param.matrix =
			  Matrix4::Translate(position - MakeVector3(0.f, 0.f, bb.max.z) * scale) *
			  Matrix4::Scale(scale);
			client.GetRenderer().RenderModel(*model, param);
		}

		void ContainerEntity::ApplyServerContainers(Client &cli,
		                                           const ServerContainerWorld &word) {
			// Nothing can stand before the world does; the wire's whole
			// word comes again every five seconds, so this one is simply
			// missed.
			if (!cli.GetWorld())
				return;
			// A Handle is no bool to MSVC's && : the raw pointers are.
			GameMap *map = cli.GetWorld()->GetMap().GetPointerOrNull();
			// The collision follows the word as one: every cell the old
			// word lent comes back, and the new word's own stand in
			// their place.
			if (map)
				map->ClearExtraSolids();

			// What the word does not name is not standing: every live
			// container comes down, and the word's own stand in its
			// place.
			for (ContainerEntity *ent : Registry())
				ent->dead = true;

			for (const ServerContainer &c : word.containers) {
				if (c.model >= word.models.size())
					continue;
				// RegisterModel throws when the file is missing; the
				// container then stands all the less for it, never the
				// game down.
				Handle<IModel> model;
				try {
					model = cli.GetRenderer().RegisterModel(word.models[c.model].path.c_str());
				} catch (...) {
				}
				const Vector3 pos(static_cast<float>(c.x) + 0.5F,
				                  static_cast<float>(c.y) + 0.5F,
				                  static_cast<float>(c.z));
				// The collision box: the model's own box, seated on the
				// ground plane the same way the draw seats it. A model
				// that never loaded lends no cells: an invisible
				// container is no wall. The rays never see these cells,
				// so nothing digs them and nothing destroys them: the
				// crate stands as long as the word names it.
				IModel *m = model.GetPointerOrNull();
				if (m && map) {
					const AABB3 bb = m->GetBoundingBox();
					const float scale = word.models[c.model].scale;
					const float hw = (bb.max.x - bb.min.x) * 0.5F * scale;
					const float hh = (bb.max.y - bb.min.y) * 0.5F * scale;
					const float ht = (bb.max.z - bb.min.z) * scale;
					const float px = static_cast<float>(c.x) + 0.5F;
					const float py = static_cast<float>(c.y) + 0.5F;
					const int x0 = (int)std::floor(px - hw);
					const int x1 = (int)std::floor(px + hw);
					const int y0 = (int)std::floor(py - hh);
					const int y1 = (int)std::floor(py + hh);
					const int zTop =
					  (int)std::floor(static_cast<float>(c.z) - ht);
					for (int bx = x0; bx <= x1; ++bx)
						for (int by = y0; by <= y1; ++by)
							for (int bz = zTop; bz < (int)c.z; ++bz)
								if (bx >= 0 && by >= 0 && bz >= 0)
									map->SetExtraSolid(bx, by, bz, true);
				}
				cli.AddLocalEntity(stmp::make_unique<ContainerEntity>(
					cli, std::move(model), pos,
					word.models[c.model].scale));
			}
			SPLog("Ztalkah: %d containers standing, %d kinds",
			      static_cast<int>(word.containers.size()),
			      static_cast<int>(word.models.size()));
		}

		void Client::ApplyContainers(ServerContainerWorld word) {
			ContainerEntity::ApplyServerContainers(*this, word);
		}

	} // namespace client
} // namespace spades
