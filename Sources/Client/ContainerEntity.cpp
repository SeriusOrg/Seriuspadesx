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

#include "Client.h"
#include "IModel.h"
#include "IRenderer.h"
#include <Core/Debug.h>
#include <Core/TMPUtils.h>

namespace spades {

	namespace client {

		// The containers' render scale: the placeholder models are twelve
		// and ten voxels across, drawn at a quarter of their voxels, so a
		// crate reads three blocks across and a cabinet two and a half.
		static constexpr float kContainerScale = 0.25F;

		std::vector<ContainerEntity *> &ContainerEntity::Registry() {
			static std::vector<ContainerEntity *> live;
			return live;
		}

		ContainerEntity::ContainerEntity(Client &client, Handle<IModel> model,
		                                  Vector3 position)
		    : client(client), model(std::move(model)), position(position) {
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
			param.matrix = Matrix4::Translate(position) *
			               Matrix4::Scale(kContainerScale);
			client.GetRenderer().RenderModel(*model, param);
		}

		void ContainerEntity::ApplyServerContainers(Client &cli,
		                                           const ServerContainerWorld &word) {
			// Nothing can stand before the world does; the wire's whole
			// word comes again every five seconds, so this one is simply
			// missed.
			if (!cli.GetWorld())
				return;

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
				cli.AddLocalEntity(stmp::make_unique<ContainerEntity>(
					cli, std::move(model), pos));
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
