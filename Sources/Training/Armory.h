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
// here, and nothing else needs a rebuild to follow.
//
// The skin a gun wears loads through the pak prefix in dress:
// the files rest in Resources/Stalkah/Armory/<name>, the paks
// mount them as Armory/<name>/, and the dress scripts fall back
// on the stock files for every piece the pak does not ship. The
// view skin is the store dress tier's own (the Ballista wears
// the store's Ballista skin), so a weapon reuses the carved view
// model of its dress tier; the third-person model stays the
// stock class's, as with the store's dresses.

#include <Training/WeaponTiers.h>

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
        int dress_tier;         // the store dress tier whose view skin it wears
        int kind;   // the stock class it fights as: 0 rifle, 1 SMG, 2 shotgun
        int ammo;   // the ammo item id it feeds on (Protocol.h's ids)
        float zoom;  // the full aim-down-sight scale, 0 the stock class's own
        bool tier_drawn[5];  // the loot tiers a shelf may draw it at
        tiers::GunSpec tiers[5];  // the tier's stats, index tier-1
    };

    // How many weapons the table carries: the id run in
    // Protocol.h and the client's item tables are sized by it.
    constexpr Weapon kWeapons[] = {
        {   // The Ballista: the lever-action sniper. Heavy ammo,
            // a four-times sight and a shot that carries far:
            // the loudest gun the shelves hold, drawn at the
            // two top tiers only.
            "Ballista",
            "Lever-action sniper rifle.",
            "Armory/Ballista/",
            "Armory/Ballista/Models/Weapons/Rifle/WeaponNoMagazine.kv6",
            2,
            0,
            5,
            4.0F,
            {false, false, false, true, true},
            {{
                // Tier 1-3 are never drawn; the rows keep the
                // table square and the ids valid.
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 90.0F},
                {1.3333F, 10, 50, 2.5F, false, {115, 175, 75, 75}, 90.0F},
            }},
        },
    };

    constexpr int kWeaponCount =
      static_cast<int>(sizeof kWeapons / sizeof kWeapons[0]);

} // namespace armory
} // namespace training
