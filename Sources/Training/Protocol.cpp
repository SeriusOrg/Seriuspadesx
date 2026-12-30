#include "Protocol.h"
#include "Vec3.h"
#include <cmath>
#include <cstring>

namespace proto {

void ByteWriter::write_u8(uint8_t v) { data.push_back(v); }
void ByteWriter::write_i8(int8_t v) { data.push_back(static_cast<uint8_t>(v)); }

void ByteWriter::write_u16(uint16_t v) {
    data.push_back(static_cast<uint8_t>(v & 0xFF));
    data.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void ByteWriter::write_u32(uint32_t v) {
    data.push_back(static_cast<uint8_t>(v & 0xFF));
    data.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    data.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    data.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}
// Block coordinates are signed - lsd reads them as ivec3p and the protocol has
// always carried them that way. Reading them unsigned and casting worked only
// because nothing in a valid map is negative.
void ByteWriter::write_i32(int32_t v) {
    write_u32(static_cast<uint32_t>(v));
}


void ByteWriter::write_f32(float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, sizeof(float));
    write_u32(u);
}
void ByteWriter::write_vec(const Vec3& v) {
    write_f32(v.x);
    write_f32(v.y);
    write_f32(v.z);
}
void ByteWriter::write_ivec(int x, int y, int z) {
    write_i32(x);
    write_i32(y);
    write_i32(z);
}


void ByteWriter::write_bytes(const uint8_t* buf, size_t len) {
    data.insert(data.end(), buf, buf + len);
}

void ByteWriter::write_fixed_string(const std::string& s, size_t len) {
    size_t n = s.size() < len ? s.size() : len;
    for (size_t i = 0; i < n; ++i) {
        data.push_back(static_cast<uint8_t>(s[i]));
    }
    for (size_t i = n; i < len; ++i) {
        data.push_back(0);
    }
}

void ByteWriter::write_cstring(const std::string& s) {
    for (char c : s) {
        data.push_back(static_cast<uint8_t>(c));
    }
    data.push_back(0);
}

ByteReader::ByteReader(const uint8_t* d, size_t s) : data(d), size(s), offset(0) {}

bool ByteReader::can_read(size_t n) const { return offset + n <= size; }

uint8_t ByteReader::read_u8() {
    if (!can_read(1)) return 0;
    return data[offset++];
}

int8_t ByteReader::read_i8() {
    return static_cast<int8_t>(read_u8());
}

uint16_t ByteReader::read_u16() {
    if (!can_read(2)) return 0;
    uint16_t v = data[offset] | (static_cast<uint16_t>(data[offset + 1]) << 8);
    offset += 2;
    return v;
}

uint32_t ByteReader::read_u32() {
    if (!can_read(4)) return 0;
    uint32_t v = static_cast<uint32_t>(data[offset]) |
                 (static_cast<uint32_t>(data[offset + 1]) << 8) |
                 (static_cast<uint32_t>(data[offset + 2]) << 16) |
                 (static_cast<uint32_t>(data[offset + 3]) << 24);
    offset += 4;
    return v;
}
int32_t ByteReader::read_i32() {
    return static_cast<int32_t>(read_u32());
}


float ByteReader::read_f32() {
    uint32_t u = read_u32();
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(float));
    return f;
}
Vec3 ByteReader::read_vec() {
    // Left to right, which is not guaranteed inside a braced initialiser for
    // three separate calls - hence the temporaries.
    const float x = read_f32();
    const float y = read_f32();
    const float z = read_f32();
    return Vec3{x, y, z};
}


IVec3 ByteReader::read_ivec() {
    // Same reason for the temporaries as read_vec().
    const int32_t x = read_i32();
    const int32_t y = read_i32();
    const int32_t z = read_i32();
    return IVec3{x, y, z};
}


std::string ByteReader::read_fixed_string(size_t len) {
    if (!can_read(len)) return "";
    std::string s;
    s.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        char c = static_cast<char>(data[offset++]);
        if (c == '\0') {
            // consume remaining but stop string
            for (size_t j = i + 1; j < len; ++j) {
                offset++;
            }
            break;
        }
        s.push_back(c);
    }
    return s;
}

