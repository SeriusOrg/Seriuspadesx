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

				// The shot box: the depth of the box a shot is
				// tested against, kept down from the mesh's own
				// top, in whole model voxels - the air under a
				// table's plate is not the table, and a bullet
				// through it flies on. Zero keeps the box whole.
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
		 *  undrawn, never crashes the game. */
		class ContainerEntity : public ILocalEntity {
			Client &client;
			Handle<IModel> model;  // may be null when the file is absent
			Vector3 position;
			float scale = 0.25F;
			int face = 0;          // the quarter turn the box stands at
			int index = -1;        // the container's index in the standing set
			std::string name;      // the name the interface shows
			AABB3 box;             // the drawn box, baked into world space
			AABB3 shot_box;        // the shot's own cut of the drawn box
			int hits = 0;          // the kind's own hits; 0: unbreakable
			int hits_left = 0;     // the count this box still stands
			Vector4 colour;       // the tone the kind breaks into
			bool dead = false;
			bool decoration = false;  // the seen-only kind: walked through, shot over
			float sink = 0.0F;  // the draw's drop of the mesh, in voxels
			float clock = 0.0F;      // the entity's own seconds
			float flinch_at = -10.0F; // when a shot was last felt
			std::string key;      // the packet's own name for this stand

		public:
			ContainerEntity(Client &client, Handle<IModel> model, Vector3 position,
			                 float scale, int face, int index, int hits,
			                 Vector4 colour, const std::string &name,
			                 bool decoration, float sink, float shot,
			                 const std::string &key);
			~ContainerEntity();

			bool Update(float dt) override;
			void Render3D() override;

			/** Applies the whole standing set from the Ztalkah packet:
			 *  it replaces everything, so what the packet does not
			 *  name is not standing. */
			static void ApplyServerContainers(Client &client,
			                                   const ServerContainerWorld &word);

			/** Returns the container the eye looks at within `reach`
			 *  blocks, measured against the standing registry alone -
			 *  map rays never see a container's cells, so the aim is
			 *  tested against the boxes themselves. -1 when no box is
			 *  looked at. */
			static int AimedContainer(const Vector3 &eye, const Vector3 &front,
			                          float reach);
			/** The first breakable prop a ray meets within
			 *  `maxDist` blocks, against the standing registry's
			 *  shot boxes alone - only the breakable ones answer,
			 *  for a crate's cells are the map's own business. -1
			 *  and an untouched `hitPos` when no prop is met. */
			static int ShotHit(const Vector3 &start, const Vector3 &dir,
			                   float maxDist, Vector3 *hitPos);
			/** The named container shudders: a hit it survives
			 *  still shows where the bullet went. */
			static void Flinch(int index);
			/** One pellet of the local player's own shot lands on
			 * the named container: the client keeps the count, and
			 * the box that has none left falls on the spot -
			 * true when it fell, the word the server is told. */
			static bool LocalShot(int index);
			/** The burst a surviving hit throws from the spot the
			 *  shot went down: the kind's own tone at half the
			 *  fall's own size. */
			static void HitDebris(int index, Vector3 pos);
			/** The container's name, or the empty string when no
			 *  container of that index is standing. */
			static std::string ContainerName(int index);
			/** The tone the kind of that index breaks into:
			 *  a plain grey when no such container stands. */
			static Vector4 PropColour(int index);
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
