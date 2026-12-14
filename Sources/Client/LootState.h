#pragma once
// The client's copy of the Ztalkah loot, as the mode's own packet carries
// it: what every box holds (sub 1) and what this player's pockets do
// (sub 2). Kept here, header-only and free of server types, so Client.h
// and the loot UI can both name it. The byte layouts must stay in step
// with proto::write_contents() and proto::write_inventory() in
// Training/Protocol.cpp, and the item ids with Protocol.h's own table.

#include <cstdint>
#include <string>
#include <vector>

#include <Core/Math.h>

namespace spades {
namespace client {

// The item ids the wire carries. Zero is no item, an empty slot's own
// stand-in. The plain goods stand each on one id of their own; the
// guns, the backpacks and the armor wear tiers instead, one id a
// tier: fifteen gun ids laid out kind by tier from their own base,
// five backpack ids from theirs, five vest ids and five helmet ids
// from theirs. Protocol.h names the same ids on the server's side;
// the two tables must stay in step.
constexpr std::uint8_t kLootItemSpade = 1;
constexpr std::uint8_t kLootItemBandage = 2;
constexpr std::uint8_t kLootItemMedkit = 3;
constexpr std::uint8_t kLootItemLightAmmo = 4;
constexpr std::uint8_t kLootItemHeavyAmmo = 5;
// The tiers the loot's things wear, five the ladder's own height:
// grey the first, green the second, blue the third, purple the
// fourth, gold the fifth.
constexpr std::uint8_t kLootItemTierMax = 5;
// The guns' own run: the three kinds the five tiers each, kind
// first - rifle, SMG, shotgun.
constexpr std::uint8_t kLootItemGunBase = 6;
// The backpacks' own run: one id a tier, the first the rise's own.
constexpr std::uint8_t kLootItemBackpackBase = 21;
// The shotgun's shells, a plain good whose id stands past the runs
// the tiers own.
constexpr std::uint8_t kLootItemShotgunAmmo = 26;
// The armor's own runs: one id a tier - five vests, five helmets -
// the vest the body's own hurts, the helmet the head's. A copy's
// count is the durability it stands in the body's place.
constexpr std::uint8_t kLootItemVestBase = 27;
constexpr std::uint8_t kLootItemHelmetBase = 32;
// The last id the table knows - the helmets' own run ends it:
// every array the client keeps by id is sized past it.
constexpr std::uint8_t kLootItemIdMax = 36;

/** One thing lying in a box or a pocket, and the pile it stands
 * in: a hand's own things count one, the goods that pile count
 * their own number. The wire says the same pair; Protocol.h
 * names the ids and the stack limits on the server's side. */
struct LootStack {
	std::uint8_t item = 0;
	std::uint8_t count = 1;
};

/** The item's own category, Protocol.h's words said for the drawing:
 *  the weapon shelf, the one worn gun, the pocket's own case. */
inline bool LootIsGun(std::uint8_t item) {
	return item >= kLootItemGunBase &&
	       item < kLootItemGunBase + 3 * kLootItemTierMax;
}
inline bool LootIsBackpack(std::uint8_t item) {
	return item >= kLootItemBackpackBase &&
	       item < kLootItemBackpackBase + kLootItemTierMax;
}
/** The armor, one id a tier: the vest the body's own hurts, the
 *  helmet the head's. */
inline bool LootIsVest(std::uint8_t item) {
	return item >= kLootItemVestBase &&
	       item < kLootItemVestBase + kLootItemTierMax;
}
inline bool LootIsHelmet(std::uint8_t item) {
	return item >= kLootItemHelmetBase &&
	       item < kLootItemHelmetBase + kLootItemTierMax;
}
inline bool LootIsArmor(std::uint8_t item) {
	return LootIsVest(item) || LootIsHelmet(item);
}
/** The gun's own kind - rifle, SMG, shotgun - the order the wire's
 *  ChangeWeapon word carries them in. */
inline std::uint8_t LootGunKind(std::uint8_t item) {
	return (item - kLootItemGunBase) / kLootItemTierMax;
}
/** The tier an item wears: its own rung for a gun, a backpack or
 *  an armor, the first for every plain thing. */
inline std::uint8_t LootItemTier(std::uint8_t item) {
	if (LootIsGun(item))
		return (item - kLootItemGunBase) % kLootItemTierMax + 1;
	if (LootIsBackpack(item))
		return item - kLootItemBackpackBase + 1;
	if (LootIsVest(item))
		return item - kLootItemVestBase + 1;
	if (LootIsHelmet(item))
		return item - kLootItemHelmetBase + 1;
	return 1;
}
inline bool LootIsWeaponShelf(std::uint8_t item) {
	return item == kLootItemSpade || LootIsGun(item) ||
	       LootIsBackpack(item);
}
inline bool LootIsEquipment(std::uint8_t item) {
	return item == kLootItemBandage || item == kLootItemMedkit ||
	       item == kLootItemLightAmmo || item == kLootItemHeavyAmmo ||
	       item == kLootItemShotgunAmmo || LootIsArmor(item);
}

/** The item's own name, empty when the id is not one the client
 *  knows. A gun wears its tier beside its name - the tile's colour
 *  says it too, the name says it plain. Hardcoded English, the pie
 *  menu's built-in rings' way: the loot's words are the mode's own,
 *  not the pak's. */
inline std::string LootItemName(std::uint8_t item) {
	switch (item) {
	case kLootItemSpade: return "Spade";
	case kLootItemBandage: return "Bandages";
	case kLootItemMedkit: return "Medkit";
	case kLootItemLightAmmo: return "Light ammo";
	case kLootItemHeavyAmmo: return "Heavy ammo";
	case kLootItemShotgunAmmo: return "Shotgun shells";
	default: break;
	}
	if (LootIsGun(item)) {
		static const char* const kGunNames[3] = {"Rifle", "SMG",
		                                        "Shotgun"};
		return std::string(kGunNames[LootGunKind(item)]) + " T" +
		       std::to_string(LootItemTier(item));
	}
	if (LootIsBackpack(item)) {
		static const char* const kBagNames[kLootItemTierMax] = {
		  "Backpack I", "Backpack II", "Backpack III",
		  "Backpack IV", "Backpack V"};
		return kBagNames[LootItemTier(item) - 1];
	}
	if (LootIsArmor(item)) {
		static const char* const kArmorNames[2] = {
		  "Combat Vest", "Combat Helmet"};
		return std::string(
		           kArmorNames[LootIsHelmet(item) ? 1 : 0]) +
		       " T" + std::to_string(LootItemTier(item));
	}
	return {};
}

/** The stock model a slot draws, or null when the item draws the
 *  stand-in cube instead: the guns their own skins, the medkit its
 *  own box, the shells their crate, everything else the dev block,
 *  a black cube the tint lights. */
inline const char* LootItemModel(std::uint8_t item) {
	switch (item) {
	case kLootItemMedkit: return "Models/Items/Medkit.kv6";
	case kLootItemShotgunAmmo: return "Models/Items/ShellBox.kv6";
	default: break;
	}
	if (!LootIsGun(item))
		return nullptr;
	switch (LootGunKind(item)) {
	case 0: return "Models/Weapons/Rifle/Weapon.kv6";
	case 1: return "Models/Weapons/SMG/Weapon.kv6";
	default: return "Models/Weapons/Shotgun/Weapon.kv6";
	}
}

/** The cube's own tint, false when the item draws a model. The words
 * the spec drew: white the bandages, green the medkit, yellow the
 * light ammo, red the heavy ammo, blue the backpacks, steel the
 * spade, olive the vests, gunmetal the helmets. */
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
	case kLootItemShotgunAmmo:
		tint = MakeVector3(0.95F, 0.5F, 0.1F);
		return true;
	default:
		if (LootIsBackpack(item)) {
			tint = MakeVector3(0.25F, 0.45F, 0.95F);
			return true;
		}
		if (LootIsVest(item)) {
			tint = MakeVector3(0.35F, 0.45F, 0.28F);
			return true;
		}
		if (LootIsHelmet(item)) {
			tint = MakeVector3(0.45F, 0.5F, 0.58F);
			return true;
		}
		return false;
	}
}