std::string ByteReader::read_cstring() {
    std::string s;
    while (offset < size) {
        char c = static_cast<char>(data[offset++]);
        if (c == '\0') break;
        s.push_back(c);
    }
    return s;
}

const uint8_t* ByteReader::read_bytes(size_t len) {
    if (!can_read(len)) return nullptr;
    const uint8_t* p = data + offset;
    offset += len;
    return p;
}

uint8_t ExtensionInfoMsg::version_of(Extension e) const {
    for (const Entry& x : entries) {
        if (x.id == static_cast<uint8_t>(e)) return x.version;
    }
    return 0;
}

bool read_extension_info(ByteReader& br, ExtensionInfoMsg& out) {
    out.entries.clear();
    if (!br.can_read(1)) return false;
    const uint8_t count = br.read_u8();
    for (uint8_t i = 0; i < count; ++i) {
        // A count larger than the packet is not a reason to throw away the
        // entries that did arrive: a truncated list simply claims less.
        if (!br.can_read(2)) break;
        ExtensionInfoMsg::Entry e;
        e.id = br.read_u8();
        e.version = br.read_u8();
        out.entries.push_back(e);
    }
    return true;
}

bool read_flashlight(ByteReader& br, FlashlightMsg& out) {
    if (!br.can_read(1)) return false;
    const uint8_t sub = br.read_u8();
    switch (sub) {
        case static_cast<uint8_t>(FlashlightSub::Light):
            if (!br.can_read(2)) return false;
            out.sub = FlashlightSub::Light;
            out.player = br.read_u8();
            out.on = br.read_u8() != 0;
            return true;
        case static_cast<uint8_t>(FlashlightSub::LightState):
            out.sub = FlashlightSub::LightState;
            out.state.clear();
            while (br.can_read(1)) out.state.push_back(br.read_u8());
            return true;
        default:
            return false;
    }
}

void write_flashlight_light(ByteWriter& bw, uint8_t player, bool on) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Flashlight));
    bw.write_u8(static_cast<uint8_t>(FlashlightSub::Light));
    bw.write_u8(player);
    bw.write_u8(on ? 1 : 0);
}

void write_flashlight_state(ByteWriter& bw, const std::vector<bool>& lit) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Flashlight));
    bw.write_u8(static_cast<uint8_t>(FlashlightSub::LightState));
    // ZeroSpades reads one bit per player slot it has, 256; send them all.
    for (size_t byte = 0; byte < 32; ++byte) {
        uint8_t v = 0;
        for (size_t bit = 0; bit < 8; ++bit) {
            const size_t id = byte * 8 + bit;
            if (id < lit.size() && lit[id]) v = static_cast<uint8_t>(v | (1u << bit));
        }
        bw.write_u8(v);
    }
}

void write_daytime_sky(ByteWriter& bw, uint16_t time) {
    bw.write_u8(static_cast<uint8_t>(PacketId::DaytimeWeather));
    bw.write_u8(0);                        // Sky
    bw.write_u8(static_cast<uint8_t>(time & 0xff));
    bw.write_u8(static_cast<uint8_t>(time >> 8));
    bw.write_u8(0); bw.write_u8(0);        // reserved
    bw.write_u8(0); bw.write_u8(0);        // weather: none in version 1
}

void write_team_outfit(ByteWriter& bw, uint8_t team, uint8_t outfit) {
    bw.write_u8(static_cast<uint8_t>(PacketId::PlayerOutfit));
    bw.write_u8(static_cast<uint8_t>(OutfitSub::TeamOutfits));
    bw.write_u8(team);
    bw.write_u8(outfit);
}

void write_set_outfit(ByteWriter& bw, uint8_t player, uint8_t outfit) {
    bw.write_u8(static_cast<uint8_t>(PacketId::PlayerOutfit));
    bw.write_u8(static_cast<uint8_t>(OutfitSub::SetOutfit));
    bw.write_u8(player);
    bw.write_u8(outfit);
}

