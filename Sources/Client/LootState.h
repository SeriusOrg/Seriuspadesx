#pragma once
// The client's copy of the Ztalkah loot, as the mode's own packet carries
// it: what every box holds (sub 1) and what this player's pockets do
// (sub 2). Kept here, header-only and free of server types, so Client.h
// and the loot UI can both name it. The byte layouts must stay in step
// with proto::write_contents() and proto::write_inventory() in
// Training/Protocol.cpp, and the item ids with Protocol.h's own table.

#include <cstdint>
#include <vector>

#include <Core/Math.h>

namespace spades {
namespace client {

// The item ids the wire carries. Zero is no item, an empty slot's own
// stand-in. Protocol.h names the same ids on the server's side; the
// two tables must stay in step.
constexpr std::uint8_t kLootItemSpade = 1;
constexpr std::uint8_t kLootItemBandage = 2;
constexpr std::uint8_t kLootItemMedkit = 3;
constexpr std::uint8_t kLootItemLightAmmo = 4;
constexpr std::uint8_t kLootItemHeavyAmmo = 5;
constexpr std::uint8_t kLootItemRifle = 6;
constexpr std::uint8_t kLootItemSMG = 7;
constexpr std::uint8_t kLootItemShotgun = 8;
constexpr std::uint8_t kLootItemBackpack2 = 9;
constexpr std::uint8_t kLootItemBackpack3 = 10;

/** One thing lying in a box or a pocket, and the pile it stands
 * in: a hand's own things count one, the goods that pile count
 * their own number. The wire says the same pair; Protocol.h
 * names the ids and the stack limits on the server's side. */
struct LootStack {
	std::uint8_t item = 0;
	std::uint8_t count = 1;
};

/** The item's own name, or null when the id is not one the client
 * knows. Hardcoded English, the pie menu's built-in rings' way: the
 * loot's words are the mode's own, not the pak's. */
inline const char* LootItemName(std::uint8_t item) {
	switch (item) {
	case kLootItemSpade: return "Spade";
	case kLootItemBandage: return "Bandages";
	case kLootItemMedkit: return "Medkit";
	case kLootItemLightAmmo: return "Light ammo";
	case kLootItemHeavyAmmo: return "Heavy ammo";
	case kLootItemRifle: return "Rifle";
	case kLootItemSMG: return "SMG";
	case kLootItemShotgun: return "Shotgun";
	case kLootItemBackpack2: return "Backpack II";
	case kLootItemBackpack3: return "Backpack III";
	default: return nullptr;
	}
}

/** The stock model a slot draws, or null when the item draws the
 * stand-in cube instead: the guns their own skins, everything else
 * the dev block, a black cube the tint lights. */
inline const char* LootItemModel(std::uint8_t item) {
	switch (item) {
	case kLootItemRifle: return "Models/Weapons/Rifle/Weapon.kv6";
	case kLootItemSMG: return "Models/Weapons/SMG/Weapon.kv6";
	case kLootItemShotgun: return "Models/Weapons/Shotgun/Weapon.kv6";
	default: return nullptr;
	}
}

/** The cube's own tint, false when the item draws a model. The words
 * the spec drew: white the bandages, green the medkit, yellow the
 * light ammo, red the heavy ammo, blue the backpacks, steel the spade. */
inline bool LootItemTint(std::uint8_t item, Vector3& tint) {
	switch (item) {
	case kLootItemSpade:
		tint = MakeVector3(0.55F, 0.55F, 0.62F);
		return true;
	case kLootItemBandage:
		tint = MakeVector3(1.0F, 1.0F, 1.0F);
		return true;
	case kLootItemMedkit:
		tint = MakeVector3(0.25F, 0.75F, 0.3F);
		return true;
	case kLootItemLightAmmo:
		tint = MakeVector3(0.95F, 0.85F, 0.15F);
		return true;
	case kLootItemHeavyAmmo:
		tint = MakeVector3(0.9F, 0.2F, 0.15F);
		return true;
	case kLootItemBackpack2:
	case kLootItemBackpack3:
		tint = MakeVector3(0.25F, 0.45F, 0.95F);
		return true;
	default: return false;
	}
}

/** The item's own category, Protocol.h's words said for the drawing:
 * the weapon shelf, the one worn gun, the pocket's own case. */
inline bool LootIsWeaponShelf(std::uint8_t item) {
	return item == kLootItemSpade || item == kLootItemRifle ||
	       item == kLootItemSMG || item == kLootItemShotgun ||
	       item == kLootItemBackpack2 || item == kLootItemBackpack3;
}
inline bool LootIsGun(std::uint8_t item) {
	return item == kLootItemRifle || item == kLootItemSMG ||
	       item == kLootItemShotgun;
}
inline bool LootIsEquipment(std::uint8_t item) {
	return item == kLootItemBandage || item == kLootItemMedkit ||
	       item == kLootItemLightAmmo || item == kLootItemHeavyAmmo;
}

struct LootState {
	/** What every box holds, by the box's index in the standing word.
	 * A box the word does not name holds nothing. */
	std::vector<std::vector<LootStack>> held;
	bool contentsReceived = false;

	/** This player's own pockets, as the server last said them. */
	std::vector<LootStack> pockets;
		/** The backpack's own level: how many cases the pockets carry. */
	std::uint8_t level = 1;
	bool received = false;

	/** Whether the pockets hold the item. */
	bool has(std::uint8_t item) const {
		for (const LootStack& held : pockets)
			if (held.item == item)
				return true;
		return false;
	}

	/** Whether a looted gun is worn: the weapon tool's own gate. */
	bool hasWeapon() const {
		for (const LootStack& held : pockets)
			if (LootIsGun(held.item))
				return true;
		return false;
	}
};

} // namespace client
} // namespace spades
