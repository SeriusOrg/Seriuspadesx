#pragma once
// The armory: the loot mode's own weapons, one entry a mod pak
// under Resources/Stalkah/Armory. Header-only and dependency
// free, like the tiers table it builds on, so the server, the
// client and the tests all read the same table - the numbers a
// shelf hands out are the numbers the tooltip shows.
//
// Each entry is a weapon of its own in the loot: the shelves
// draw it at the tiers its tier_drawn row allows, and its ids
// are Protocol.h's armory run, five ids an entry, one a tier.
// The stats and the tiers a weapon draws are adjusted by hand
// here, and nothing else needs a rebuild to follow. The numbers
// also answer to a [armory.<name>] section of the mode's own
// words (stalkah.toml), which writes over them when the game
// starts; a tier or a weapon the file never touches keeps the
// table's numbers as they are.
//
// The skin a gun wears loads through the pak prefix in dress:
// the files rest in Resources/Stalkah/Armory/<name>, the paks
// mount them as Armory/<name>/, and the dress scripts fall back
// on the stock files for every piece the pak does not ship. The
// view and third-person skins are the pak's own scripts, picked
// by the tier a worn gun hands out - ten plus its row here -
// while a teammate's gun, dressed in nothing, keeps the stock
// class's.

#include "WeaponTiers.h"

#include <string>

namespace training {
namespace armory {

    // One armory weapon. The GunSpec rows carry the stats the
    // tiers table's do, sound radius included: the row at index
    // tier-1 is the tier's own, and a tier never drawn still
    // needs its row (an id exists for it, only no shelf puts it
    // out), so fill every one of the five.
    struct Weapon {
        const char* name;       // the name the interface shows
        const char* desc;       // the loot tooltip's one line
        const char* dress;      // the pak prefix the skins load through
        const char* preview;  // the tile's own model, a path the paks carry
        int dress_tier;         // spare: unused now, kept for a future shelf
        int kind;   // the stock class it fights as: 0 rifle, 1 SMG, 2 shotgun
        int ammo;   // the ammo item id it feeds on (Protocol.h's ids)
        float zoom;  // the aim-down-sight delta, 0 the stock class's own
        bool tier_drawn[5];  // the loot tiers a shelf may draw it at
        tiers::GunSpec tiers[5];  // the tier's stats, index tier-1
        // A rocket launcher's own mark: the shot flies as the
        // tower defense's rocket does - the grenade tool's own
        // word below zero on the wire - and no bullet of its
        // own ever lands.
        bool rocket = false;
        // Minimum seconds between visible casing ejections. Zero keeps the
        // stock class's behaviour; the USAS-12 uses the vanilla shotgun's
        // one-second cadence without changing its own firing delay.
        float eject_brass_interval = 0.0F;
    };

    // The item layout is fixed here as well as the weapon stats: the
    // server, the client and this table must never drift to different
    // ammo ids. Five ids per weapon, then frag/smoke/mine/C4/rocket.
    constexpr int kWeaponCount = 19;
    constexpr int kTierCount = 5;
    constexpr int kItemIdBase = 37;
    constexpr int kRocketAmmoItemId =
      kItemIdBase + kWeaponCount * kTierCount + 4;