void write_smoke(ByteWriter& bw, uint8_t id, SmokeStyle style, const Vec3& origin,
                 uint8_t radius, uint8_t r, uint8_t g, uint8_t b, uint8_t opacity,
                 uint16_t duration_tenths, uint8_t fade_tenths, uint8_t flags) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Smoke));
    bw.write_u8(static_cast<uint8_t>(SmokeSub::Smoke));
    bw.write_u8(id);
    bw.write_u8(static_cast<uint8_t>(style));
    bw.write_vec(origin);
    bw.write_u8(radius);
    bw.write_u8(r);
    bw.write_u8(g);
    bw.write_u8(b);
    bw.write_u8(opacity);
    bw.write_u16(duration_tenths);
    bw.write_u8(fade_tenths);
    bw.write_u8(flags);
}

void write_smoke_clear(ByteWriter& bw, uint8_t id) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Smoke));
    bw.write_u8(static_cast<uint8_t>(SmokeSub::Clear));
    bw.write_u8(id);
}

void write_path(ByteWriter& bw, uint8_t id, uint8_t r, uint8_t g, uint8_t b,
                const std::vector<PathPoint>& points) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Smoke));
    bw.write_u8(static_cast<uint8_t>(SmokeSub::Path));
    bw.write_u8(id);
    bw.write_u8(r);
    bw.write_u8(g);
    bw.write_u8(b);
    // A count past the client's byte is the count it is sent as: the path
    // simply ends where its points ran out, still a line to somewhere.
    const uint8_t count = static_cast<uint8_t>(
        points.size() > 255 ? 255 : points.size());
    bw.write_u8(count);
    if (count == 0) return;
    bw.write_u16(static_cast<uint16_t>(points[0].x));
    bw.write_u16(static_cast<uint16_t>(points[0].y));
    bw.write_u8(points[0].z);
    for (uint8_t k = 1; k < count; ++k) {
        // The deltas are signed in the wire's byte; the caller cuts its
        // runs to spans, and a span that slips past the byte is clamped
        // here rather than wrapped: the line bends to where it can be
        // said, not somewhere a wrap would put it.
        auto cut = [](int d) -> int8_t {
            if (d > 127) d = 127;
            if (d < -128) d = -128;
            return static_cast<int8_t>(d);
        };
        bw.write_i8(cut(points[k].x - points[k - 1].x));
        bw.write_i8(cut(points[k].y - points[k - 1].y));
        bw.write_i8(cut(points[k].z - points[k - 1].z));
    }
}

void write_turrets(ByteWriter& bw, const std::vector<TurretState>& turrets) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Smoke));
    bw.write_u8(static_cast<uint8_t>(SmokeSub::Turret));
    // A pack past the byte is the pack it is sent as: a world with that
    // many guns defending one core has other problems first.
    const uint8_t count = static_cast<uint8_t>(turrets.size() > 255 ? 255 : turrets.size());
    bw.write_u8(count);
    for (uint8_t k = 0; k < count; ++k) {
        const TurretState& t = turrets[k];
        bw.write_u8(t.id);
        bw.write_u8(t.level);
        bw.write_u16(static_cast<uint16_t>(t.x));
        bw.write_u16(static_cast<uint16_t>(t.y));
        bw.write_u8(t.z);
        bw.write_u8(t.locked);
        bw.write_u8(t.yaw_pack);
        bw.write_u8(t.pitch_pack);
    }
}

void write_turret_shot(ByteWriter& bw, uint8_t turret_id) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Smoke));
    bw.write_u8(static_cast<uint8_t>(SmokeSub::TurretShot));
    bw.write_u8(turret_id);
}

void write_core(ByteWriter& bw, uint16_t x, uint16_t y, uint8_t z) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Smoke));
    bw.write_u8(static_cast<uint8_t>(SmokeSub::Core));
    bw.write_u16(x);
    bw.write_u16(y);
    bw.write_u8(z);
}

void write_containers(ByteWriter& bw, const ContainerState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::Containers));
    const uint8_t model_count = static_cast<uint8_t>(
        state.models.size() > 255 ? 255 : state.models.size());
    bw.write_u8(model_count);
    for (uint8_t k = 0; k < model_count; ++k) {
        bw.write_cstring(state.models[k].name);
        bw.write_cstring(state.models[k].model);
        bw.write_f32(state.models[k].scale);
        bw.write_u8(state.models[k].hitbox);
        bw.write_u8(state.models[k].hits);
        bw.write_u8(state.models[k].decoration);
        bw.write_u8(state.models[k].wall);
        bw.write_u8(state.models[k].collide);
        bw.write_u8(state.models[k].sink);
        bw.write_u8(state.models[k].shot);
    }

    const uint16_t count = static_cast<uint16_t>(
        state.standing.size() > 65535 ? 65535 : state.standing.size());
    bw.write_u16(count);
    for (uint16_t k = 0; k < count; ++k) {
        bw.write_u8(state.standing[k].model);
        bw.write_u16(state.standing[k].x);
        bw.write_u16(state.standing[k].y);
        bw.write_u8(state.standing[k].z);
        bw.write_u8(state.standing[k].face);
    }
}

