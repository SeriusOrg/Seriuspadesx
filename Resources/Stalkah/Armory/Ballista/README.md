# Ballista

The Ballista mod pak, mounted as `Armory/Ballista/` in the game's
file space: the files keep the pak's own tree (Models/, Sounds/,
...), as everywhere else in Resources/Stalkah.

The weapon's numbers live in Sources/Training/Armory.h: the name,
the description the loot tooltip shows, the pak prefix the skins
load through, the model the loot tile draws, the tiers the
shelves draw it at, and its stats per tier (the Ballista is drawn
at tiers 4 and 5).

The view skin is the store's Ballista (the dress tier the table
names): the pak only needs to carry the model and sound files the
skin asks for, at the paths the stock pak laid out - for the
Ballista, Models/Weapons/Rifle/ under this folder, with
WeaponNoMagazine.kv6 as the tile's own picture. Every file the
pak does not ship falls back to the stock one. The third-person
model stays the stock rifle's, as with the store's dresses.
