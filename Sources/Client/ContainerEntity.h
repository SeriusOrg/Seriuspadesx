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

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ILocalEntity.h"
#include <Core/Math.h>
#include <Core/RefCountedObject.h>

namespace spades {

	namespace client {
		class Client;
		class IModel;

		/** One container standing in the world, the Ztalkah extension's
		 *  own word drawn: the server owns where they stand (and, in
		 *  later milestones, what they hold); this entity is only what
		 *  meets the eye. The word comes whole and replaces everything
		 *  before it, so an entity lives exactly as long as the wire
		 *  says it does. */
		struct ServerContainer {
			std::uint8_t model = 0;  // an index into the word's model table
			std::uint16_t x = 0, y = 0;
			std::uint8_t z = 0;      // the ground plane it rests on
			// The quarter turn the box stands at, the cardinal its
			// model's own +x side faces.
			std::uint8_t face = 0;
		};

		/** The word as a whole: the models once (the name the interface
		 *  will say, the path the renderer draws and the scale it draws
		 *  it at), then every container standing. */
		struct ServerContainerWorld {
			struct Model {
				std::string name, path;
				float scale = 0.25F;  // the scale the word carries
			};
			std::vector<Model> models;
			std::vector<ServerContainer> containers;
		};

		/** The container drawn. Purely cosmetic; where they stand and
		 *  what they hold is the server's own. Assets flat under
		 *  Models/MapObjects/Containers (the Stalkah pak's own layout,
		 *  mounted without the folder's own name); every registration
		 *  is guarded, so a missing file leaves the container standing
		 *  all the less for it, never the game down. */
		class ContainerEntity : public ILocalEntity {
			Client &client;
			Handle<IModel> model;  // may be null when the file is absent
			Vector3 position;
			float scale = 0.25F;
			int face = 0;          // the quarter turn the box stands at
			int index = -1;        // the box's place in the standing word
			std::string name;      // the name the interface says
			bool dead = false;

		public:
			ContainerEntity(Client &client, Handle<IModel> model, Vector3 position,
			                 float scale, int face, int index,
			                 const std::string &name);
			~ContainerEntity();

			bool Update(float dt) override;
			void Render3D() override;

			/** The whole standing set as the Ztalkah wire says it:
			 *  replaces everything - what the word does not name is
			 *  not standing. */
			static void ApplyServerContainers(Client &client,
			                                   const ServerContainerWorld &word);

			/** The box the eye looks at within `reach` blocks, measured
			 *  to the standing registry alone - the rays never see a
			 *  container's cells, so the aim is taken to the box itself.
			 *  -1 when no box is looked at. */
			static int AimedContainer(const Vector3 &eye, const Vector3 &front,
			                          float reach);
			/** The box's own name, or the empty string when no box of
			 *  that index stands. */
			static std::string ContainerName(int index);
			// How far the loot's eye reaches (blocks), and how wide a box
			// it catches: the aim's own measure, the pie menu's tile's.
			static constexpr float kLootReach = 4.5F;
			static constexpr float kLootAimRadius = 1.8F;

		private:
			// the live entities, so the whole word can replace them
			static std::vector<ContainerEntity *> &Registry();
		};
	} // namespace client
} // namespace spades