/** The colour a tier paints its tile: grey the plain first, green
 *  the second, blue the third, purple the fourth, gold the fifth. */
inline Vector4 LootTierColor(std::uint8_t tier) {
	switch (tier) {
	case 2: return MakeVector4(0.16F, 0.42F, 0.20F, 0.85F);
	case 3: return MakeVector4(0.15F, 0.35F, 0.62F, 0.85F);
	case 4: return MakeVector4(0.42F, 0.22F, 0.62F, 0.85F);
	case 5: return MakeVector4(0.72F, 0.53F, 0.12F, 0.85F);
	default: return MakeVector4(0.30F, 0.30F, 0.30F, 0.85F);
	}
}

/** The weapon slots and the item cases a backpack's tier carries:
 *  one gun the first two tiers stand, two the next two, three the
 *  fifth; the cases, twice the tier's own count. */
inline std::uint8_t LootWeaponSlots(std::uint8_t tier) {
	return (tier + 1) / 2;
}
inline std::uint8_t LootItemSlots(std::uint8_t tier) {
	return tier * 2;
}

struct LootState {
	/** What every box holds, by the box's index in the standing word.
	 * A box the word does not name holds nothing. */
	std::vector<std::vector<LootStack>> held;
	bool contentsReceived = false;

	/** This player's own pockets, as the server last said them. */
	std::vector<LootStack> pockets;
	/** The backpack's own tier: the weapon slots and the cases the
	 * pockets carry. */
	std::uint8_t tier = 1;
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