    // How many weapons the table carries: the id run in
    // Protocol.h and the client's item tables are sized by it.
    constexpr Weapon kWeapons[] = {
        {   // The Ballista: the lever-action sniper. Heavy ammo,
            // a four-times sight and a shot that carries far:
            // the loudest gun the shelves hold, drawn at the
            // two top tiers only.
            "Ballista",
            "Lever-action sniper rifle.",
            "Armory/SEMI-Ballista-Twodayudie/",
            "Armory/SEMI-Ballista-Twodayudie/Models/Weapons/Rifle/WeaponNoMagazine.kv6",
            2,
            0,
            5,
            3.0F,
            {false, false, false, true, true},
            {
                // Tier 1-3 are never drawn; the rows keep the
                // table square and the ids valid.
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 10, 50, 2.5F, false, {115, 175, 75, 75}, 1.0F, 90.0F},
            },
        },
        {   // The Kar98k: bolt-action rifle. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "Kar98k",
            "Bolt-action rifle.",
            "Armory/SEMI-Kar98k-Nuceto/",
            "Armory/SEMI-Kar98k-Nuceto/Models/Weapons/Rifle/1.kv6",
            1,
            0,
            5,
            0.0F,
            {true, true, true, true, true},
            {
                {0.5F, 10, 50, 2.5F, false, {49, 100, 33, 33}, 1.0F, 80.0F},
                {0.5F, 11, 50, 2.5F, false, {54, 110, 36, 36}, 0.9F, 80.0F},
                {0.5F, 12, 50, 2.5F, false, {59, 120, 40, 40}, 0.8F, 80.0F},
                {0.5F, 13, 50, 2.5F, false, {64, 130, 43, 43}, 0.7F, 80.0F},
                {0.5F, 14, 50, 2.5F, false, {69, 140, 46, 46}, 0.6F, 80.0F},
            },
        },
        {   // The M14: semi-automatic rifle. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "M14",
            "Semi-automatic rifle.",
            "Armory/SEMI-M14-PTrooper/",
            "Armory/SEMI-M14-PTrooper/Models/Weapons/Rifle/Weapon.kv6",
            1,
            0,
            5,
            0.0F,
            {true, true, true, true, true},
            {
                {0.5F, 10, 50, 2.5F, false, {49, 100, 33, 33}, 1.0F, 80.0F},
                {0.5F, 11, 50, 2.5F, false, {54, 110, 36, 36}, 0.9F, 80.0F},
                {0.5F, 12, 50, 2.5F, false, {59, 120, 40, 40}, 0.8F, 80.0F},
                {0.5F, 13, 50, 2.5F, false, {64, 130, 43, 43}, 0.7F, 80.0F},
                {0.5F, 14, 50, 2.5F, false, {69, 140, 46, 46}, 0.6F, 80.0F},
            },
        },
        {   // The RPG7: the rocket launcher. The paths
            // point at the pak's own folder; the shelf draws it
            // at the top tier only - a rocket a shot, its burst
            // the tower defense's own.
            "RPG7",
            "Rocket launcher.",
            "Armory/SEMI-RPG7-KYROPEandSeriusSim/",
            "Armory/SEMI-RPG7-KYROPEandSeriusSim/Models/Weapons/Rifle/Weapon.kv6",
            1,
            0,
            kRocketAmmoItemId,  // proto::kLootRocketAmmo, the ids' own tail
            0.0F,
            {false, false, false, false, true},
            {
                // One rocket a clip, the pouch its stacks of
                // rockets; the rows below the top keep the table
                // square, only the fifth ever drawn.
                {1.0F, 1, 3, 3.0F, false, {100, 100, 100, 100}, 4.0F, 90.0F},
                {1.0F, 1, 3, 3.0F, false, {100, 100, 100, 100}, 4.0F, 90.0F},
                {1.0F, 1, 3, 3.0F, false, {100, 100, 100, 100}, 4.0F, 90.0F},
                {1.0F, 1, 3, 3.0F, false, {100, 100, 100, 100}, 4.0F, 90.0F},
                {1.0F, 1, 3, 3.0F, false, {100, 100, 100, 100}, 4.0F, 90.0F},
            },
            true,
        },
        {   // The Riflolver: revolving rifle. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "Riflolver",
            "Revolving rifle.",
            "Armory/SEMI-Riflolver-Twodayudie/",
            "Armory/SEMI-Riflolver-Twodayudie/Models/Weapons/Rifle/Weapon.kv6",
            1,
            0,
            5,
            0.0F,
            {true, true, true, true, true},
            {
                {0.5F, 10, 50, 2.5F, false, {49, 100, 33, 33}, 1.0F, 80.0F},
                {0.5F, 11, 50, 2.5F, false, {54, 110, 36, 36}, 0.9F, 80.0F},
                {0.5F, 12, 50, 2.5F, false, {59, 120, 40, 40}, 0.8F, 80.0F},
                {0.5F, 13, 50, 2.5F, false, {64, 130, 43, 43}, 0.7F, 80.0F},
                {0.5F, 14, 50, 2.5F, false, {69, 140, 46, 46}, 0.6F, 80.0F},
            },
        },
        {   // The SV99: bolt-action sniper rifle. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "SV99",
            "Bolt-action sniper rifle.",
            "Armory/SEMI-SV99ForestCamo-SeriusSim/",
            "Armory/SEMI-SV99ForestCamo-SeriusSim/Models/Weapons/Rifle/Weapon.kv6",
            1,
            0,
            5,
            0.0F,
            {true, true, true, true, true},
            {
                {0.5F, 10, 50, 2.5F, false, {49, 100, 33, 33}, 1.0F, 80.0F},
                {0.5F, 11, 50, 2.5F, false, {54, 110, 36, 36}, 0.9F, 80.0F},
                {0.5F, 12, 50, 2.5F, false, {59, 120, 40, 40}, 0.8F, 80.0F},
                {0.5F, 13, 50, 2.5F, false, {64, 130, 43, 43}, 0.7F, 80.0F},
                {0.5F, 14, 50, 2.5F, false, {69, 140, 46, 46}, 0.6F, 80.0F},
            },
        },
        {   // The USPStealth: a pistol that fights among the SMGs -
            // light rounds, the SMG's own folder and tree. The
            // tiers start from the class ladder's loot rungs.
            "USPStealth",
            "Semi-automatic pistol.",
            "Armory/SMG-USPStealth-Nuceto/",
            "Armory/SMG-USPStealth-Nuceto/Models/Weapons/SMG/Weapon.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The Remington870: pump-action shotgun. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "Remington870",
            "Pump-action shotgun.",
            "Armory/SHOTGUN-Remington870MSC-PTrooper/",
            "Armory/SHOTGUN-Remington870MSC-PTrooper/Models/Weapons/Shotgun/WeaponNoPump.kv6",
            1,
            2,
            26,
            0.0F,
            {true, true, true, true, true},
            {
                {1.0F, 6, 48, 0.5F, true, {27, 37, 16, 16}, 1.0F, 32.0F},
                {1.0F, 7, 48, 0.5F, true, {30, 41, 18, 18}, 0.9F, 32.0F},
                {1.0F, 7, 48, 0.5F, true, {32, 44, 19, 19}, 0.8F, 32.0F},
                {1.0F, 8, 48, 0.5F, true, {35, 48, 21, 21}, 0.7F, 32.0F},
                {1.0F, 8, 48, 0.5F, true, {38, 52, 22, 22}, 0.6F, 32.0F},
            },
        },
        {   // The SPAS12: combat shotgun. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "SPAS12",
            "Combat shotgun.",
            "Armory/SHOTGUN-SPAS12-/",
            "Armory/SHOTGUN-SPAS12-/Models/Weapons/Shotgun/Weapon.kv6",
            1,
            2,
            26,
            0.0F,
            {true, true, true, true, true},
            {
                {1.0F, 6, 48, 0.5F, true, {27, 37, 16, 16}, 1.0F, 32.0F},
                {1.0F, 7, 48, 0.5F, true, {30, 41, 18, 18}, 0.9F, 32.0F},
                {1.0F, 7, 48, 0.5F, true, {32, 44, 19, 19}, 0.8F, 32.0F},
                {1.0F, 8, 48, 0.5F, true, {35, 48, 21, 21}, 0.7F, 32.0F},
                {1.0F, 8, 48, 0.5F, true, {38, 52, 22, 22}, 0.6F, 32.0F},
            },
        },
        {   // The AK47: assault rifle. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "AK47",
            "Assault rifle.",
            "Armory/SMG-AK47-PTrooper/",
            "Armory/SMG-AK47-PTrooper/Models/Weapons/SMG/Weapon.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The AUG: bullpup rifle. Heavy ammo, with
            // the paths pointing at its SEMI pak's rifle folder.
            "AUG",
            "Bullpup assault rifle.",
            "Armory/SEMI-AUGWoodland-UnknownAndSeriusSim/",
            "Armory/SEMI-AUGWoodland-UnknownAndSeriusSim/Models/Weapons/Rifle/Weapon.kv6",
            1,
            0,
            5,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The BrenGun: machine gun. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "BrenGun",
            "Machine gun.",
            "Armory/SMG-BrenGun-Twodayudie/",
            "Armory/SMG-BrenGun-Twodayudie/Models/Weapons/SMG/Weapon.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The KRISSVector: submachine gun. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "KRISSVector",
            "Submachine gun.",
            "Armory/SMG-KRISSVector-Nuceto/",
            "Armory/SMG-KRISSVector-Nuceto/Models/Weapons/SMG/Weapon.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The M134Minigun: rotary minigun. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "M134Minigun",
            "Rotary minigun.",
            "Armory/SMG-M134Minigun-SeriusSim/",
            "Armory/SMG-M134Minigun-SeriusSim/Models/Weapons/SMG/Weapon.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The M4Magpul: carbine. The paths
            // point at the pak's own folder; the tiers start
            // from the class ladder's loot rungs.
            "M4Magpul",
            "Carbine.",
            "Armory/SMG-M4Magpul-PTrooper/",
            "Armory/SMG-M4Magpul-PTrooper/Models/Weapons/SMG/Weapon.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The MP5Stealth: integrated suppressor and DotSight by default.
            "MP5Stealth",
            "Submachine gun with integrated suppressor.",
            "Armory/SMG-MP5Stealth-Nuceto/",
            "Armory/SMG-MP5Stealth-Nuceto/Models/Weapons/SMG/WeaponFP.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The standard MP5: iron sights, tiers 1-3, no integrated suppressor.
            "MP5",
            "Compact submachine gun.",
            "Armory/SMG-MP5-Nuceto/",
            "Armory/SMG-MP5-Nuceto/Models/Weapons/SMG/WeaponFP.kv6",
            1,
            1,
            4,
            0.0F,
            {true, true, true, false, false},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The standard USP: no integrated suppressor; initially the Stealth tiers.
            "USP",
            "Semi-automatic pistol.",
            "Armory/SMG-USP-NucetoandSeriusSim/",
            "Armory/SMG-USP-NucetoandSeriusSim/Models/Weapons/SMG/Weapon.kv6",
            1,
            1,
            4,
            0.0F,
            {false, false, true, true, true},
            {
                {0.11F, 30, 120, 2.5F, false, {29, 75, 18, 18}, 1.0F, 36.0F},
                {0.11F, 33, 120, 2.5F, false, {32, 83, 20, 20}, 0.9F, 36.0F},
                {0.11F, 36, 120, 2.5F, false, {35, 90, 22, 22}, 0.8F, 36.0F},
                {0.11F, 39, 120, 2.5F, false, {38, 98, 23, 23}, 0.7F, 36.0F},
                {0.11F, 42, 120, 2.5F, false, {41, 105, 25, 25}, 0.6F, 36.0F},
            },
        },
        {   // The USAS-12: magazine-fed automatic shotgun. Appended so
            // every existing armory index and weapon item id is unchanged.
            // Provisional testing stats; stalkah.toml carries the live rows.
            "USAS12",
            "Full-auto combat shotgun.",
            "Armory/SHOTGUN-USAS12-KYROPEAndSeriusSim/",
            "Armory/SHOTGUN-USAS12-KYROPEAndSeriusSim/Models/Weapons/Shotgun/Weapon.kv6",
            1,
            2,
            26,
            0.0F,
            {true, true, true, true, true},
            {
                {0.24F, 10, 48, 2.8F, false, {24, 34, 14, 14}, 1.25F, 140.0F},
                {0.22F, 12, 48, 2.6F, false, {26, 37, 15, 15}, 1.15F, 145.0F},
                {0.20F, 14, 48, 2.4F, false, {28, 40, 16, 16}, 1.05F, 150.0F},
                {0.18F, 16, 48, 2.2F, false, {30, 43, 17, 17}, 0.95F, 155.0F},
                {0.16F, 18, 48, 2.0F, false, {32, 46, 18, 18}, 0.90F, 160.0F},
            },
            false,
            1.0F,
        },
    };

