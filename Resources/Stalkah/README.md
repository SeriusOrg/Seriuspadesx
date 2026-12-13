# Stalkah assets

Everything the Stalkah mode ships lives in this folder, mirroring the
tree the game mounts (Models/, Sounds/, ...). The build packs it into
pak008-Stalkah.pak; paths inside the pak keep their mirror-tree shape,
without a Stalkah prefix, so the code asks for
Models/MapObjects/Containers/WoodenCrate.kv6 while the file rests at
Stalkah/Models/MapObjects/Containers/WoodenCrate.kv6 here.