bool read_containers_body(ByteReader& br, ContainerState& state) {
    if (!br.can_read(1)) return false;
    const uint8_t model_count = br.read_u8();
    ContainerState made;
    for (uint8_t k = 0; k < model_count; ++k) {
        if (!br.can_read(1)) return false;  // even one byte of a name
        ContainerState::Model m;
        m.name = br.read_cstring();
        m.model = br.read_cstring();
        if (!br.can_read(11)) return false;  // scale, caps, hits, marks, boxes
        m.scale = br.read_f32();
        m.hitbox = br.read_u8();
        m.hits = br.read_u8();
        m.decoration = br.read_u8();
        m.wall = br.read_u8();
        m.collide = br.read_u8();
        m.sink = br.read_u8();
        m.shot = br.read_u8();
        // A model with no name and nothing to draw is not a model,
        // and a scale past eight blocks per voxel would be a giant.
        if (m.name.empty() || m.model.empty()) return false;
        if (!(m.scale > 0.0F) || m.scale > 8.0F) return false;
        // The cell cap speaks tenths of a block: past eight
        // blocks it is not a cap any reader knows.
        if (m.hitbox > 80) return false;
        // The decoration mark is a flag: one, or nothing.
        if (m.decoration > 1) return false;
        // The wall-hugging mark is a flag as well.
        if (m.wall > 1) return false;
        // The collision mark is a flag as well.
        if (m.collide > 1) return false;
        made.models.push_back(std::move(m));
    }
    if (!br.can_read(2)) return false;
    const uint16_t count = br.read_u16();
    if (!br.can_read(static_cast<size_t>(count) * 7)) return false;
    for (uint16_t k = 0; k < count; ++k) {
        ContainerState::Standing s;
        s.model = br.read_u8();
        s.x = br.read_u16();
        s.y = br.read_u16();
        s.z = br.read_u8();
        s.face = br.read_u8();
        if (s.model >= model_count) return false;
        // The quarter turn is one of four; anything else is not a
        // sub packet this reader knows.
        if (s.face > 3) return false;
        made.standing.push_back(s);
    }
    // The body is exactly as long as it says: nothing may follow.
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}

void write_corpse_bindings(ByteWriter& bw, const CorpseBindingsState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::CorpseBindings));
    const uint16_t count = static_cast<uint16_t>(
        state.bindings.size() > 65535 ? 65535 : state.bindings.size());
    bw.write_u16(count);
    for (uint16_t i = 0; i < count; ++i) {
        bw.write_u16(state.bindings[i].container);
        bw.write_u32(state.bindings[i].corpse);
        bw.write_u8(state.bindings[i].player);
    }
}

bool read_corpse_bindings_body(ByteReader& br, CorpseBindingsState& state) {
    if (!br.can_read(2)) return false;
    const uint16_t count = br.read_u16();
    if (!br.can_read(static_cast<size_t>(count) * 7)) return false;
    CorpseBindingsState made;
    for (uint16_t i = 0; i < count; ++i) {
        CorpseBindingsState::Binding b;
        b.container = br.read_u16();
        b.corpse = br.read_u32();
        b.player = br.read_u8();
        if (b.corpse == 0 || b.player == kInvalidPlayerId) return false;
        made.bindings.push_back(b);
    }
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}
namespace {

void write_loot_count(ByteWriter& bw, const LootItem& item) {
    if (item.id == kLootScraps)
        bw.write_u32(item.count);
    else
        bw.write_u8(static_cast<uint8_t>(item.count));
}

bool read_loot_count(ByteReader& br, LootItem& item) {
    if (item.id == kLootScraps) {
        if (!br.can_read(4)) return false;
        item.count = br.read_u32();
    } else {
        if (!br.can_read(1)) return false;
        item.count = br.read_u8();
    }
    return true;
}

} // namespace

