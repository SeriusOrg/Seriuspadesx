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
// The client's parsing of the loot mode's containers, in one place.
//
// The Ztalkah packet carries the containers as its first sub packet. By
// the time the client gets there, the packet id and the sub packet byte
// have both been consumed already - the dispatcher took the id, the
// switch took the sub - so what is left is the containers' body, and
// that is what is read. Asking for the whole packet there instead made
// the reader look at the body's first bytes and call them a packet id
// (the store's own lesson, StoreParser.h): every packet arrived and
// every packet was dropped.
//
// Kept inline in one place, so the handler and the parser cannot drift.

#include <cstddef>
#include <cstdint>

#include <Training/Protocol.h>

#include "ContainerEntity.h"

namespace spades {
	namespace client {

		/** The Ztalkah packet's sub ids, as the client reads them: the
		 *  whole standing set of containers, what every box holds,
		 *  what this player's pockets hold, and the bricks its pouch
		 *  carries. */
		constexpr std::uint8_t kZtalkahSubContainers = 0;
		constexpr std::uint8_t kZtalkahSubContents = 1;
		constexpr std::uint8_t kZtalkahSubInventory = 2;
		constexpr std::uint8_t kZtalkahSubBlocks = 3;
		constexpr std::uint8_t kZtalkahSubSilencedFlags = 4;
		constexpr std::uint8_t kZtalkahSubContainerSilencedFlags = 5;
		constexpr std::uint8_t kZtalkahSubCharmFlags = 6;
		constexpr std::uint8_t kZtalkahSubContainerCharmFlags = 7;
		constexpr std::uint8_t kZtalkahSubScrapState = 8;
		constexpr std::uint8_t kZtalkahSubActionState = 9;

		/** Reads the body of a Containers sub packet - the bytes after
		 *  the packet id and the sub packet byte - into `world`, and
		 *  returns whether it was one. False when the bytes are not a
		 *  sub packet this reader knows, in which case `world` is
		 *  untouched. */
		inline bool ParseContainersBody(const std::uint8_t *data, std::size_t len,
		                                ServerContainerWorld &world) {
			proto::ByteReader br(data, len);
			proto::ContainerState s;
			if (!proto::read_containers_body(br, s))
				return false;
			// Nothing may be left over: the body is exactly as long as
			// it says.
			if (br.can_read(1))
				return false;

			ServerContainerWorld made;
			for (const auto &m : s.models) {
				ServerContainerWorld::Model out;
				out.name = m.name;
				out.path = m.model;
				out.scale = m.scale;
				out.hitbox = m.hitbox;
				out.hits = m.hits;
				out.decoration = m.decoration;
				out.wall = m.wall;
				out.collide = m.collide;
				out.sink = m.sink;
				out.shot = m.shot;
				made.models.push_back(std::move(out));
			}
			for (const auto &c : s.standing) {
				ServerContainer cont;
				cont.model = c.model;
				cont.x = c.x;
				cont.y = c.y;
				cont.z = c.z;
				cont.face = c.face;
				made.containers.push_back(cont);
			}
			world = std::move(made);
			return true;
		}

		/** Reads the body of a Contents sub packet - the bytes after
		 *  the packet id and the sub packet byte - into `held`: what
		 *  each box holds, indexed by the box's index in the standing
		 *  set. False when the bytes are not a sub packet this reader
		 *  knows. */
		inline bool ParseContentsBody(const std::uint8_t *data, std::size_t len,
		                              std::vector<std::vector<LootStack>> &held) {
			proto::ByteReader br(data, len);
			proto::ContentsState s;
			if (!proto::read_contents_body(br, s))
				return false;
			// Nothing may be left over: the body is exactly as long as
			// it says.
			if (br.can_read(1))
				return false;
			std::vector<std::vector<LootStack>> made;
			for (const auto &entry : s.held) {
				// A box the packet does not name holds nothing; a box
				// named twice keeps the last entry, and stacks ride
				// whole, counts and all.
				if (entry.container >= made.size())
					made.resize(entry.container + 1);
				made[entry.container].clear();
				for (const proto::LootItem &thing : entry.items)
					made[entry.container].push_back(
					  LootStack{thing.id, thing.count,
					  (thing.flags & proto::kLootFlagSilenced) != 0,
					  proto::loot_charm(thing.flags)});
			}
			held = std::move(made);
			return true;
		}