    static_assert(static_cast<int>(sizeof kWeapons / sizeof kWeapons[0]) ==
                    kWeaponCount,
                  "kWeaponCount must match the armory table; item ids depend on it");

    // The live rows: the table's own above are the defaults, and
    // the game writes over them at start-up with the words of a
    // [armory.<name>] section of the mode's own file (the client
    // reads stalkah.toml before any world opens, so the server
    // thread and every screen read the rows after it). A tier or
    // a weapon the file never touches keeps the table's numbers.
    inline tiers::GunSpec g_tier_rows[kWeaponCount][5] = {};
    inline bool g_tier_set[kWeaponCount][5] = {};
    inline float g_zoom_rows[kWeaponCount] = {};
    inline bool g_zoom_set[kWeaponCount] = {};
    inline int g_kind_rows[kWeaponCount] = {};
    inline bool g_kind_set[kWeaponCount] = {};
    inline int g_ammo_rows[kWeaponCount] = {};
    inline bool g_ammo_set[kWeaponCount] = {};
    // Display names are live too: the section key remains the stable
    // technical name used by loot_weights and scrap_items, while `name`
    // is the label the interface shows.
    inline std::string g_name_rows[kWeaponCount];
    inline bool g_name_set[kWeaponCount] = {};

    // The live draws: the table's own above are the defaults,
    // and a section that names the weapon's tiers writes its
    // whole row over them at start-up.
    inline bool g_drawn[kWeaponCount][5] = {};
    inline bool g_drawn_set[kWeaponCount] = {};