void write_contents(ByteWriter& bw, const ContentsState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::Contents));
    const uint16_t entries = static_cast<uint16_t>(
        state.held.size() > 65535 ? 65535 : state.held.size());
    bw.write_u16(entries);
    for (uint16_t k = 0; k < entries; ++k) {
        bw.write_u16(state.held[k].container);
        const uint8_t items = static_cast<uint8_t>(
            state.held[k].items.size() > 255 ? 255 : state.held[k].items.size());
        bw.write_u8(items);
        for (uint8_t j = 0; j < items; ++j) {
            bw.write_u8(state.held[k].items[j].id);
            write_loot_count(bw, state.held[k].items[j]);
        }
    }
}

bool read_contents_body(ByteReader& br, ContentsState& state) {
    if (!br.can_read(2)) return false;
    const uint16_t entries = br.read_u16();
    ContentsState made;
    for (uint16_t k = 0; k < entries; ++k) {
        if (!br.can_read(3)) return false;
        ContentsState::Held h;
        h.container = br.read_u16();
        const uint8_t items = br.read_u8();
        // An entry is a box that holds something: an empty one is not
        // sent at all, and zero is no item.
        if (items < 1) return false;
        for (uint8_t j = 0; j < items; ++j) {
            LootItem item;
            if (!br.can_read(1)) return false;
            item.id = br.read_u8();
            if (!read_loot_count(br, item)) return false;
            // A zero id is no item. A zero count is valid: it is
            // a gun's empty magazine, and dropping the whole word
            // for it would leave the box contents out of date.
            if (item.id == 0) return false;
            h.items.push_back(item);
        }
        made.held.push_back(std::move(h));
    }
    // The body is exactly as long as it says: nothing may follow.
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}

void write_inventory(ByteWriter& bw, const InventoryState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::Inventory));
    bw.write_u8(state.tier);
    const uint8_t count = static_cast<uint8_t>(
        state.items.size() > 255 ? 255 : state.items.size());
    bw.write_u8(count);
    for (uint8_t k = 0; k < count; ++k) {
        bw.write_u8(state.items[k].id);
        write_loot_count(bw, state.items[k]);
    }
    // The armor the body wears rides behind the pockets: the helmet,
    // then the vest, each an id and the durability it still stands.
    bw.write_u8(state.helmet.id);
    bw.write_u8(static_cast<uint8_t>(state.helmet.count));
    bw.write_u8(state.vest.id);
    bw.write_u8(static_cast<uint8_t>(state.vest.count));
    // The looted spade the hands wear rides last: no pocket keeps
    // one, so the flag says what the pockets cannot.
    bw.write_u8(state.spade ? 1 : 0);
}

bool read_inventory_body(ByteReader& br, InventoryState& state) {
    if (!br.can_read(2)) return false;
    InventoryState made;
    made.tier = br.read_u8();
    // The backpack has five tiers, and none below the first.
    if (made.tier < 1 || made.tier > 5) return false;
    const uint8_t count = br.read_u8();
    // Pockets may hold nothing at all: a player starts bare-handed.
    for (uint8_t k = 0; k < count; ++k) {
        LootItem item;
        if (!br.can_read(1)) return false;
        item.id = br.read_u8();
        if (!read_loot_count(br, item)) return false;
        // A zero id is no item. A zero count is valid: it is a
        // gun's empty magazine, and dropping the whole word for it
        // would leave the pockets out of date.
        if (item.id == 0) return false;
        made.items.push_back(item);
    }
    // The armor the body wears follows the pockets: the helmet, then
    // the vest, each an id and the durability it still stands. A
    // zero id is no copy - the body wears none - and a copy worn
    // out is simply not worn any more. The looted spade the hands
    // wear rides last, behind the armor.
    if (!br.can_read(5)) return false;
    made.helmet.id = br.read_u8();
    made.helmet.count = br.read_u8();
    made.vest.id = br.read_u8();
    made.vest.count = br.read_u8();
    made.spade = br.read_u8();
    // The body is exactly as long as it says: nothing may follow.
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}