		/** Reads the body of an Inventory sub packet the same way, into
		 *  `items`: this player's pockets, `tier`: the backpack
		 *  tier they are carried with, `helmet` and `vest`: the armor
		 *  the body wears, a zero item meaning none, and `spade`:
		 *  whether the hands wear a looted one. */
		inline bool ParseInventoryBody(const std::uint8_t *data, std::size_t len,
		                               std::vector<LootStack> &items,
		                               std::uint8_t &tier,
		                               LootStack &helmet,
		                               LootStack &vest,
		                               std::uint8_t &spade) {
			proto::ByteReader br(data, len);
			proto::InventoryState s;
			if (!proto::read_inventory_body(br, s))
				return false;
			if (br.can_read(1))
				return false;
			items.clear();
			for (const proto::LootItem &thing : s.items)
				items.push_back(LootStack{thing.id, thing.count,
					  (thing.flags & proto::kLootFlagSilenced) != 0,
					  proto::loot_charm(thing.flags)});
			tier = s.tier;
			helmet = LootStack{s.helmet.id, s.helmet.count};
			vest = LootStack{s.vest.id, s.vest.count};
			spade = s.spade;
			return true;
		}

		/** Reads the pocket instance flags that follow an Inventory word. */
		inline bool ParseSilencedFlagsBody(const std::uint8_t *data,
		                                   std::size_t len,
		                                   std::vector<std::uint8_t> &flags) {
			proto::ByteReader br(data, len);
			if (!proto::read_silenced_flags_body(br, flags))
				return false;
			return !br.can_read(1);
		}


		/** Reads the box instance flags that follow a Contents word. */
		inline bool ParseContainerSilencedFlagsBody(
		  const std::uint8_t *data, std::size_t len,
		  proto::ContainerSilencedFlagsState &state) {
			proto::ByteReader br(data, len);
			if (!proto::read_container_silenced_flags_body(br, state))
				return false;
			return !br.can_read(1);
		}

		/** Reads the pocket charm indices that follow an Inventory word. */
		inline bool ParseCharmFlagsBody(const std::uint8_t *data,
		                                std::size_t len,
		                                std::vector<std::uint8_t>& charms) {
			proto::ByteReader br(data, len);
			if (!proto::read_charm_flags_body(br, charms))
				return false;
			return !br.can_read(1);
		}

		/** Reads the server-owned scrap counter and economy table. */
		inline bool ParseScrapStateBody(const std::uint8_t *data,
		                                std::size_t len,
		                                proto::ScrapState &state) {
			proto::ByteReader br(data, len);
			if (!proto::read_scrap_state_body(br, state))
				return false;
			return !br.can_read(1);
		}

		/** Reads the server-owned timed action state. */
		inline bool ParseActionStateBody(const std::uint8_t *data,
		                                std::size_t len,
		                                proto::ActionState &state) {
			proto::ByteReader br(data, len);
			if (!proto::read_action_state_body(br, state))
				return false;
			return !br.can_read(1);
		}

		/** Reads the box charm indices that follow a Contents word. */
		inline bool ParseContainerCharmFlagsBody(
		  const std::uint8_t *data, std::size_t len,
		  proto::ContainerCharmFlagsState &state) {
			proto::ByteReader br(data, len);
			if (!proto::read_container_charm_flags_body(br, state))
				return false;
			return !br.can_read(1);
		}

	} // namespace client
} // namespace spades