    // The tier's live row: the file's when a section touched the
    // tier, the table's own otherwise. The tier is the loot tier,
    // 1-5.
    inline const tiers::GunSpec& Spec(int weapon, int tier) {
        const int t = tier < 1 ? 1 : (tier > 5 ? 5 : tier);
        return g_tier_set[weapon][t - 1] ? g_tier_rows[weapon][t - 1]
                                         : kWeapons[weapon].tiers[t - 1];
    }

    // The live zoom: the file's when a section named it, the
    // table's own otherwise (0: the stock class's own).
    inline float Zoom(int weapon) {
        return g_zoom_set[weapon] ? g_zoom_rows[weapon]
                                  : kWeapons[weapon].zoom;
    }

    // The live class and ammo item, with the TOML word when present.
    inline int Kind(int weapon) {
        return g_kind_set[weapon] ? g_kind_rows[weapon]
                                  : kWeapons[weapon].kind;
    }

    inline int Ammo(int weapon) {
        // Rocket rounds have one protocol-wide id. A stale table value or
        // a TOML override must not make the reserve read another item.
        if (weapon >= 0 && weapon < kWeaponCount && kWeapons[weapon].rocket)
            return kRocketAmmoItemId;
        return g_ammo_set[weapon] ? g_ammo_rows[weapon]
                                  : kWeapons[weapon].ammo;
    }