void write_silenced_flags(ByteWriter& bw, const std::vector<LootItem>& items) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::SilencedFlags));
    const uint8_t count = static_cast<uint8_t>(
        items.size() > 255 ? 255 : items.size());
    bw.write_u8(count);
    const uint8_t bytes = static_cast<uint8_t>((count + 7) / 8);
    for (uint8_t b = 0; b < bytes; ++b) {
        uint8_t mask = 0;
        for (uint8_t bit = 0; bit < 8; ++bit) {
            const size_t k = static_cast<size_t>(b) * 8 + bit;
            if (k < count && (items[k].flags & kLootFlagSilenced) != 0)
                mask = static_cast<uint8_t>(mask | (1u << bit));
        }
        bw.write_u8(mask);
    }
}

bool read_silenced_flags_body(ByteReader& br, std::vector<uint8_t>& flags) {
    if (!br.can_read(1)) return false;
    const uint8_t count = br.read_u8();
    const size_t bytes = (static_cast<size_t>(count) + 7) / 8;
    if (!br.can_read(bytes)) return false;
    std::vector<uint8_t> made(count, 0);
    for (size_t b = 0; b < bytes; ++b) {
        const uint8_t mask = br.read_u8();
        for (size_t bit = 0; bit < 8; ++bit) {
            const size_t k = b * 8 + bit;
            if (k < count) made[k] = (mask >> bit) & 1u;
        }
    }
    if (br.can_read(1)) return false;
    flags = std::move(made);
    return true;
}

void write_container_silenced_flags(ByteWriter& bw, const ContentsState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::ContainerSilencedFlags));
    const uint16_t entries = static_cast<uint16_t>(
        state.held.size() > 65535 ? 65535 : state.held.size());
    bw.write_u16(entries);
    for (uint16_t k = 0; k < entries; ++k) {
        bw.write_u16(state.held[k].container);
        const uint8_t count = static_cast<uint8_t>(
            state.held[k].items.size() > 255 ? 255 : state.held[k].items.size());
        bw.write_u8(count);
        const uint8_t bytes = static_cast<uint8_t>((count + 7) / 8);
        for (uint8_t b = 0; b < bytes; ++b) {
            uint8_t mask = 0;
            for (uint8_t bit = 0; bit < 8; ++bit) {
                const size_t j = static_cast<size_t>(b) * 8 + bit;
                if (j < count &&
                    (state.held[k].items[j].flags & kLootFlagSilenced) != 0)
                    mask = static_cast<uint8_t>(mask | (1u << bit));
            }
            bw.write_u8(mask);
        }
    }
}

bool read_container_silenced_flags_body(ByteReader& br,
                                        ContainerSilencedFlagsState& state) {
    if (!br.can_read(2)) return false;
    const uint16_t entries = br.read_u16();
    ContainerSilencedFlagsState made;
    for (uint16_t k = 0; k < entries; ++k) {
        if (!br.can_read(3)) return false;
        ContainerSilencedFlagsState::Held h;
        h.container = br.read_u16();
        const uint8_t count = br.read_u8();
        if (count < 1) return false;
        const size_t bytes = (static_cast<size_t>(count) + 7) / 8;
        if (!br.can_read(bytes)) return false;
        h.flags.assign(count, 0);
        for (size_t b = 0; b < bytes; ++b) {
            const uint8_t mask = br.read_u8();
            for (size_t bit = 0; bit < 8; ++bit) {
                const size_t j = b * 8 + bit;
                if (j < count) h.flags[j] = (mask >> bit) & 1u;
            }
        }
        made.held.push_back(std::move(h));
    }
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}

void write_charm_flags(ByteWriter& bw, const std::vector<LootItem>& items) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::CharmFlags));
    const uint8_t count = static_cast<uint8_t>(
        items.size() > 255 ? 255 : items.size());
    bw.write_u8(count);
    for (uint8_t k = 0; k < count; ++k)
        bw.write_u8(loot_charm(items[k].flags));
}

