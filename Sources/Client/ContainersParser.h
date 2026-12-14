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
// The client's reading of the loot mode's containers, in one place.
//
// The Ztalkah packet carries the containers as its first sub packet. By
// the time the client gets there, the packet id and the sub packet byte
// have both been eaten already - the dispatcher took the id, the switch
// took the sub - so what is left is the containers' body, and that is
// what is read. Asking for the whole packet there instead made the
// reader look at the body's first bytes and call them a packet id (the
// store's own lesson, StoreParser.h): every word arrived and every word
// was dropped.
//
// Kept inline in one shape, so the handler and the word cannot drift.

#include <cstddef>
#include <cstdint>

#include <Training/Protocol.h>

#include "ContainerEntity.h"

namespace spades {
	namespace client {

		/** The Ztalkah packet's sub ids, as the client reads them: the
		 *  whole standing set of containers, what every box holds, and
		 *  what this player's pockets do. */
		constexpr std::uint8_t kZtalkahSubContainers = 0;
		constexpr std::uint8_t kZtalkahSubContents = 1;
		constexpr std::uint8_t kZtalkahSubInventory = 2;

		/** Reads the body of a Containers word - the bytes after the
		 *  packet id and the sub packet byte - into `world`, and says
		 *  whether it was one. False when the bytes are not a word this
		 *  reader knows, in which case `world` is untouched. */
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

		/** Reads the body of a Contents word - the bytes after the
		 *  packet id and the sub packet byte - into `held`: what each
		 *  box holds, by the box's index in the standing word. False
		 *  when the bytes are not a word this reader knows. */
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
				// A box the word does not name holds nothing; a box said
				// twice keeps the last word, and the wire's own piles
				// ride whole, their counts and all.
				if (entry.container >= made.size())
					made.resize(entry.container + 1);
				made[entry.container].clear();
				for (const proto::LootItem &thing : entry.items)
					made[entry.container].push_back(
					  LootStack{thing.id, thing.count});
			}
			held = std::move(made);
			return true;
		}

		/** Reads the body of an Inventory word the same way, into
		 *  `items`: this player's own pockets, and `tier`: the backpack
		 *  it carries them in. */
		inline bool ParseInventoryBody(const std::uint8_t *data, std::size_t len,
		                               std::vector<LootStack> &items,
		                               std::uint8_t &tier) {
			proto::ByteReader br(data, len);
			proto::InventoryState s;
			if (!proto::read_inventory_body(br, s))
				return false;
			if (br.can_read(1))
				return false;
			items.clear();
			for (const proto::LootItem &thing : s.items)
				items.push_back(LootStack{thing.id, thing.count});
			tier = s.tier;
			return true;
		}

	} // namespace client
} // namespace spades