    // The interface's live display name, with the table's own name as
    // the fallback. This does not replace the technical section key.
    inline const char* Name(int weapon) {
        if (weapon < 0 || weapon >= kWeaponCount) return "";
        return g_name_set[weapon] ? g_name_rows[weapon].c_str()
                                  : kWeapons[weapon].name;
    }

    // Whether a shelf may draw the weapon at the loot tier:
    // the file's when a section named its tiers, the table's
    // own otherwise.
    inline bool DrawnAt(int weapon, int tier) {
        if (weapon < 0 || weapon >= kWeaponCount)
            return false;
        const int t = tier < 1 ? 1 : (tier > 5 ? 5 : tier);
        return g_drawn_set[weapon]
                 ? g_drawn[weapon][t - 1]
                 : kWeapons[weapon].tier_drawn[t - 1];
    }

    // What the file's reader writes once a section's fields are
    // all in hand: a tier's whole row, and the zoom's own word.
    inline void SetTier(int weapon, int tier,
                        const tiers::GunSpec& row) {
        if (weapon < 0 || weapon >= kWeaponCount)
            return;
        const int t = tier < 1 ? 1 : (tier > 5 ? 5 : tier);
        g_tier_rows[weapon][t - 1] = row;
        g_tier_set[weapon][t - 1] = true;
    }

