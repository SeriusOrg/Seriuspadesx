# Stalkah assets

Everything the Stalkah mode ships lives in this folder, mirroring the
tree the game mounts (Models/, Sounds/, ...). The build packs it into
pak008-Stalkah.pak; paths inside the pak keep their mirror-tree shape,
without a Stalkah prefix, so the code asks for
Models/MapObjects/Containers/WoodenCrate.kv6 while the file rests at
Stalkah/Models/MapObjects/Containers/WoodenCrate.kv6 here.

Armory/ holds the weapon mods the loot mode ships: one folder a mod,
mounted as Armory/<mod>/, the pak's own tree kept as it is. The
numbers and the tiers each weapon fights with live in
Sources/Training/Armory.h; a [armory.<name>] section of stalkah.toml
writes over them at start-up, so a new run reads the new numbers in
without a rebuild.