bool read_charm_flags_body(ByteReader& br, std::vector<uint8_t>& charms) {
    if (!br.can_read(1)) return false;
    const uint8_t count = br.read_u8();
    if (!br.can_read(count)) return false;
    std::vector<uint8_t> made(count, 0);
    for (uint8_t k = 0; k < count; ++k) {
        const uint8_t charm = br.read_u8();
        if (charm > kLootCharmCount) return false;
        made[k] = charm;
    }
    if (br.can_read(1)) return false;
    charms = std::move(made);
    return true;
}

void write_container_charm_flags(ByteWriter& bw, const ContentsState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::ContainerCharmFlags));
    const uint16_t entries = static_cast<uint16_t>(
        state.held.size() > 65535 ? 65535 : state.held.size());
    bw.write_u16(entries);
    for (uint16_t k = 0; k < entries; ++k) {
        bw.write_u16(state.held[k].container);
        const uint8_t count = static_cast<uint8_t>(
            state.held[k].items.size() > 255 ? 255 : state.held[k].items.size());
        bw.write_u8(count);
        for (uint8_t j = 0; j < count; ++j)
            bw.write_u8(loot_charm(state.held[k].items[j].flags));
    }
}

bool read_container_charm_flags_body(ByteReader& br,
                                     ContainerCharmFlagsState& state) {
    if (!br.can_read(2)) return false;
    const uint16_t entries = br.read_u16();
    ContainerCharmFlagsState made;
    for (uint16_t k = 0; k < entries; ++k) {
        if (!br.can_read(3)) return false;
        ContainerCharmFlagsState::Held h;
        h.container = br.read_u16();
        const uint8_t count = br.read_u8();
        if (count < 1) return false;
        if (!br.can_read(count)) return false;
        h.flags.assign(count, 0);
        for (uint8_t j = 0; j < count; ++j) {
            const uint8_t charm = br.read_u8();
            if (charm > kLootCharmCount) return false;
            h.flags[j] = charm;
        }
        made.held.push_back(std::move(h));
    }
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}

void write_scrap_state(ByteWriter& bw, const ScrapState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::ScrapState));
    bw.write_u32(state.scraps);
    const uint8_t count = static_cast<uint8_t>(
        state.values.size() > 255 ? 255 : state.values.size());
    bw.write_u8(count);
    for (uint8_t k = 0; k < count; ++k) {
        bw.write_u8(state.values[k].item);
        bw.write_u32(state.values[k].craft);
        bw.write_u32(state.values[k].recycle);
    }
}

bool read_scrap_state_body(ByteReader& br, ScrapState& state) {
    if (!br.can_read(5)) return false;
    ScrapState made;
    made.scraps = br.read_u32();
    const uint8_t count = br.read_u8();
    if (!br.can_read(static_cast<size_t>(count) * 9)) return false;
    for (uint8_t k = 0; k < count; ++k) {
        ScrapState::Value value;
        value.item = br.read_u8();
        value.craft = br.read_u32();
        value.recycle = br.read_u32();
        if (value.item == 0 || value.item > kLootScraps) return false;
        made.values.push_back(value);
    }
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}

void write_action_state(ByteWriter& bw, const ActionState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Ztalkah));
    bw.write_u8(static_cast<uint8_t>(ZtalkahSub::ActionState));
    bw.write_u8(state.active ? 1 : 0);
    bw.write_u32(state.serial);
    bw.write_u8(state.kind);
    bw.write_u8(state.item);
    bw.write_u16(state.duration_cs);
}

bool read_action_state_body(ByteReader& br, ActionState& state) {
    if (!br.can_read(9)) return false;
    ActionState made;
    const uint8_t active = br.read_u8();
    if (active > 1) return false;
    made.active = active != 0;
    made.serial = br.read_u32();
    made.kind = br.read_u8();
    made.item = br.read_u8();
    made.duration_cs = br.read_u16();
    if (made.kind > 5 || made.item > kLootScraps) return false;
    if (made.active && (made.kind == 0 || made.duration_cs == 0)) return false;
    if (br.can_read(1)) return false;
    state = std::move(made);
    return true;
}

