#pragma once
#include <cstdint>
#include <vector>
#include <string>

#include "Armory.h"

struct Vec3;

namespace proto {

constexpr uint8_t PROTOCOL_VERSION = 3; // AoS 0.75
constexpr size_t NAME_LEN = 16;

// Reserved player id. Ids are one byte and this one is never a real
// player, which is what makes the server's get_anon_pid() work. It is
// never something to send; code that finds it in self_id_ has got ahead
// of the StateData that hands the id out.
constexpr uint8_t kInvalidPlayerId = 255;

enum class PacketId : uint8_t {
    PositionData      = 0,
    OrientationData   = 1,
    WorldUpdate       = 2,
    InputData         = 3,
    WeaponInput       = 4,
    SetHP             = 5, // server -> client
    HitPacket         = 5, // client -> server
    GrenadePacket     = 6,
    SetTool           = 7,
    SetColor          = 8,
    ExistingPlayer    = 9,
    ShortPlayerData   = 10,
    MoveObject        = 11,
    CreatePlayer      = 12,
    BlockAction       = 13,
    BlockLine         = 14,
    StateData         = 15,
    KillAction        = 16,
    ChatMessage       = 17,
    MapStart          = 18,
    MapChunk          = 19,
    PlayerLeft        = 20,
    TerritoryCapture  = 21,
    ProgressBar       = 22,
    IntelCapture      = 23,
    IntelPickup       = 24,
    IntelDrop         = 25,
    Restock           = 26,
    FogColor          = 27,
    WeaponReload      = 28,
    ChangeTeam        = 29,
    ChangeWeapon      = 30,
    MapCached         = 31, // 0.76
    VersionHandshakeInit = 31,
    VersionHandshakeResponse = 32,
    VersionGet        = 33,
    VersionResponse   = 34,
    // ZeroSpades addition: the crush kick the boss sends a hit player -
    // one packet, to the client that owns the player, because the
    // player position is that client's authority and a server-side
    // position change never reaches it.
    CrushKick         = 40,
    // The C4's remote: one packet the pressing client sends, and
    // one broadcast back - the owner's id, so every eye blows
    // the same charges.
    C4Blast           = 41,
    // The shot mine: one packet the shooting client sends with
    // the plate's place, and one broadcast back with the same -
    // the host pays the burst, the word trips the plate on every
    // eye.
    MineShot          = 42,
    ExtensionInfo     = 60,
    // An extension's packets are numbered 64 + its extension id, so the
    // Teamplay extension (48, below) owns 112. Only ever sent to a
    // connection that claimed the extension; see read_teamplay_ping().
    Teamplay          = 112,
    // Pie Menu (extension 0x31): the quick menu, served whole, server to
    // client. Only ever sent to a connection that claimed the extension.
    PieMenu           = 113,
    // Flashlight (extension 0x32): who has a lit lamp. See the section below.
    Flashlight        = 114,
    // Daytime and Weather (extension 0x33): the time of day, server to client.
    DaytimeWeather    = 115,
    // Player Outfit (extension 0x35): what a body is drawn from. Only ever
    // sent to a connection that claimed the extension.
    PlayerOutfit      = 117,
    // Smoke (extension 0x3F): a smoke the server puts in the world.
    // The horde path trail is drawn with it; see the section below.
    Smoke            = 127,
    Ztalkah          = 128,  // the loot mode's packet: the sub byte
                             // that follows says which sub packet it carries
};

// The three guns. The protocol calls this field the gun and the packets that
// carry it Weapon*, which is the protocol's own inconsistency, not ours - code
// here says gun for the thing and weapon only where it is naming a packet.
enum class Gun : uint8_t { Rifle = 0, SMG = 1, Shotgun = 2 };

// The tools, as SetTool carries them. The server puts the gun in a player's
// hands on every spawn, so that is what a round starts from. The fists are
// Ztalkah's own: a player spawns bare-handed, everything else is loot's to give.
enum class Tool : uint8_t { Spade = 0, Block = 1, Gun = 2, Grenade = 3, Fists = 4 };

// Where a HitPacket says it landed. Torso and head are what a gun reports;
// melee takes a different path through the server - no ammunition test, no
// aim ray, just a distance check.
enum class HitType : uint8_t { Torso = 0, Head = 1, Arms = 2, Legs = 3, Melee = 4 };

// Entity ids in MoveObject and in the CTF state block. In TC every object is a
// territory numbered from zero instead, which is why the two cannot share a
// table.
enum class Entity : uint8_t { BlueFlag = 0, GreenFlag = 1, BlueBase = 2, GreenBase = 3 };

// Teams. 255 is spectator; 2 is TC's neutral, which is not a team anyone is on.
// Block coordinates. Three signed 32-bit integers, which is how BlockAction
// and BlockLine carry a position - not the three floats a Vec3 is. Reading one
// as a Vec3 is the mistake this type exists to make impossible.
struct IVec3 {
    int x, y, z;
};

constexpr uint8_t kTeamBlue = 0;
constexpr uint8_t kTeamGreen = 1;
constexpr uint8_t kTeamNeutral = 2;
constexpr uint8_t kTeamSpectator = 255;

struct ByteWriter {
    std::vector<uint8_t> data;

    // Reserve room for most packets up front, rather than growing a byte at
    // a time.
    ByteWriter() { data.reserve(64); }

