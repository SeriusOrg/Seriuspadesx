#pragma once
// The client's copy of the Ztalkah loot, as the mode's packet carries
// it: what every box holds (sub 1) and what this player's pockets hold
// (sub 2). Kept here, header-only and free of server types, so Client.h
// and the loot UI can both use it. The byte layouts must stay in step
// with proto::write_contents() and proto::write_inventory() in
// Training/Protocol.cpp, and the item ids with Protocol.h's table.

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <Core/Math.h>
#include <Training/Armory.h>

namespace spades {
namespace client {

// The item ids carried on the wire. Zero means no item, the empty
// slot's stand-in. Plain goods each have their own id; guns,
// backpacks and armor use tiers instead, one id per tier: fifteen
// gun ids laid out kind by tier from their base, five backpack ids
// from theirs, five vest ids and five helmet ids from theirs.
// Protocol.h defines the same ids on the server side; the two
// tables must stay in step.
constexpr std::uint8_t kLootItemSpade = 1;
constexpr std::uint8_t kLootItemBandage = 2;
constexpr std::uint8_t kLootItemMedkit = 3;
constexpr std::uint8_t kLootItemLightAmmo = 4;
constexpr std::uint8_t kLootItemHeavyAmmo = 5;
// The tier ladder has five rungs: grey, green, blue, purple, gold.
constexpr std::uint8_t kLootItemTierMax =
  static_cast<std::uint8_t>(training::armory::kTierCount);
// Gun ids: three kinds, five tiers each, kind first - rifle, SMG,
// shotgun.
constexpr std::uint8_t kLootItemGunBase = 6;
// Backpack ids: one id per tier; tier 1 is the backpack every player
// starts with.
constexpr std::uint8_t kLootItemBackpackBase = 21;
// Shotgun shells, a plain good whose id sits after the tiered runs.
constexpr std::uint8_t kLootItemShotgunAmmo = 26;
// Armor ids: one id per tier - five vests, five helmets - the vest
// covers the body's zones, the helmet the head's. A copy's count
// is the durability it absorbs in the body's place.
constexpr std::uint8_t kLootItemVestBase = 27;
constexpr std::uint8_t kLootItemHelmetBase = 32;
// The armory's own ids: five a weapon, one a tier, the weapons
// in the table's order. The run ends the table.
constexpr std::uint8_t kLootItemArmoryBase =
  static_cast<std::uint8_t>(training::armory::kItemIdBase);
// The grenades, plain goods past the armory's run: the frag and
// the smoke tin, thrown from the grenade tool, their stacks in
// the cases the whole reserve.
constexpr std::uint8_t kLootItemGrenade =
  kLootItemArmoryBase + kLootItemTierMax *
  static_cast<std::uint8_t>(training::armory::kWeaponCount);
constexpr std::uint8_t kLootItemSmokeGrenade =
  kLootItemGrenade + 1;
// The mine: placed on a face from the same tool, a watcher for
// the walkers or a ten-second wick.
constexpr std::uint8_t kLootItemMine =
  kLootItemSmokeGrenade + 1;
// The C4: thrown from the same tool to wait where it lands, the
// remote's press the whole fuse it ever has.
constexpr std::uint8_t kLootItemC4 =
  kLootItemMine + 1;
// The RPG's rockets, the armory launcher's own rounds: the
// clip loads one a shot from the stacks.
constexpr std::uint8_t kLootItemRocketAmmo =
  kLootItemC4 + 1;
static_assert(kLootItemRocketAmmo == training::armory::kRocketAmmoItemId,
              "client and armory rocket ammo ids must stay identical");
// The silencer: dragged onto a compatible armory gun to mount
// it, and it stays on that gun once mounted.
constexpr std::uint8_t kLootItemSilencer =
  kLootItemRocketAmmo + 1;
// Scraps feed the counter directly when taken; they never occupy a case.
constexpr std::uint8_t kLootItemScraps =
  kLootItemSilencer + 1;
// Only scrap stacks use a 32-bit count on the wire; other items keep one byte.
constexpr std::uint32_t kLootItemScrapStackMax = 1000000;
// The last id the table knows: every client array indexed by id is sized
// past it.
constexpr std::uint8_t kLootItemIdMax = kLootItemScraps;

/** One item lying in a box or a pocket, and the stack it sits in:
 * hand items count one, stackable goods count their own number.
 * The wire carries the same pair; Protocol.h defines the ids and
 * the stack limits on the server side. */
struct LootStack {
	std::uint8_t item = 0;
	std::uint32_t count = 1;
	/** Instance flag: this gun has a silencer fitted. */
	bool silenced = false;
	/** Cosmetic charm: 0 keeps the skin's model, 1-6 select Armory/Charms. */
	std::uint8_t charm = 0;
};

/** Item categories for the drawing, mirroring Protocol.h's
 *  predicates: the weapon shelf, the worn gun, the pocket cases. */
/** An armory weapon: the loot mode's own gun, drawn at the
 *  tiers its table entry allows. */
inline bool LootIsArmory(std::uint8_t item) {
	return item >= kLootItemArmoryBase &&
	       item < kLootItemArmoryBase + kLootItemTierMax *
	              static_cast<std::uint8_t>(training::armory::kWeaponCount);
}
/** The armory weapon's index in the table. */
inline std::uint8_t LootArmoryIndex(std::uint8_t item) {
	return (item - kLootItemArmoryBase) / kLootItemTierMax;
}
inline bool LootIsGun(std::uint8_t item) {
	return (item >= kLootItemGunBase &&
	        item < kLootItemGunBase + 3 * kLootItemTierMax) ||
	       LootIsArmory(item);
}
inline bool LootIsBackpack(std::uint8_t item) {
	return item >= kLootItemBackpackBase &&
	       item < kLootItemBackpackBase + kLootItemTierMax;
}
/** Armor, one id per tier: the vest covers the body's zones, the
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
/** The gun's kind - rifle, SMG, shotgun - the order the
 *  ChangeWeapon packet carries them in. An armory weapon
 *  fights as the class its entry names. */
inline std::uint8_t LootGunKind(std::uint8_t item) {
	if (LootIsArmory(item))
		return static_cast<std::uint8_t>(
		  training::armory::Kind(LootArmoryIndex(item)));
	return (item - kLootItemGunBase) / kLootItemTierMax;
}
/** The tier an item has: its own rung for a gun, backpack or armor,
 *  tier 1 for every plain thing. An armory gun's tier is its
 *  table row, not a rung on the classes' ladders. */
inline std::uint8_t LootItemTier(std::uint8_t item) {
	if (LootIsArmory(item))
		return (item - kLootItemArmoryBase) % kLootItemTierMax + 1;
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
// The highest tier currently offered for this weapon. Armory rows can
// be non-contiguous in the TOML, so the next target is the next drawn
// row rather than an unconditional numeric tier + 1.
inline std::uint8_t LootGunMaxTier(std::uint8_t item) {
	if (!LootIsGun(item)) return 0;
	if (!LootIsArmory(item)) return kLootItemTierMax;
	std::uint8_t highest = 0;
	for (std::uint8_t tier = 1; tier <= kLootItemTierMax; ++tier)
		if (training::armory::DrawnAt(LootArmoryIndex(item), tier))
			highest = tier;
	return highest;
}
inline std::uint8_t LootNextGunItem(std::uint8_t item) {
	if (!LootIsGun(item)) return 0;
	const std::uint8_t current = LootItemTier(item);
	for (std::uint8_t tier = current + 1; tier <= kLootItemTierMax; ++tier) {
		if (LootIsArmory(item)) {
			const std::uint8_t index = LootArmoryIndex(item);
			if (training::armory::DrawnAt(index, tier))
				return kLootItemArmoryBase + index * kLootItemTierMax +
				       tier - 1;
		} else {
			return item - current + tier;
		}
	}
	return 0;
}
// The next tier of a carried backpack or worn vest/helmet, or zero at tier 5.
inline std::uint8_t LootNextEquipmentItem(std::uint8_t item) {
	if (!LootIsBackpack(item) && !LootIsArmor(item)) return 0;
	const std::uint8_t current = LootItemTier(item);
	if (current == 0 || current >= kLootItemTierMax) return 0;
	return static_cast<std::uint8_t>(item + 1);
}
inline bool LootIsWeaponShelf(std::uint8_t item) {
	return item == kLootItemSpade || LootIsGun(item) ||
	       LootIsBackpack(item);
}
inline bool LootIsEquipment(std::uint8_t item) {
	return item == kLootItemBandage || item == kLootItemMedkit ||
	       item == kLootItemLightAmmo || item == kLootItemHeavyAmmo ||
	       item == kLootItemShotgunAmmo || item == kLootItemGrenade ||
	       item == kLootItemSmokeGrenade || item == kLootItemMine ||
	       item == kLootItemC4 || item == kLootItemRocketAmmo ||
	       item == kLootItemSilencer ||
	       LootIsArmor(item);
}
/** Pocket stack limits, mirrored from proto::loot_stack_max. */
inline std::uint32_t LootStackMax(std::uint8_t item) {
	if (item == kLootItemScraps) return kLootItemScrapStackMax;
	if (item == kLootItemLightAmmo) return 128;
	if (item == kLootItemHeavyAmmo) return 60;
	if (item == kLootItemShotgunAmmo) return 36;
	if (item == kLootItemBandage) return 4;
	if (item == kLootItemRocketAmmo) return 3;
	if (item == kLootItemGrenade || item == kLootItemSmokeGrenade ||
	    item == kLootItemMine || item == kLootItemC4)
		return 3;
	return 1;
}
/** Units produced by one direct craft. Ordinary container ammo stacks
 *  contain 32 light, 15 heavy and 9 shells; bandages are crafted in pairs.
 *  Other direct crafts still produce one item. */
inline std::uint32_t LootCraftAmount(std::uint8_t item) {
	if (item == kLootItemLightAmmo) return 32;
	if (item == kLootItemHeavyAmmo) return 15;
	if (item == kLootItemShotgunAmmo) return 9;
	if (item == kLootItemBandage) return 2;
	return 1;
}
/** The ammo item a gun feeds on: light ammo the SMG, shells the
 *  shotgun, heavy ammo the rifle, the armory entry's own for an
 *  armory weapon. */
inline std::uint8_t LootGunAmmo(std::uint8_t item) {
	if (LootIsArmory(item))
		return static_cast<std::uint8_t>(
		  training::armory::Ammo(LootArmoryIndex(item)));
	switch (LootGunKind(item)) {
	case 1: return kLootItemLightAmmo;
	case 2: return kLootItemShotgunAmmo;
	default: return kLootItemHeavyAmmo;
	}
}
/** One line about what the item is, the loot tooltip's first
 *  line. Hardcoded English, as the names are. */
inline std::string LootItemDescribe(std::uint8_t item) {
	if (LootIsArmory(item))
		return training::armory::kWeapons[LootArmoryIndex(item)].desc;
	if (LootIsGun(item)) {
		static const char* const kGunDesc[3] = {
		  "The standard-issue rifle.", "The standard SMG.",
		  "The standard shotgun."};
		return kGunDesc[LootGunKind(item)];
	}
	switch (item) {
	case kLootItemSpade: return "Digs blocks and clubs at close range.";
	case kLootItemBandage: return "Restores a little health.";
	case kLootItemMedkit: return "Restores health.";
	case kLootItemLightAmmo: return "Feeds the SMG.";
	case kLootItemHeavyAmmo: return "Feeds the rifle.";
	case kLootItemShotgunAmmo: return "Feeds the shotgun.";
	case kLootItemGrenade: return "Thrown: a blast on the fuse.";
	case kLootItemSmokeGrenade: return "Thrown: a cloud, no blast.";
	case kLootItemMine:
		return "Placed: a watcher, or a 10s wick.";
	case kLootItemC4:
		return "Thrown to wait; the remote's press.";
	case kLootItemRocketAmmo: return "Feeds the RPG7.";
	case kLootItemSilencer: return "Mounts on a compatible armory gun.";
	case kLootItemScraps: return "Crafting currency. Take to add to your scraps.";
	default: break;
	}
	if (LootIsBackpack(item))
		return "Carries gun slots and item cases.";
	if (LootIsVest(item))
		return "Worn armor: absorbs body hits.";
	if (LootIsHelmet(item))
		return "Worn armor: absorbs head hits.";
	return {};
}

/** The weapon's display name without its tier. Armory names come from
 * the live TOML row; the technical section key stays unchanged. */
inline std::string LootGunBaseName(std::uint8_t item) {
	if (LootIsArmory(item))
		return training::armory::Name(LootArmoryIndex(item));
	if (LootIsGun(item)) {
		static const char* const kGunNames[3] = {"Rifle", "SMG",
		                                        "Shotgun"};
		return kGunNames[LootGunKind(item)];
	}
	return {};
}
inline std::string LootGunTierName(std::uint8_t item) {
	const std::uint8_t tier = LootItemTier(item);
	const std::uint8_t highest = LootGunMaxTier(item);
	std::string name = LootGunBaseName(item) + "  -  Tier " +
	                   std::to_string(tier);
	if (highest != 0 && tier >= highest) name += " (max)";
	return name;
}
inline std::string LootGunUpgradeName(std::uint8_t source,
                                      std::uint8_t target) {
	const std::uint8_t tier = LootItemTier(target);
	const std::uint8_t highest = LootGunMaxTier(target);
	std::string name = LootGunBaseName(source) +
	                   "  -  Upgrade to Tier " + std::to_string(tier);
	if (highest != 0 && tier >= highest) name += " (max)";
	return name;
}
inline std::string LootEquipmentUpgradeName(std::uint8_t source,
                                             std::uint8_t target) {
	const std::string base = LootIsBackpack(source)
	                           ? "Backpack"
	                           : (LootIsHelmet(source) ? "Combat Helmet"
	                                                   : "Combat Vest");
	return base + "  -  Upgrade to Tier " +
	       std::to_string(LootItemTier(target));
}

/** The item's name, empty when the id is not one the client knows.
 * A gun carries its tier in its name, as the tile colour does too.
 * Hardcoded English like the pie menu's built-in rings: the loot
 * names are the mode's own, not the pak's. */
inline std::string LootItemName(std::uint8_t item) {
	switch (item) {
	case kLootItemSpade: return "Spade";
	case kLootItemBandage: return "Bandages";
	case kLootItemMedkit: return "Medkit";
	case kLootItemLightAmmo: return "Light ammo";
	case kLootItemHeavyAmmo: return "Heavy ammo";
	case kLootItemShotgunAmmo: return "Shotgun shells";
	case kLootItemGrenade: return "Frag grenades";
	case kLootItemSmokeGrenade: return "Smoke grenades";
	case kLootItemMine: return "Mines";
	case kLootItemC4: return "C4";
	case kLootItemRocketAmmo: return "RPG rockets";
	case kLootItemSilencer: return "Silencer";
	case kLootItemScraps: return "Scraps";
	default: break;
	}
	if (LootIsGun(item))
		return LootGunTierName(item);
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
 *  stand-in cube instead: the guns use their own skins, the goods
 *  their own files (the medkit box, the ammo models - which point
 *  nose down in their files), everything else the dev block, a
 *  black cube the tint lights. */
inline const char* LootItemModel(std::uint8_t item) {
	switch (item) {
	case kLootItemMedkit: return "Models/Items/Medkit.kv6";
	case kLootItemLightAmmo: return "Models/Items/LightAmmo.kv6";
	case kLootItemHeavyAmmo: return "Models/Items/HeavyAmmo.kv6";
	case kLootItemShotgunAmmo: return "Models/Items/Shells.kv6";
	case kLootItemGrenade:
		return "Models/Items/Grenade.kv6";
	case kLootItemSmokeGrenade:
		return "Models/Items/SmokeGrenade.kv6";
	case kLootItemMine:
		return "Models/Items/Mine.kv6";
	case kLootItemC4:
		return "Models/Items/C4.kv6";
	case kLootItemRocketAmmo:
		return "Models/Items/Rocket.kv6";
	case kLootItemScraps:
		return "Models/Items/Scraps.kv6";
	default: break;
	}
	if (LootIsArmory(item))
		return training::armory::kWeapons[LootArmoryIndex(item)]
		  .preview;
	if (!LootIsGun(item))
		return nullptr;
	switch (LootGunKind(item)) {
	case 0: return "Models/Weapons/Rifle/Weapon.kv6";
	case 1: return "Models/Weapons/SMG/Weapon.kv6";
	default: return "Models/Weapons/Shotgun/Weapon.kv6";
	}
}

/** The pose the icon draws the model at: most guns and goods stand as
 *  drawn. The USAS-12 and RPG-7 KV6 files point their nose toward -Y,
 *  while their view skins turn them 180 degrees around Z; the icon
 *  applies that same turn so the nose points to the tile's upper-right.
 *  The ammo models point nose down in their files, so the icon turns
 *  that nose to the same corner and the row the file laid on its y
 *  exactly across it. The same view the preview takes at the loot
 *  window's yaw and tilt (VoxelModelPreview.cpp), kept in step by hand. */
inline Matrix4 LootItemModelPose(std::uint8_t item) {
	if (LootIsArmory(item)) {
		const std::string name =
		  training::armory::kWeapons[LootArmoryIndex(item)].name;
		if (name == "USAS12" || name == "RPG7")
			return Matrix4::Rotate(MakeVector3(0.0F, 0.0F, 1.0F),
			                       3.14159265358979323846F);
	}
	if (item != kLootItemLightAmmo && item != kLootItemHeavyAmmo &&
	    item != kLootItemShotgunAmmo)
		return Matrix4::Identity();
	// The screen axes at the icon's view.
	constexpr float kYaw = 0.8F, kTilt = 0.16F;
	const float sn = std::sin(kYaw), cs = std::cos(kYaw);
	const float st = std::sin(kTilt), ct = std::cos(kTilt);
	const Vector3 right = MakeVector3(cs, sn, 0);
	const Vector3 down = MakeVector3(sn * st, -cs * st, ct);
	// The nose direction: the upper-right diagonal, lying in the
	// screen plane.
	const Vector3 nose = (right - down) * 0.70710678F;
	const Vector3 across = (right + down) * 0.70710678F;
	// The rotation itself, given by its target axes: the file's z
	// axis (the model's nose) maps to the upper right, the row
	// to the across axis, and the third is the cross of the two -
	// a rotation, never a mirror.
	const Vector3 colX = Vector3::Cross(across, nose);
	const Vector3 colY = across;
	const Vector3 colZ = nose;
	return Matrix4(colX.x, colX.y, colX.z, 0.0F, colY.x, colY.y,
	               colY.z, 0.0F, colZ.x, colZ.y, colZ.z, 0.0F, 0.0F,
	               0.0F, 0.0F, 1.0F);
}

/** The stand-in cube's tint, false when the item draws a model:
 *  white bandages, green medkit, yellow light ammo, red heavy
 *  ammo, blue backpacks, steel spade, olive vests, olive
 *  frags, gunmetal helmets. */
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
	case kLootItemGrenade:
		tint = MakeVector3(0.32F, 0.4F, 0.18F);
		return true;
	case kLootItemMine:
		tint = MakeVector3(0.5F, 0.12F, 0.08F);
		return true;
	case kLootItemC4:
		tint = MakeVector3(0.35F, 0.32F, 0.2F);
		return true;
	case kLootItemSilencer:
		tint = MakeVector3(0.32F, 0.33F, 0.36F);
		return true;
	case kLootItemRocketAmmo:
		tint = MakeVector3(0.42F, 0.45F, 0.32F);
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

/** The colour a tier paints its tile: grey for tier 1, green 2,
 *  blue 3, purple 4, gold 5. */
inline Vector4 LootTierColor(std::uint8_t tier) {
	switch (tier) {
	case 2: return MakeVector4(0.16F, 0.42F, 0.20F, 0.85F);
	case 3: return MakeVector4(0.15F, 0.35F, 0.62F, 0.85F);
	case 4: return MakeVector4(0.42F, 0.22F, 0.62F, 0.85F);
	case 5: return MakeVector4(0.72F, 0.53F, 0.12F, 0.85F);
	default: return MakeVector4(0.30F, 0.30F, 0.30F, 0.85F);
	}
}

/** The weapon slots and item cases a backpack tier carries: one
 *  gun for tiers 1-2, two for 3-4, three for 5; cases, twice the
 *  tier. */
inline std::uint8_t LootWeaponSlots(std::uint8_t tier) {
	return (tier + 1) / 2;
}
inline std::uint8_t LootItemSlots(std::uint8_t tier) {
	return tier * 2;
}

/** Server-owned economy values for one item. A zero craft cost hides the
 * item from the crafting list; a zero recycle value disables its recycling. */
struct ScrapItemState {
	std::uint32_t craft = 0;
	std::uint32_t recycle = 0;
};

struct LootState {
	/** This player's scraps and the economy table, sent by the server. */
	std::uint32_t scraps = 0;
	std::array<ScrapItemState, 256> scrapItems{};

	/** The server's current timed action. The client draws this state but
	 *  never applies the effect, pays the cost or decides the completion. */
	bool actionActive = false;
	std::uint32_t actionSerial = 0;
	std::uint8_t actionKind = 0; // 1 craft, 2 upgrade, 3 heal, 4 recycle, 5 scrap all
	std::uint8_t actionItem = 0;
	float actionDuration = 0.0F;

	/** What every box holds, by the box's index in the standing set.
	 * A box the packet does not name holds nothing. */
	std::vector<std::vector<LootStack>> held;
	bool contentsReceived = false;
	/** The mark of the standing set's own word, sub 0: the
	 * whole set comes again every five seconds, and a word
	 * that comes again the same keeps its boxes standing -
	 * none is rebuilt that never moved. A word the world
	 * could not take yet is a word missed: the next one
	 * stands in for it, so only a taken word leaves its
	 * mark. */
	std::uint64_t containers_word = 0;
	bool containers_stood = false;
	/** Identical standing words skipped since the last one taken. */
	std::uint32_t words_skipped = 0;

	/** This player's pockets, as the server last sent them. */
	std::vector<LootStack> pockets;
	/** The backpack tier: the weapon slots and cases the pockets
	 * carry. */
	std::uint8_t tier = 1;
	/** The armor the body wears: one helmet and one vest, no copy
	 * kept spare, the count the durability the copy still stands.
	 * A zero item means the body wears none. */
	LootStack helmet;
	LootStack vest;
	/** The looted spade the hands wear: the spade tool's gate. No
	 * pocket keeps one, so the flag rides the packet alone. */
	bool spadeWorn = false;
	bool received = false;

	/** Whether the pockets hold the item. */
	bool has(std::uint8_t item) const {
		for (const LootStack& held : pockets)
			if (held.item == item)
				return true;
		return false;
	}

	/** Whether a looted gun is worn: the weapon tool's gate. */
	bool hasWeapon() const {
		for (const LootStack& held : pockets)
			if (LootIsGun(held.item))
				return true;
		return false;
	}

	/** The stacks' whole count of one item, the reserve a
	 *  stackable good carries: the grenade tool's pouch. */
	std::uint8_t stackCount(std::uint8_t item) const {
		int sum = 0;
		for (const LootStack& held : pockets)
			if (held.item == item)
				sum += static_cast<int>(held.count);
		return static_cast<std::uint8_t>(sum > 255 ? 255 : sum);
	}
};

} // namespace client
} // namespace spades
