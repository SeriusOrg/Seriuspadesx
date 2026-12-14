# Item models

The loot's plain goods take their shapes here, the ones the pockets'
tiles draw instead of their stand-in cubes: the medkit's box, the
bandages' roll, the ammo's cases. The game asks for a shape by its
mirror-tree path, Models/Items/<Name>.kv6 (see the folder's README
above), and the client falls back to the tinted cube when a file is
missing - the folder may fill in any order.