    void write_u8(uint8_t v);
    void write_i8(int8_t v);
    void write_u16(uint16_t v);
    void write_u32(uint32_t v);
    void write_i32(int32_t v);
    void write_f32(float v);
    // Three floats, which is how every position, orientation and velocity in
    // this protocol is carried.
    void write_vec(const struct Vec3& v);
    // Three signed i32s - a block position. See IVec3.
    void write_ivec(int x, int y, int z);
    void write_bytes(const uint8_t* buf, size_t len);
    void write_fixed_string(const std::string& s, size_t len);
    void write_cstring(const std::string& s);
};

struct ByteReader {
    const uint8_t* data;
    size_t size;
    size_t offset;

    ByteReader(const uint8_t* d, size_t s);
    bool can_read(size_t n) const;
    uint8_t read_u8();
    int8_t read_i8();
    uint16_t read_u16();
    uint32_t read_u32();
    int32_t read_i32();
    float read_f32();
    struct Vec3 read_vec();
    // Twelve bytes. Bounds-check with can_read() before calling: like every
    // other reader here it returns zeroes rather than reading past the end.
    IVec3 read_ivec();
    std::string read_fixed_string(size_t len);
    std::string read_cstring();
    const uint8_t* read_bytes(size_t len);
};

// The chat types, as pyspades/constants.py numbers them.
enum class ChatType : uint8_t {
    All = 0, Team = 1, System = 2, Big = 3, Info = 4, Warning = 5, Error = 6
};

// The protocol extensions, numbered as pyspades/constants.py numbers them.
// ExtensionInfo (60) is an exchange: the server offers its list once it has
// the client's VersionResponse, and the client answers with what it claims.
enum class Extension : uint8_t {
    // Pings between teammates, relayed by the server.
    Teamplay = 48,
    // The pie menu a server serves whole: its rings and their slices, sent
    // on the wire for the middle button wheel to open on.
    PieMenu = 0x31,
    // Lamps everybody sees.
    Flashlight = 0x32,
    // The time of day: a client that claimed it draws a night at midnight.
    DaytimeWeather = 0x33,
    // What a team is drawn as, aosprotocol's player-outfit extension.
    PlayerOutfit = 0x35,
    // A smoke the server puts in the world, in a colour, for a time.
    Smoke = 0x3F,
    // The Ztalkah mode's gate: a server playing that mode takes only
    // the clients that claim it.
    Ztalkah = 0x40,
    // Player ids past 31.
    PlayerLimit = 192,
    // Chat types sent as they are, for the centre-screen lines and banners.
    ChatType = 193,
    // The reason for a kick, as a CHAT_SYSTEM message before it.
    KickReason = 194,
};

// ExtensionInfo (60), from pyspades/contained.pyx, ProtocolExtensionInfo:
//
//     count(1) then count x ( id(1) version(1) )
//
// A count that overruns the packet is a short read, not a parse failure:
// whatever entries did arrive are kept.
struct ExtensionInfoMsg {
    struct Entry { uint8_t id = 0; uint8_t version = 0; };
    std::vector<Entry> entries;

