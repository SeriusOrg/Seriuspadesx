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
		class Corpse;
		class IModel;

		/** One container standing in the world, as carried by the
		 *  Ztalkah extension's packet: the server owns where they
		 *  stand (and what they hold); this entity only draws them.
		 *  Each packet carries the whole standing set and replaces
		 *  everything before it, so an entity lives exactly as long
		 *  as the server says it does. */
		struct ServerContainer {
			std::uint8_t model = 0;  // index into the packet's model table
			std::uint16_t x = 0, y = 0;
			std::uint8_t z = 0;      // the ground plane it rests on
			// The quarter turn the box stands at: the cardinal its
			// model's +x side faces.
			std::uint8_t face = 0;
		};

		struct ServerCorpseBinding {
			std::uint16_t container = 0;
			std::uint32_t corpse = 0;
			std::uint8_t player = 0;
		};

		/** The whole packet: the model table first (the name the
		 *  interface shows, the model path the renderer loads and the
		 *  scale it draws it at), then every standing container. */
		struct ServerContainerWorld {
			struct Model {
				std::string name, path;
				float scale = 0.25F;  // the draw scale, blocks per voxel
				// A breakable prop's own numbers: the cell cap in
				// tenths of a block (0: the model's own height) and
				// the hits it takes before it falls (0: no shot or
				// blast ever fells it).
				std::uint8_t hitbox = 0, hits = 0;
				// The decoration mark: a kind that stands only to be
				// seen - no aim finds it, no shot fells it, no blast
				// topples it, and it leaves with the block it stands on.
				std::uint8_t decoration = 0;
				// The wall-hugging mark: the box stands its back
				// flush against the wall its face names.
				std::uint8_t wall = 0;

				// The collision mark: zero and the box lends the map no
				// cell - walked over and shot through, shelves and all.
				std::uint8_t collide = 1;

				// The sink: how deep the kind sits in its own anchor,
				// in tenths of a model voxel - the drawn grid's feet
				// are not always the mesh's own.
				std::uint8_t sink = 0;

				// The shot cut still rides the wire, read and kept:
				// the map's own blocks own the shots now, and the
				// draw never tests a ray itself.
				std::uint8_t shot = 0;
			};
			std::vector<Model> models;
			std::vector<ServerContainer> containers;
		};

		/** The drawn container. Purely cosmetic: placement and
		 *  contents are owned by the server. Assets are loaded from
		 *  Models/MapObjects/Containers (the Stalkah pak layout,
		 *  mounted without the folder name); every model registration
		 *  is guarded, so a missing file only leaves that container
		 *  undrawn, never crashes the game.
		 *  Each packet carries the whole standing set, but the apply
		 *  keeps the entities whose key (name#x,y,z,face) the new set
		 *  still names, so a map of tufts is not rebuilt per packet. */
		class ContainerEntity : public ILocalEntity {
			Client &client;
			Handle<IModel> model;  // may be null when the file is absent
			Vector3 position;
			float scale = 0.25F;
			int face = 0;          // the quarter turn the box stands at
			int index = -1;        // the container's index in the standing set
			std::string name;      // the name the interface shows
			bool dead = false;
			bool decoration = false;  // the seen-only kind: walked through, shot over
			float sink = 0.0F;  // the draw's drop of the mesh, in voxels
			float clock = 0.0F;      // the entity's own seconds
			std::uint32_t corpseId = 0;
			int corpsePlayer = -1;
			// The packet's own identity of the spot: name#x,y,z,face.
			// Two packets naming the same key reuse this entity.
			std::string key;
			Corpse *LootCorpse() const;

		public:
			ContainerEntity(Client &client, Handle<IModel> model,
			                 Vector3 position, float scale, int face,
			                 int index, const std::string &name,
			                 bool decoration, float sink,
			                 const std::string &key);
			~ContainerEntity();

			bool Update(float dt) override;
			void Render3D() override;

			/** Applies the whole standing set from the Ztalkah packet:
			 *  it replaces everything, so what the packet does not
			 *  name is not standing. */
			static void ApplyServerContainers(Client &client,
			                                   const ServerContainerWorld &word);
			/** Applies the complete v2 body-binding set. Ragdolls whose ids are
			 *  no longer present belong to emptied bodies and are removed. */
			static void ApplyCorpseBindings(Client &client,
			  const std::vector<ServerCorpseBinding> &bindings);

			/** Returns the container the eye looks at within `reach`
			 * blocks, measured against the standing registry: the
			 * collide-less kinds lend the map no cell, so the aim
			 * keeps the registry where a ray sees nothing. -1 when
			 * no box is looked at. */
			static int AimedContainer(const Vector3 &eye, const Vector3 &front,
			                          float reach);
			/** The container's name, or the empty string when no
			 *  container of that index is standing. */
			static std::string ContainerName(int index);
			// Loot interaction distance (blocks) and aim radius: used
			// by the aim and the pie menu tile.
			static constexpr float kLootReach = 4.5F;
			static constexpr float kLootAimRadius = 1.8F;

		private:
			// the live entities, so a whole-set packet can replace them
			static std::vector<ContainerEntity *> &Registry();
		};
	} // namespace client
} // namespace spades