    inline void SetZoom(int weapon, float zoom) {
        if (weapon < 0 || weapon >= kWeaponCount)
            return;
        g_zoom_rows[weapon] = zoom;
        g_zoom_set[weapon] = true;
    }

    inline void SetKind(int weapon, int kind) {
        if (weapon < 0 || weapon >= kWeaponCount || kind < 0 || kind > 2)
            return;
        g_kind_rows[weapon] = kind;
        g_kind_set[weapon] = true;
    }

    inline void SetAmmo(int weapon, int ammo) {
        if (weapon < 0 || weapon >= kWeaponCount || ammo <= 0 || ammo > 255 ||
            kWeapons[weapon].rocket)
            return;
        g_ammo_rows[weapon] = ammo;
        g_ammo_set[weapon] = true;
    }

    inline void SetName(int weapon, const std::string& name) {
        if (weapon < 0 || weapon >= kWeaponCount || name.empty()) return;
        g_name_rows[weapon] = name;
        g_name_set[weapon] = true;
    }

    // The reader's word on where the weapon belongs: the
    // whole row of tiers a shelf may draw it at.
    inline void SetDrawn(int weapon, const bool drawn[5]) {
        if (weapon < 0 || weapon >= kWeaponCount)
            return;
        for (int t = 0; t < 5; ++t)
            g_drawn[weapon][t] = drawn[t];
        g_drawn_set[weapon] = true;
    }

    // A silencer's row for one weapon: whether the weapon takes
    // a mountable one, and how far a silenced shot carries. A
    // radius over 1 is blocks; 1 or less is the fraction of the
    // tier's own radius. The [armory.<name>] silencer line writes
    // over these; a weapon the file never names takes none.
    struct SilencerSpec {
        bool compatible;
        float radius;
    };
    inline SilencerSpec g_silencer_rows[kWeaponCount] = {};
    inline bool g_silencer_set[kWeaponCount] = {};

    inline SilencerSpec Silencer(int weapon) {
        if (weapon < 0 || weapon >= kWeaponCount)
            return {false, 0.0F};
        return g_silencer_set[weapon] ? g_silencer_rows[weapon]
                                      : SilencerSpec{false, 0.25F};
    }

    // The radius a silenced shot carries at one tier: the row's
    // own when it names blocks, the tier's standard radius times
    // the row's fraction otherwise.
    inline float SilencedRadius(int weapon, int tier) {
        const SilencerSpec s = Silencer(weapon);
        if (s.radius > 1.0F)
            return s.radius;
        return Spec(weapon, tier).sound_radius * s.radius;
    }

    inline void SetSilencer(int weapon, bool compatible, float radius) {
        if (weapon < 0 || weapon >= kWeaponCount)
            return;
        g_silencer_rows[weapon] = {compatible, radius};
        g_silencer_set[weapon] = true;
    }

    // Reads the [armory.<name>] sections of stalkah.toml into
    // the rows above, once a run wherever first asked for: the
    // host asks before its world stands, so the shelves keep
    // the file's word on the tiers.
    void LoadTuning();

} // namespace armory
} // namespace training