void write_store(ByteWriter& bw, const StoreState& state) {
    bw.write_u8(static_cast<uint8_t>(PacketId::Smoke));
    bw.write_u8(static_cast<uint8_t>(SmokeSub::Store));
    bw.write_u16(state.zedcred);
    bw.write_u8(state.wave);
    bw.write_u8(state.phase);
    bw.write_u16(state.core_hp);
    bw.write_u16(state.core_max_hp);
    bw.write_u8(state.weapon);
    bw.write_u8(state.grenades);
    bw.write_u8(state.blocks);
    const uint8_t count = state.owned_count > 64 ? 64 : state.owned_count;
    bw.write_u8(count);
    for (uint8_t k = 0; k < count; ++k) {
        bw.write_u8(state.owned[k].index);
        bw.write_u8(state.owned[k].level);
    }
    // The prices the purse pays, one pair a card: the host can reprice
    // the catalogue in its own towerdefense.toml, so the wire says what
    // the server charges and the shelf can never show another number.
    // The count rides even when it is none, that the word may never be
    // read two ways - and the core's own cell rides behind it, that
    // the client may hold the marker's ground against its predictions.
    bw.write_u8(state.price_count);
    for (uint8_t k = 0; k < state.price_count; ++k) {
        bw.write_u8(state.priced[k].index);
        bw.write_u16(state.priced[k].price);
    }
    bw.write_u16(state.core_x);
    bw.write_u16(state.core_y);
    bw.write_u8(state.core_top_z);
    bw.write_u8(state.core_ground_z);
}

bool read_store(ByteReader& br, StoreState& state) {
    // The whole packet as write_store wrote it: the Smoke id and its Store
    // sub, then the body. The client has already eaten the id and the sub
    // byte by the time it reaches the store, which is why the body has a
    // reader of its own - read_store_body, below.
    if (!br.can_read(2)) return false;
    if (br.read_u8() != static_cast<uint8_t>(PacketId::Smoke)) return false;
    if (br.read_u8() != static_cast<uint8_t>(SmokeSub::Store)) return false;
    return read_store_body(br, state);
}

bool read_store_body(ByteReader& br, StoreState& state) {
    // zedcred, wave, phase, core hp/max, gun, grenades, blocks, then the
    // count: twelve bytes, and every one of them asked for before it is
    // read rather than read and hoped. Twelve bytes with no pairs, the
    // prices' own count and the core's own cell behind them, so a fresh
    // player who owns nothing is a Store of twenty, and it is the
    // first thing a new world ever says.
    if (!br.can_read(12)) return false;
    const uint16_t zedcred = br.read_u16();
    const uint8_t wave = br.read_u8();
    const uint8_t phase = br.read_u8();
    const uint16_t core_hp = br.read_u16();
    const uint16_t core_max = br.read_u16();
    const uint8_t weapon = br.read_u8();
    const uint8_t grenades = br.read_u8();
    const uint8_t blocks = br.read_u8();
    const int count = br.read_u8();
    // Two bytes a pair, and only as many as the table can name: a longer
    // list is a truncation, and the reader says so rather than overrunning.
    if (count > 64) return false;
    if (!br.can_read(2 * static_cast<size_t>(count))) return false;
    state = StoreState{};
    state.zedcred = zedcred;
    state.wave = wave;
    state.phase = phase;
    state.core_hp = core_hp;
    state.core_max_hp = core_max;
    state.weapon = weapon;
    state.grenades = grenades;
    state.blocks = blocks;
    state.owned_count = static_cast<uint8_t>(count);
    for (int k = 0; k < count; ++k) {
        state.owned[k].index = br.read_u8();
        state.owned[k].level = br.read_u8();
    }
    // The prices and the core's cell, asked for whole the same
    // discipline as the pairs: the word is one shape, and a body that
    // ends before any of it is refused rather than guessed at. The
    // price count rides even when it is none; a ground of zero names
    // a world with no core to guard.
    if (!br.can_read(1)) return false;
    const int prices = br.read_u8();
    if (prices > 64) return false;
    if (!br.can_read(3 * static_cast<size_t>(prices))) return false;
    state.price_count = static_cast<uint8_t>(prices);
    for (int k = 0; k < prices; ++k) {
        state.priced[k].index = br.read_u8();
        state.priced[k].price = br.read_u16();
    }
    if (!br.can_read(6)) return false;
    state.core_x = br.read_u16();
    state.core_y = br.read_u16();
    state.core_top_z = br.read_u8();
    state.core_ground_z = br.read_u8();
    return true;
}

} // namespace proto
