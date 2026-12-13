#pragma once
// The client's copy of the Ztalkah loot, as the mode's own packet carries
// it: what every box holds (sub 1) and what this player's pockets do
// (sub 2). Kept here, header-only and free of server types, so Client.h
// and the loot UI can both name it. The byte layouts must stay in step
// with proto::write_contents() and proto::write_inventory() in
// Training/Protocol.cpp.

#include <cstdint>
#include <vector>

namespace spades {
namespace client {

// The item ids the wire carries. Zero is no item, an empty slot's own
// stand-in; the first milestone's whole table is one spade a box.
constexpr std::uint8_t kLootItemSpade = 1;

/** The item's own name, or null when the id is not one the client knows.
 * Hardcoded English, the pie menu's built-in rings' way: the loot's
 * words are the mode's own, not the pak's. */
inline const char* LootItemName(std::uint8_t item) {
	switch (item) {
	case kLootItemSpade: return "Spade";
	default: return nullptr;
	}
}

struct LootState {
	/** What every box holds, by the box's index in the standing word.
	 * A box the word does not name holds nothing. */
	std::vector<std::vector<std::uint8_t>> held;
	bool contentsReceived = false;

	/** This player's own pockets, as the server last said them. */
	std::vector<std::uint8_t> pockets;
	bool received = false;

	/** Whether the pockets hold the item. */
	bool has(std::uint8_t item) const {
		for (std::uint8_t held : pockets)
			if (held == item)
				return true;
		return false;
	}
};

} // namespace client
} // namespace spades