    // The version offered for `id`, or 0 if it was not offered at all.
    uint8_t version_of(Extension e) const;
    bool offers(Extension e) const { return version_of(e) != 0; }
};
bool read_extension_info(ByteReader& br, ExtensionInfoMsg& out);

// Teamplay (extension 48, packet 112): a ping's reason is capped here.
constexpr size_t kTeamplayReasonMax = 64;

// --- Flashlight (extension 0x32, packet 114) ------------------------------
//
// `[114][sub][...]`:
//
//   0  Light        C->S->C  player(1) on(1). A client sends its own switch
//                            (the player byte is ignored and filled in by the
//                            server); the server relays every granted switch
//                            to everyone who claimed the extension, the
//                            switcher included - that echo is what lights it.
//   1  Light State  S->C     a bitset to the end of the packet, bit i of byte
//                            i/8 for player i: every lamp lit, for a newcomer.
//   2  Light Config S->C     player(1) reach(1) cone(1) rgb(3); 255 is the
//                            server's default for everyone. Not read here.
enum class FlashlightSub : uint8_t { Light = 0, LightState = 1, LightConfig = 2 };

struct FlashlightMsg {
    FlashlightSub sub = FlashlightSub::Light;
    uint8_t player = kInvalidPlayerId;   // Light
    bool on = false;                     // Light
    std::vector<uint8_t> state;          // LightState's bitset
    bool lit(uint8_t id) const {         // LightState: is player `id` lit?
        return id / 8u < state.size() && ((state[id / 8u] >> (id % 8u)) & 1u) != 0;
    }
};
// After the packet id. False for a short packet or a sub this does not read
// (Light Config, and anything a later version adds).
bool read_flashlight(ByteReader& br, FlashlightMsg& out);
// The whole packet, id included: switch `player`'s lamp.
void write_flashlight_light(ByteWriter& bw, uint8_t player, bool on);
// The whole packet, id included: Light State for the ids lit in `lit`.
void write_flashlight_state(ByteWriter& bw, const std::vector<bool>& lit);

// --- Daytime and Weather (extension 0x33, packet 115) ---------------------
//
// `[115][sub][...]`. Version 1 has one sub packet, Sky (0): time(u16 LE,
// minutes since midnight) reserved(u16) weather(u16). Any time but 0 is the day.
constexpr uint16_t kMidnight = 0;
constexpr uint16_t kNoon = 720;
// The whole packet, id included.
void write_daytime_sky(ByteWriter& bw, uint16_t time);

// --- Player Outfit (extension 0x35, packet 117) ----------------------------
//
// `[117][sub][...]`, from aosprotocol extensions/player-outfit.md. Version 1
// has the sub packets 0 Set Outfit (player(1) outfit(1)) and 1 Team Outfits
// ((team(1) outfit(1))* to the end of the packet; a team not listed wears 0).
// An outfit only shows at its player's next spawn, so a wave counts: every
// zombie it raises is its next spawn.
//
// The zombie outfits, aosprotocol #14's zombie theme: the plain Zombie,
// whose number it gives as 64. A client that claims the extension draws it
// from Models/Player/Custom as ZombieGrunt1 to 3 by player id, so a horde
// has three faces. The theme counts the variants up from there: the
// Spitter, the Leaper, the Caller (whose purple face the healer wears),
// the Breaker, and the Toppler, whose plain Zombie set dresses the tank
// until its own model exists.
constexpr uint8_t kOutfitZombie = 64;
constexpr uint8_t kOutfitSpitter = 65;
constexpr uint8_t kOutfitLeaper = 66;
constexpr uint8_t kOutfitCaller = 67;
constexpr uint8_t kOutfitBreaker = 68;
constexpr uint8_t kOutfitToppler = 69;
enum class OutfitSub : uint8_t { SetOutfit = 0, TeamOutfits = 1 };
// The whole packet, id included: one team's outfit.
void write_team_outfit(ByteWriter& bw, uint8_t team, uint8_t outfit);
// The whole packet, id included: the outfit of one player, worn at once.
void write_set_outfit(ByteWriter& bw, uint8_t player, uint8_t outfit);

// --- Smoke (extension 0x3F, packet 127) ------------------------------------
//
// `[127][sub][...]`, docs/extensions/smoke.md:
//
//   0  Smoke        S->C  id(1) style(1) x y z(4 each) radius(1) r g b
//                           opacity(1 each) duration(2) fade(1) flags(1)
//   1  Clear Smoke  S->C  id(1)   255: every smoke
//   2  Path         S->C  id(1) r g b(1 each) count(1) then count points:
//                     the first x/y/z as x(2) y(2) z(1), each later one as
//                     dx dy dz(1 each, a byte of delta)
//   3  Turrets      S->C  count(1) then count entries: id(1) level(1)
//                     x(2) y(2) z(1) locked(1) yaw(1) pitch(1). The whole
//                     set of placed sentry guns in one packet: the list
//                     replaces whatever was sent before it, and a gun no
//                     longer listed is a gun no longer there.
//   4  Turret Shot  S->C  id(1): this gun fired, the moment its damage
//                     lands, so the flash and the damage are one event
//
// A smoke the server puts in the world, in a colour, for a time: a wide
// cloud on the ground, a thin rising column, or a heavy vapour that pools
// at the floor and renews rather than climbs - the style the horde path
// trail is drawn with, so it reads as a bed of fog a block deep, not a
// plume over it. A smoke's id is the
// server's: sending a smoke on an id in use stops the old one, so a
// resent smoke replaces the old one in place, and a smoke the server
// simply stops sending burns out on its own. Style 0 grows as a cloud,
// style 1 rises as a column, style 2 gathers at the ground, style 4
// throws drops of the colour up off the origin to fall again; radius
// is in blocks, r g b opacity are bytes of 255ths, duration and fade
// are tenths of a second, and flags' bit 0 carries the hiss - a trail
// carries none, or it would be noise rather than a marker. Only ever
// sent to a connection that claimed the extension.
enum class SmokeSub : uint8_t {
    Smoke = 0, Clear = 1, Path = 2, Turret = 3, TurretShot = 4, Core = 5,
    Store = 6
    // Subs 7, 8 and 9 are the boss module's (Boss.h documents them): this
    // enum does not know them, and a mode without the boss never sends
    // them.
};
enum class SmokeStyle : uint8_t { Cloud = 0, Column = 1, Ground = 2,
                                  Blast = 3, Spray = 4 };
// The whole packet, id included: one smoke started.
void write_smoke(ByteWriter& bw, uint8_t id, SmokeStyle style, const struct Vec3& origin,
                 uint8_t radius, uint8_t r, uint8_t g, uint8_t b, uint8_t opacity,
                 uint16_t duration_tenths, uint8_t fade_tenths, uint8_t flags);
// The whole packet, id included: 255 clears every smoke at once.
void write_smoke_clear(ByteWriter& bw, uint8_t id);

// One waypoint of a Path: a cell of the map and the surface the line runs
// on it at. The first of a path is sent as its own x and y, each later one
// as a byte of difference from the point before it, so a path is a handful
// of bytes however long the way it traces - the points are the turns, not
// every step.
struct PathPoint {
    int16_t x = 0, y = 0;
    uint8_t z = 0;
};
// The whole packet, id included: one path replaced. A caller keeps every
// delta within a byte (-128..127, which it does by cutting a long
// straight run into spans) and the point count within 255, or the path is
// sent clipped - the line still runs to wherever its count ran out.
// Empty points: the id's path taken away.
void write_path(ByteWriter& bw, uint8_t id, uint8_t r, uint8_t g, uint8_t b,
                const std::vector<PathPoint>& points);

// One placed sentry gun on the wire: its id, its level, the lower pillar
// block it is anchored on (the upper pillar block is that z - 1), whether
// it is firing at something, and the aim the server holds for it. The aim
// is quantized here so a client needs no other packet to draw the gun:
// yaw_pack[1] counts 128 steps round the circle from +Y, positive toward
// +X (round((atan2(dx, dy) degrees + 180) * 128 / 360) and 127),
// pitch[1] counts 127 steps over the -80 of full climb to the +80 of full
// descent, dz = the target minus the gun and smaller z the higher, the
// same as everywhere here (round((pitch degrees + 80) * 127 / 160),
// clamped to 0..127).
struct TurretState {
    uint8_t id = 0;              // wire id, 1..255
    uint8_t level = 0;           // 1..3
    int16_t x = 0, y = 0;        // the pillar's LOWER block
    uint8_t z = 0;               // its z (smaller z = higher, as everywhere here)
    uint8_t locked = 0;          // 1 while the gun is firing at a target
    uint8_t yaw_pack = 0;        // the aim, quantized as above
    uint8_t pitch_pack = 0;
};
// The whole packet, id included: the whole set of guns replaced. Entries
// past 255 are clipped, which no realistic gun count reaches; a count of
// 0 means none stand.
void write_turrets(ByteWriter& bw, const std::vector<TurretState>& turrets);
// The whole packet, id included: one gun's shot, sent the tick its damage
// lands. Only ids that were in the last Turrets list, ever.
void write_turret_shot(ByteWriter& bw, uint8_t turret_id);


// One map cell and the surface plane of the column standing on it (as
// write_turrets carries a gun's lower block, smaller z the higher, and
// this is the plane of the core's own top): the smoke carries moves of
// the core, which no vanilla packet can say - every one of them speaks
// of a pickup, a drop or a capture that nobody here made. The z is the
// same cell StateData would name, so a client that heard it and a
// client that joined after draw the one flag.
void write_core(ByteWriter& bw, uint16_t x, uint16_t y, uint8_t z);

// --- Ztalkah containers (sub 0 of the Ztalkah packet) -----------------------
// The loot mode's world of containers: the whole standing set at
// once, and again every five seconds, so a client that finishes
// loading mid-game recovers its containers too. The model table
// comes first - the name the interface shows, the kv6 path the
// client draws and the scale it draws it at - then every standing
// container as the model it uses, the cell it rests on - z the
// ground plane in the map's own measure (0 the sky, 63 the bottom,
// the way the solid map numbers its bits) - and the quarter turn it
// stands at, the cardinal its model's +x side faces. A packet
// replaces everything before it: what it does not name is not
// standing.
// The item ids carried on the wire. Zero means no item, the empty
// slot's stand-in. Plain goods each have their own id; guns,
// backpacks and armor use tiers instead, one id per tier: fifteen
// gun ids laid out kind by tier from their base, five backpack ids
// from theirs, five vest ids and five helmet ids from theirs.
// LootState.h defines the same ids, their names and pictures, on
// the client; the two tables must stay in step.
constexpr uint8_t kLootSpade = 1;
constexpr uint8_t kLootBandage = 2;     // white: the bandages
constexpr uint8_t kLootMedkit = 3;      // green: the medkit
constexpr uint8_t kLootLightAmmo = 4;   // yellow: the light ammo
constexpr uint8_t kLootHeavyAmmo = 5;   // red: the heavy ammo
// Shotgun shells, a plain good whose id sits after the tiered runs.
constexpr uint8_t kLootShotgunAmmo = 26;  // orange: the shells
// The tier ladder has five rungs: grey, green, blue, purple, gold.
constexpr uint8_t kLootTierMax =
  static_cast<uint8_t>(training::armory::kTierCount);
// Gun ids: three kinds, five tiers each, kind first - rifle, SMG,
// shotgun, the Gun enum's order.
constexpr uint8_t kLootGunBase = 6;
// Backpack ids: one id per tier; the first is the bag every player
// starts with.
constexpr uint8_t kLootBackpackBase = 21;
// One gun's own id in the run: `kind` the Gun enum's number,
// `tier` 1..kLootTierMax.
constexpr uint8_t loot_gun_id(uint8_t kind, uint8_t tier) {
    return kLootGunBase + kind * kLootTierMax + (tier - 1);
}
constexpr uint8_t loot_backpack_id(uint8_t tier) {
    return kLootBackpackBase + tier - 1;
}
// Armor ids: one id per tier - five vests, five helmets - the vest
// covers the body's zones, the helmet the head's. A copy's count
// is the durability it absorbs for the body, the hits it takes in
// the body's place.
constexpr uint8_t kLootVestBase = 27;
constexpr uint8_t kLootHelmetBase = 32;
constexpr uint8_t loot_vest_id(uint8_t tier) {
    return kLootVestBase + tier - 1;
}
constexpr uint8_t loot_helmet_id(uint8_t tier) {
    return kLootHelmetBase + tier - 1;
}

// The armory's own ids: five a weapon, one a tier, the weapons in
// the table's order (Armory.h). A tier an entry does not draw has
// its id all the same, only no shelf puts it out. The run ends the
// table: every client array indexed by id is sized past it.
constexpr uint8_t kLootArmoryBase =
  static_cast<uint8_t>(training::armory::kItemIdBase);
constexpr uint8_t kLootArmoryCount =
  static_cast<uint8_t>(training::armory::kWeaponCount);
constexpr uint8_t loot_armory_id(uint8_t index, uint8_t tier) {
    return kLootArmoryBase + index * kLootTierMax + tier - 1;
}
constexpr bool loot_is_armory(uint8_t item) {
    return item >= kLootArmoryBase &&
           item < kLootArmoryBase + kLootArmoryCount * kLootTierMax;
}
constexpr uint8_t loot_armory_index(uint8_t item) {
    return (item - kLootArmoryBase) / kLootTierMax;
}
// The ChangeWeapon word's fourth byte: the entry and the tier
// packed together, 255 a stock gun. One byte holds up to fifty
// entries.
constexpr uint8_t loot_armory_code(uint8_t index, uint8_t tier) {
    return index * kLootTierMax + tier;
}
constexpr bool loot_armory_valid_code(uint8_t code) {
    return code >= 1 && code <= kLootArmoryCount * kLootTierMax;
}
constexpr uint8_t loot_armory_code_index(uint8_t code) {
    return (code - 1) / kLootTierMax;
}
constexpr uint8_t loot_armory_code_tier(uint8_t code) {
    return (code - 1) % kLootTierMax + 1;
}

// The grenades, plain goods past the armory's run: the frag and
// the smoke tin. The grenade tool throws either, one kind a
// press of its key, and the pockets' stacks are the reserve.
constexpr uint8_t kLootGrenade =
  kLootArmoryBase + kLootArmoryCount * kLootTierMax;
constexpr uint8_t kLootSmokeGrenade = kLootGrenade + 1;
// The mine rides the same tool: placed on a face, a watcher for
// the walkers or a ten-second wick, its stacks in the pockets.
constexpr uint8_t kLootMine = kLootSmokeGrenade + 1;
// The C4 rides the same tool as well: thrown as a charge that
// waits where it lands, the remote's press the whole fuse it
// ever has.
constexpr uint8_t kLootC4 = kLootMine + 1;
// The RPG's rockets, the launcher's own rounds: the clip
// loads one a shot from the stacks, the pocket's case three.
constexpr uint8_t kLootRocketAmmo = kLootC4 + 1;
static_assert(kLootRocketAmmo == training::armory::kRocketAmmoItemId,
              "the armory and protocol rocket ammo ids must stay identical");
// The silencer: a mountable suppressor for the armory weapons
// whose [armory.<name>] silencer line allows one. Once mounted
// it stays on that gun.
constexpr uint8_t kLootSilencer = kLootRocketAmmo + 1;
// Scraps are a special shelf stack: taking one feeds the player's scrap
// counter directly instead of occupying a backpack case.
constexpr uint8_t kLootScraps = kLootSilencer + 1;
// A scrap stack uses a 32-bit count on the wire. Other items keep their
// original one-byte count and their existing stack limits.
constexpr uint32_t kLootScrapStackMax = 1000000;

// One item on a shelf or in a pocket, and the stack it sits in: hand
// items count one, stackable goods count their own number. The
// stack limits say how high a pocket's stack may stand - light ammo
// a hundred and twenty-eight, heavy sixty, shells thirty-six,
// bandages four, the bombs three - and everything else is
// one to a case.
// Instance flags; bit 0 says a silencer is fitted to this gun.
// Bits 1-3 carry the cosmetic charm: 0 keeps the skin's own charm,
// 1-6 select Bullet, Coin, Creep, Heart, Skull and Smiley.
constexpr uint8_t kLootFlagSilenced = 0x01;
constexpr uint8_t kLootFlagCharmMask = 0x0E;
constexpr uint8_t kLootFlagCharmShift = 1;
constexpr uint8_t kLootCharmCount = 6;
constexpr uint8_t loot_charm(uint8_t flags) {
    return static_cast<uint8_t>((flags & kLootFlagCharmMask) >>
                                kLootFlagCharmShift);
}
constexpr uint8_t loot_with_charm(uint8_t flags, uint8_t charm) {
    const uint8_t value = charm <= kLootCharmCount ? charm : 0;
    return static_cast<uint8_t>((flags & ~kLootFlagCharmMask) |
                                (value << kLootFlagCharmShift));
}

struct LootItem {
    uint8_t id = 0;      // the item, zero means no item
    // The stack count - a gun's magazine, the rounds its copy
    // keeps, an armor's durability, the hits its copy takes in
    // the body's place. It is 32-bit so one scrap stack can exceed 255;
    // every other item remains capped to its original one-byte limit.
    uint32_t count = 1;
    uint8_t flags = 0;   // instance flags, kLootFlag*
};
constexpr uint32_t loot_stack_max(uint8_t item) {
    if (item == kLootScraps) return kLootScrapStackMax;
    if (item == kLootLightAmmo) return 128;
    if (item == kLootHeavyAmmo) return 60;
    if (item == kLootShotgunAmmo) return 36;
    if (item == kLootBandage) return 4;
    if (item == kLootRocketAmmo) return 3;
    if (item == kLootGrenade || item == kLootSmokeGrenade ||
        item == kLootMine || item == kLootC4)
        return 3;
    return 1;
}

// The guns a body wears, one at a time: the wear/swap question.
// The armory's weapons are guns of their own - they ride the
// shelves, the pockets and the hands by the same paths.
constexpr bool loot_is_gun(uint8_t item) {
    return (item >= kLootGunBase &&
            item < kLootGunBase + 3 * kLootTierMax) ||
           loot_is_armory(item);
}
// A backpack, one id per tier: looting one wears the tier it carries,
// widening the pockets.
constexpr bool loot_is_backpack(uint8_t item) {
    return item >= kLootBackpackBase &&
           item < kLootBackpackBase + kLootTierMax;
}
// A vest, one id per tier: the armor body hits find.
constexpr bool loot_is_vest(uint8_t item) {
    return item >= kLootVestBase &&
           item < kLootVestBase + kLootTierMax;
}
// A helmet, one id per tier: the armor head hits find.
constexpr bool loot_is_helmet(uint8_t item) {
    return item >= kLootHelmetBase &&
           item < kLootHelmetBase + kLootTierMax;
}
// The armor, vest or helmet.
constexpr bool loot_is_armor(uint8_t item) {
    return loot_is_vest(item) || loot_is_helmet(item);
}
// The gun's own kind, the Gun enum's own number: rifle, SMG,
// shotgun. An armory weapon fights as the class its entry names.
inline uint8_t loot_gun_kind(uint8_t item) {
    if (loot_is_armory(item))
        return static_cast<uint8_t>(
          training::armory::Kind(loot_armory_index(item)));
    return (item - kLootGunBase) / kLootTierMax;
}
// The ammo a gun eats, the item id the reserve counts in stacks
// of: heavy for a rifle, light for an SMG, shells for a shotgun.
// An armory weapon feeds on the ammo its table row names.
inline uint8_t loot_gun_ammo(uint8_t item) {
    if (loot_is_armory(item))
        return static_cast<uint8_t>(
          training::armory::Ammo(loot_armory_index(item)));
    switch (loot_gun_kind(item)) {
        case 1: return kLootLightAmmo;
        case 2: return kLootShotgunAmmo;
        default: return kLootHeavyAmmo;
    }
}
// The tier an item has: its own rung for a gun, backpack or armor,
// tier 1 for every plain thing - the grey plain things wear
// anyway. An armory gun's tier is its table row, not a rung on
// the classes' ladders.
constexpr uint8_t loot_tier(uint8_t item) {
    if (loot_is_armory(item))
        return (item - kLootArmoryBase) % kLootTierMax + 1;
    if (loot_is_gun(item))
        return (item - kLootGunBase) % kLootTierMax + 1;
    if (loot_is_backpack(item))
        return item - kLootBackpackBase + 1;
    if (loot_is_vest(item))
        return item - kLootVestBase + 1;
    if (loot_is_helmet(item))
        return item - kLootHelmetBase + 1;
    return 1;
}
// The highest tier an armory entry currently draws. Standard guns keep
// the full five-rung ladder; an existing copy of a removed armory tier
// can still be recycled, but it has no new craft target below this row.
inline uint8_t loot_gun_max_tier(uint8_t item) {
    if (!loot_is_gun(item)) return 0;
    if (!loot_is_armory(item)) return kLootTierMax;
    uint8_t highest = 0;
    for (uint8_t tier = 1; tier <= kLootTierMax; ++tier)
        if (training::armory::DrawnAt(loot_armory_index(item), tier))
            highest = tier;
    return highest;
}
// The next active tier of the same weapon, or zero at its maximum.
// Armory tiers can be non-contiguous in stalkah.toml, so skip rows the
// current tuning does not draw instead of assuming tier + 1 exists.
inline uint8_t loot_next_gun_id(uint8_t item) {
    if (!loot_is_gun(item)) return 0;
    const uint8_t current = loot_tier(item);
    for (uint8_t tier = current + 1; tier <= kLootTierMax; ++tier) {
        if (loot_is_armory(item)) {
            const uint8_t index = loot_armory_index(item);
            if (training::armory::DrawnAt(index, tier))
                return loot_armory_id(index, tier);
        } else {
            return loot_gun_id(loot_gun_kind(item), tier);
        }
    }
    return 0;
}
// The immediately following tier of a carried backpack or worn armor.
// Zero means that the item is not equipment or is already at tier 5.
// Tier 1 has no source-less craft path: it must be looted.
inline uint8_t loot_next_equipment_id(uint8_t item) {
    if (!loot_is_backpack(item) && !loot_is_armor(item)) return 0;
    const uint8_t current = loot_tier(item);
    if (current == 0 || current >= kLootTierMax) return 0;
    return static_cast<uint8_t>(item + 1);
}
// The weapon slots a backpack tier carries - one gun for tiers 1-2,
// two for 3-4, three for 5 - and the cases it gives the pockets:
// twice the tier.
constexpr uint8_t loot_weapon_slots(uint8_t tier) {
    return (tier + 1) / 2;
}
constexpr uint8_t loot_item_slots(uint8_t tier) {
    return tier * 2;
}
// The share of a hit the armor tier absorbs: half at tier 1, a
// tenth more per tier, nine tenths at tier 5.
constexpr float loot_armor_absorb(uint8_t tier) {
    return 0.5F + 0.1F * static_cast<float>(tier - 1);
}
// The durability of a fresh copy of the tier's armor: the hits it
// takes in the body's place, the count its case carries.
constexpr int loot_armor_durability(uint8_t tier) {
    return 150 + 25 * static_cast<int>(tier - 1);
}
// Which shelf an id lies on: the box's weapon shelf (spade, guns,
// backpacks) or its equipment case.
constexpr bool loot_on_weapon_shelf(uint8_t item) {
    return item == kLootSpade || loot_is_gun(item) ||
           loot_is_backpack(item);
}
// The items a backpack's pockets count as cases - armor among them,
// one case per copy, worn not used.
constexpr bool loot_is_equipment(uint8_t item) {
    return item == kLootBandage || item == kLootMedkit ||
           item == kLootLightAmmo || item == kLootHeavyAmmo ||
           item == kLootShotgunAmmo || item == kLootGrenade ||
           item == kLootSmokeGrenade || item == kLootMine ||
           item == kLootC4 || item == kLootRocketAmmo ||
           item == kLootSilencer ||
           loot_is_armor(item);
}

enum class ZtalkahSub : uint8_t {
    Containers = 0,  // the whole standing set
    Contents = 1,    // what every box holds, box by box
    Inventory = 2,   // one player's pockets, to that player alone
    Blocks = 3,      // the pouch's bricks, to that player alone
    SilencedFlags = 4, // pocket instance flags, after each Inventory
    ContainerSilencedFlags = 5, // box instance flags, after each Contents
    CharmFlags = 6,     // pocket charm indices, after each Inventory
    ContainerCharmFlags = 7, // box charm indices, after each Contents
    ScrapState = 8,     // scrap counter and server-owned craft/recycle values
    ActionState = 9,    // server-owned craft/heal/recycle timer, to one player
    CorpseBindings = 10, // dynamic player-body containers and their ragdoll ids
};

struct ContainerState {
    struct Model {
        std::string name;   // the name the interface shows
        std::string model;  // the kv6 the clients draw
        float scale = 0.25F;  // the draw scale, blocks per model voxel
        // A breakable prop's own numbers: the height its cells
        // lend the map, in tenths of a block (0: the model's
        // own height), and the hits it takes before it falls
        // (0: nobody breaks it). Two bytes on the wire, after
        // the scale.
        uint8_t hitbox = 0, hits = 0;
        // A decoration's own mark, a third byte on the wire: a
        // kind that stands only to be seen - it lends the map no
        // cells, holds no shelves and answers no aim - says one.
        uint8_t decoration = 0;
        // A wall-hugging kind's own mark, a fourth byte on the
        // wire: one when the box stands its back flush against
        // the wall its face names, so the clients lean its anchor
        // on that wall's face the way the server does.
        uint8_t wall = 0;

