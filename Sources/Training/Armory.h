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
// view skin is the store dress tier's own (the Ballista wears
// the store's Ballista skin), so a weapon reuses the carved view
// model of its dress tier; the third-person model stays the
// stock class's, as with the store's dresses.

#include "WeaponTiers.h"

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
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 8, 50, 2.5F, false, {100, 150, 65, 65}, 1.0F, 90.0F},
                {1.3333F, 10, 50, 2.5F, false, {115, 175, 75, 75}, 1.0F, 90.0F},
            }},
        },
    };

    constexpr int kWeaponCount =
      static_cast<int>(sizeof kWeapons / sizeof kWeapons[0]);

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

} // namespace armory
} // namespace training