        // A fifth byte on the wire: one while the box lends the
        // map its cells, nothing when it stands to be walked
        // over and shot through - a decoration says so here too.
        uint8_t collide = 1;

        // The sink, a sixth byte on the wire: how deep the
        // kind sits in its own anchor, in tenths of a model
        // voxel - the drawn grid's own feet are not always
        // the mesh's, and the body drops the share this
        // names. Zero keeps the anchor's edge.
        uint8_t sink = 0;

        // The shot box, a seventh byte on the wire: the depth
        // of the box a shot is tested against, kept down from
        // the mesh's own top, in whole model voxels - a table's
        // air under its plate is not the table, and a bullet
        // through it flies on. Zero keeps the box whole.
        uint8_t shot = 0;
    };
    struct Standing {
        uint8_t model = 0;  // an index into the packet's model table
        uint16_t x = 0, y = 0;
        uint8_t z = 0;      // the ground plane it rests on
        // The quarter turn the box stands at, the cardinal its
        // model's +x side faces (0 +x, 1 +y, 2 -x, 3 -y): a
        // wall-hugging box names which wall it hugs.
        uint8_t face = 0;
    };
    std::vector<Model> models;
    std::vector<Standing> standing;
};
void write_containers(ByteWriter& bw, const ContainerState& state);
// The body past the packet id and the sub byte. False when the bytes are
// not a sub packet this reader knows; `state` is untouched then.
bool read_containers_body(ByteReader& br, ContainerState& state);

// --- Ztalkah player bodies (sub 10) ------------------------------------------
// Version 2 binds a dynamic body container to the death that created it.
// The container index is the standing-set index; the corpse id stays unique
// across respawns and player-slot reuse. The player id only selects the
// appearance of a ragdoll that is already on the client.
struct CorpseBindingsState {
    struct Binding {
        uint16_t container = 0;
        uint32_t corpse = 0;
        uint8_t player = 0;
    };
    std::vector<Binding> bindings;
};
void write_corpse_bindings(ByteWriter& bw, const CorpseBindingsState& state);
bool read_corpse_bindings_body(ByteReader& br, CorpseBindingsState& state);

// --- Ztalkah contents and inventory (subs 1 and 2) --------------------------
// What the boxes hold and what one player carries. Item ids and counts
// use one byte each, except that a scrap stack carries a four-byte count.
// The contents packet is sent to everyone the same way as the standing set,
// with it every five seconds; the inventory packet is each player's alone, for nobody
// else's pockets are theirs to read. An entry is a box that holds
// something: a box the packet does not name holds nothing, and zero is
// no item.
struct ContentsState {
    struct Held {
        uint16_t container = 0;       // the box's index in the standing set
        std::vector<LootItem> items;  // what it holds, in the order it lies
    };
    std::vector<Held> held;
};
void write_contents(ByteWriter& bw, const ContentsState& state);
// The body past the packet id and the sub byte, like the containers
// reader: `state` untouched on a false return.
bool read_contents_body(ByteReader& br, ContentsState& state);

// One player's pockets: the items this player looted, and the
// packet carries the backpack tier besides - the weapon slots and
// pockets it grants. A looted spade is worn at once and no pocket
// keeps it, so it rides its own flag; the armor the body wears
// rides behind the pockets too: one helmet and one vest, each an
// id and the durability it still stands, a zero id meaning none -
// armor never touches the pockets, one copy is worn and no copy is
// kept spare.
struct InventoryState {
    uint8_t tier = 1;  // the backpack tier: the weapon slots and
                       // cases it carries, loot_weapon_slots and
                       // loot_item_slots the counts
    std::vector<LootItem> items;
    LootItem helmet;  // the worn helmet, id 0 means none
    LootItem vest;    // the worn vest, id 0 means none
    uint8_t spade = 0;  // the looted spade the hands wear, 0 means
                        // the bare fists
};
void write_inventory(ByteWriter& bw, const InventoryState& state);
bool read_inventory_body(ByteReader& br, InventoryState& state);
// The pocket flags ride their own word: the original Inventory body
// keeps its exact length, so older readers never see trailing bytes.
void write_silenced_flags(ByteWriter& bw, const std::vector<LootItem>& items);
bool read_silenced_flags_body(ByteReader& br, std::vector<uint8_t>& flags);
// Box instance flags follow Contents in their own word. A scrap stack's
// four-byte count changes the Contents wire layout, so updated clients and
// servers must be used together; every other item keeps its one-byte count.
struct ContainerSilencedFlagsState {
    struct Held {
        uint16_t container = 0;
        std::vector<uint8_t> flags;
    };
    std::vector<Held> held;
};
void write_container_silenced_flags(ByteWriter& bw, const ContentsState& state);
bool read_container_silenced_flags_body(ByteReader& br,
                                        ContainerSilencedFlagsState& state);
// Charm indices use one byte per item (0 = the skin's own charm, 1-6 =
// one of the six Armory/Charms models). They are separate words so older
// readers of the silenced bit packets keep their exact wire format.
void write_charm_flags(ByteWriter& bw, const std::vector<LootItem>& items);
bool read_charm_flags_body(ByteReader& br, std::vector<uint8_t>& charms);
using ContainerCharmFlagsState = ContainerSilencedFlagsState;
void write_container_charm_flags(ByteWriter& bw, const ContentsState& state);
bool read_container_charm_flags_body(ByteReader& br,
                                     ContainerCharmFlagsState& state);

// --- Scrap economy (sub 8) --------------------------------------------------
// The server owns both the counter and the economy tables: the client reads
// no TOML. Only entries with a nonzero craft cost or recycle value are sent.
struct ScrapState {
    struct Value {
        uint8_t item = 0;
        uint32_t craft = 0;
        uint32_t recycle = 0;  // per unit; guns and armor count as one item
    };
    uint32_t scraps = 0;
    std::vector<Value> values;
};
void write_scrap_state(ByteWriter& bw, const ScrapState& state);
bool read_scrap_state_body(ByteReader& br, ScrapState& state);

// --- Timed actions (sub 9) --------------------------------------------------
// The server alone starts, cancels and finishes these actions. The client
// draws the duration it is told, but never applies the effect itself.
// Kinds: 1 craft, 2 upgrade, 3 heal, 4 recycle, 5 recycle a whole container.
// Duration is centiseconds.
struct ActionState {
    bool active = false;
    uint32_t serial = 0;
    uint8_t kind = 0;
    uint8_t item = 0;
    uint16_t duration_cs = 0;
};
void write_action_state(ByteWriter& bw, const ActionState& state);
bool read_action_state_body(ByteReader& br, ActionState& state);

// --- Store state (Smoke sub 6) ---------------------------------------------
// One player's view of the Tower Defense store. Sent to EACH player on its
// own (the credits differ), on change and every five seconds so a client
// that finishes loading mid-game recovers. The owned levels are indexed by
// StoreCatalog::kItems; the wire carries only as many as the writer knows.
struct StoreState {
    struct Owned {
        uint8_t index = 0;     // index into StoreCatalog::kItems
        uint8_t level = 0;     // times bought (0 = not owned)
    };
    bool operator==(const StoreState& o) const {
        if (zedcred != o.zedcred || wave != o.wave || phase != o.phase)
            return false;
        if (core_hp != o.core_hp || core_max_hp != o.core_max_hp) return false;
        if (weapon != o.weapon || grenades != o.grenades ||
            blocks != o.blocks) return false;
        if (owned_count != o.owned_count) return false;
        for (uint8_t k = 0; k < owned_count; ++k)
            if (owned[k].index != o.owned[k].index ||
                owned[k].level != o.owned[k].level)
                return false;
        if (price_count != o.price_count) return false;
        for (uint8_t k = 0; k < price_count; ++k)
            if (priced[k].index != o.priced[k].index ||
                priced[k].price != o.priced[k].price)
                return false;
        if (core_x != o.core_x || core_y != o.core_y ||
            core_top_z != o.core_top_z ||
            core_ground_z != o.core_ground_z) return false;
        return true;
    }
    uint16_t zedcred = 0;      // the player's Zedcred purse (the server clamps to 0..65535)
    uint8_t wave = 0;          // the wave the horde stands at (clamped to 0..255)
    uint8_t phase = 0;         // horde::Phase as an integer (clamped to 0..255)
    uint16_t core_hp = 0;      // the core's health, for the status line
    uint16_t core_max_hp = 0;
    uint8_t weapon = 0;        // the current gun, 0 rifle 1 SMG 2 shotgun
    uint8_t grenades = 0;      // carried, for the consumable cards
    uint8_t blocks = 0;        // building blocks carried (capped at 50)
    uint8_t owned_count = 0;   // number of owned level pairs following
    Owned owned[64] = {};      // capped to 64, which exceeds the catalogue
    struct Priced {
        uint8_t index = 0;     // index into StoreCatalog::kItems
        uint16_t price = 0;    // the Zedcreds the server charges it
    };
    uint8_t price_count = 0;   // number of priced pairs following
    Priced priced[64] = {};    // capped to 64, which exceeds the catalogue
    uint16_t core_x = 0;       // the core's own cell, so the client
    uint16_t core_y = 0;       // may correct its own position
    uint8_t core_top_z = 0;    // predictions: the column's top layer,
    uint8_t core_ground_z = 0; // and the ground it stands on (0 = none)
};
// The whole packet, id included. `count` says how many of `owned` are real.
void write_store(ByteWriter& bw, const StoreState& state);
// The same, read back: the whole packet, id included, into `state`. False
// when the packet is not one the store recognises, having read nothing.
bool read_store(ByteReader& br, StoreState& state);
// The body alone, with neither the packet id nor the sub packet byte: for
// the reader that has already been told what it is reading - the client's
// Smoke dispatcher has eaten both by the time the store's turn comes, so
// this is the one it needs. The two cannot drift: the whole-packet reader
// above is this one with the two bytes in front of it.
bool read_store_body(ByteReader& br, StoreState& state);

} // namespace proto
