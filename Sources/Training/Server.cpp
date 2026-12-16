#include "Server.h"
#include "ServerWorld.h"

#include "Bosses.h"
#include "Economy.h"
#include "Grenade.h"
#include "Horde.h"
#include "MapGen.h"
#include "ObjectiveZone.h"
#include "Physics.h"
#include "Protocol.h"
#include "ScoreBook.h"
#include "Shop.h"
#include "SolidMap.h"
#include "StoreCatalog.h"
#include "TrainingCourse.h"
#include "TrainingModes.h"
#include "Tuning.h"
#include "Containers.h"
#include "Turrets.h"
#include "Waves.h"
#include "Zombies.h"
#include "Vec3.h"
#include "VoxelMap.h"
#include "WeaponTiers.h"

#include <enet/enet.h>
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <iterator>
#include <memory>
#include <mutex>
#include <random>
#include <thread>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <sched.h>
#include <time.h>
#endif

namespace host {


namespace {
// Optional timing of the server thread (HostConfig::timing): off, it costs
// one branch. Every 10 s of wall time one line says, per piece, how many
// times it ran, its average and its worst, in milliseconds.
struct TimeStat {
    long n = 0;
    double total = 0, mx = 0;
    void add(double ms) {
        ++n;
        total += ms;
        if (ms > mx) mx = ms;
    }
};
long g_packets_made = 0, g_bytes_made = 0;   // by make_packet, server thread
double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - t0).count();
}
double thread_cpu_ms() {
#if defined(__linux__)
    timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
#endif
    return 0.0;
}
}  // namespace

// The server: the World its features share (ServerWorld.h), and the rest.
struct Server::Impl final : public World {
    void say(const std::string& text, int player) override { system_chat(text, player); }
    void note(const std::string& text) override { log("%s", text.c_str()); }

    // Timing: one pass of pump, the enet read, the world ticks (and the
    // horde's, the turrets' within), the send of the positions, the
    // flush, and how late the loop's wake-ups came.
    struct Timing {
        TimeStat pass, read, tick, horde, turret, update, flush, late;
        long ticks = 0;
        long max_ticks_in_pass = 0;
        double cpu0 = 0;
        std::chrono::steady_clock::time_point wall0 = std::chrono::steady_clock::now();
    } tm;
    ENetHost* host = nullptr;
    bool enet_up = false;
    // When the next world update is due: a deadline, not "a period since the
    // last", so a 60Hz update on a 120Hz loop goes out every second pass.
    double next_network = 0;
    // The map as sent to joiners, and the revision it was taken at. map_rev
    // counts edits. Re-encoding the map takes a tenth of a second or more, so
    // it is done on a worker from a snapshot, never on this thread.
    std::shared_ptr<const std::vector<uint8_t>> map_cache;
    uint64_t map_rev = 1, cache_rev = 0;
    std::unique_ptr<VoxelMap> snapshot;
    std::thread map_job;
    std::atomic<bool> job_done{false};
    bool job_running = false;
    uint64_t job_rev = 0;
    std::shared_ptr<const std::vector<uint8_t>> job_result;
    // The dead side wears a darker green, a shade off the grass they
    // walk on, that what moves on the field stays easy to tell apart.
    const uint32_t team_color[2] = {0x0000C4, 0x1B5E20};

    // Aim: the run as the server keeps it; published to cfg.aim every tick.
    training::AimStatus aim;
    double phase_until = 0;
    int shots_base = 0;          // the person's rounds fired when the run began
    double next_tutorial_check = 0;
    const uint32_t fog = 0x80E8FF;

    void log(const char* fmt, ...) override {
        if (!cfg.log) return;
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        cfg.log(buf);
    }

    // --- sending ----------------------------------------------------------
    void send(Player& p, const ByteWriter& bw, bool reliable = true) override {
        if (!p.peer) return;
        ENetPacket* pkt = make_packet(bw, reliable);
        if (enet_peer_send(p.peer, 0, pkt) < 0) enet_packet_destroy(pkt);
    }
    static ENetPacket* make_packet(const ByteWriter& bw, bool reliable) {
        ++g_packets_made;
        g_bytes_made += static_cast<long>(bw.data.size());
        return enet_packet_create(bw.data.data(), bw.data.size(),
                                  reliable ? ENET_PACKET_FLAG_RELIABLE
                                           : (ENET_PACKET_FLAG_UNSEQUENCED |
                                              ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT));
    }
    // pyspades broadcast_contained: everybody with an id, except `sender`, on
    // `team` if given. A player still loading the map gets it after the map if
    // `save`, and never otherwise. One packet for everybody: ENet counts its
    // references, so a relay is not a copy per recipient.
    void broadcast(const ByteWriter& bw, bool save, int sender = -1, int team = -2,
                   bool reliable = true) override {
        ENetPacket* pkt = nullptr;
        for (auto& pp : players) {
            if (!pp || pp->id == sender) continue;
            if (team != -2 && pp->team != team) continue;
            if (pp->loading) {
                if (save) pp->saved.push_back(bw.data);
            } else if (pp->peer) {
                if (!pkt) pkt = make_packet(bw, reliable);
                enet_peer_send(pp->peer, 0, pkt);
            }
        }
        if (pkt && pkt->referenceCount == 0) enet_packet_destroy(pkt);
    }
    void system_chat(const std::string& text, int to = -1) override {
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::ChatMessage));
        bw.write_u8(255);
        bw.write_u8(static_cast<uint8_t>(proto::ChatType::System));
        bw.write_cstring(text);
        if (to >= 0 && players[to]) send(*players[to], bw);
        else broadcast(bw, false);
    }

    // --- the map ----------------------------------------------------------
    // The map of the tower defense: the .vxl the settings name, the one
    // the game itself carries, or the built course. The settings .txt a
    // map calls its own is read beside whichever of the two it was;
    // the maps of the mode ship their parameters in it.
    bool load_map(std::string& err) {
        if (map_mode() && !cfg.map_data.empty()) {
            if (!map.load_vxl(reinterpret_cast<const uint8_t*>(cfg.map_data.data()),
                              cfg.map_data.size(), err))
                return false;
            if (!cfg.map_name.empty())
                log("the named map %s rides the game files",
                    cfg.map_name.c_str());
            read_map_settings(cfg.map_settings);
            map.to_solid_map(phys_map);
            return true;
        }
        if (map_mode() && !cfg.map_file.empty()) {
            std::ifstream in(cfg.map_file, std::ios::binary);
            if (!in) {
                err = "cannot open the map file: " + cfg.map_file;
                return false;
            }
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),
                                      std::istreambuf_iterator<char>());
            if (data.empty()) {
                err = "the map file is empty: " + cfg.map_file;
                return false;
            }
            if (!map.load_vxl(data.data(), data.size(), err)) return false;
            const std::string side = sibling_settings_file(cfg.map_file);
            // The map says its own address, and its settings file theirs:
            // a path the eye believes in and a path the game really opens
            // are two different things, and a settings file the game cannot
            // see reads like settings that were never there.
            log("the tower defense plays the map at <%s>, the settings "
                "beside it at <%s>",
                cfg.map_file.c_str(), side.c_str());
            std::ifstream txt(side, std::ios::binary);
            if (txt) {
                const std::string settings((std::istreambuf_iterator<char>(txt)),
                                           std::istreambuf_iterator<char>());
                read_map_settings(settings);
            } else {
                log("no settings file beside the map: the map stands on "
                    "its own");
                read_map_settings("");
            }
            map.to_solid_map(phys_map);
            return true;
        }
        if (!cfg.map_vxl.empty() &&
            map.load_vxl(reinterpret_cast<const uint8_t*>(cfg.map_vxl.data()), cfg.map_vxl.size(),
                         err)) {
            log("the course replaced by a map of the player's (cg_debugTrainingMap)");
        } else {
            if (!cfg.map_vxl.empty())
                log("cg_debugTrainingMap: %s", err.c_str());
            generate_training_map(map);
            generate_aim_arena(map, static_cast<int>(cfg.scenario));
        }
        map.to_solid_map(phys_map);
        return true;
    }

    // The .txt that stands beside a .vxl from disk, when there is one: the
    // same name with the settings extension on it.
    static std::string sibling_settings_file(const std::string& vxl) {
        std::string side = vxl;
        const size_t dot = side.rfind('.');
        if (dot != std::string::npos) side.resize(dot);
        side += ".txt";
        return side;
    }

    // The settings the mode's own maps carry, the pyspades flavour: a
    // Python-flavoured literal whose extensions dict is the one part read.
    // Keys are quoted words or bare words - a hand that skips the quotes
    // loses nothing, Python reads a bare word the same - and every value
    // a number, a bare true or false, a quoted word, or a list of numbers;
    // the name and the description of the file itself pass over unread (a
    // quote inside a quoted word would lie to a simpler reader), and so is
    // any key the host does not owe. Nothing is owed: a map without the
    // file, or without a key, keeps what it already stood on. A dict that
    // closes early on a sign the reader cannot take says so, for a quiet
    // half read in a field log reads like settings that were never there.
    // The core_position the vocabulary knows is a cell of the map, and it
    // may name the core's foot besides: a third number is the layer the
    // bottom block of its column stands in (61, say, on the bedrock of a
    // room inside the hill), and where the core stands at the map's own
    // cell its column is two blocks from that layer - get_z cannot read
    // a room under a roof, it would name the hill above the core's head.
    void read_map_settings(const std::string& text) {
        map_core_x = map_core_y = map_core_z = -1;
        map_probe = 0;
        map_spawn_x.clear();
        map_spawn_y.clear();
        map_spawn_z.clear();
        if (text.empty()) return;
        auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        auto word_char = [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        };
        auto skip_quoted = [&](size_t& i) {
            const char quote = text[i++];
            while (i < text.size() && text[i] != quote) {
                if (text[i] == '\\' && i + 1 < text.size()) ++i;
                ++i;
            }
            if (i < text.size()) ++i;
        };
        size_t at = 0, dict = std::string::npos;
        while ((at = text.find("extensions", at)) != std::string::npos) {
            size_t eq = at + 10;
            if (at > 0 && word_char(text[at - 1])) {
                ++at;
                continue;
            }
            while (eq < text.size() && blank(text[eq])) ++eq;
            if (eq >= text.size() || text[eq] != '=') {
                at += 10;
                continue;
            }
            size_t open = eq + 1;
            while (open < text.size() && blank(text[open])) ++open;
            if (open >= text.size() || text[open] != '{') {
                at += 10;
                continue;
            }
            dict = open;
            break;
        }
        if (dict == std::string::npos) {
            log("map settings: no extensions read");
            return;
        }
        size_t i = dict + 1;
        int keys_read = 0;
        for (;;) {
            while (i < text.size() && (blank(text[i]) || text[i] == ',')) ++i;
            if (i >= text.size() || text[i] == '}') break;
            // A comment the map maker left inside speaks Python: the
            // rest of its own line stays unread, the keys around it live.
            if (text[i] == '#') {
                while (i < text.size() && text[i] != '\n') ++i;
                continue;
            }
            std::string key;
            if (text[i] == '\'' || text[i] == '"') {
                const char quote = text[i++];
                while (i < text.size() && text[i] != quote) {
                    if (text[i] == '\\' && i + 1 < text.size()) {
                        ++i;
                        key += text[i];
                    } else {
                        key += text[i];
                    }
                    ++i;
                }
                if (i >= text.size()) break;
                ++i;
            } else if (word_char(text[i])) {
                // A bare word stands where Python needs no quote: the
                // hand that writes the settings this way loses nothing.
                while (i < text.size() && word_char(text[i])) {
                    key += text[i];
                    ++i;
                }
            } else {
                break;
            }
            while (i < text.size() && blank(text[i])) ++i;
            if (i >= text.size() || (text[i] != ':' && text[i] != '='))
                break;
            ++i;
            while (i < text.size() && blank(text[i])) ++i;
            std::vector<double> ns;
            std::vector<std::vector<double>> rows;
            if (i < text.size() && text[i] == '[') {
                // A list of lists - the sites a map would name its
                // zombies at, each its own list - reads its own outer
                // bracket to the last, for the flat read would stop at
                // the first closing bracket it meets.
                size_t ditto = i + 1;
                while (ditto < text.size() && blank(text[ditto])) ++ditto;
                if (ditto < text.size() && text[ditto] == '[') {
                    size_t shut = i;
                    size_t depth = 0;
                    while (shut < text.size()) {
                        if (text[shut] == '[') ++depth;
                        else if (text[shut] == ']') {
                            if (--depth == 0) break;
                        }
                        ++shut;
                    }
                    if (shut >= text.size()) break;
                    size_t at = ditto;
                    for (;;) {
                        while (at < text.size() &&
                               (blank(text[at]) || text[at] == ','))
                            ++at;
                        if (at >= text.size() || at > shut || text[at] != '[')
                            break;
                        size_t close = at + 1;
                        while (close < shut && text[close] != ']') ++close;
                        if (close >= shut) break;
                        std::vector<double> one;
                        size_t from = at + 1;
                        for (;;) {
                            const size_t comma = text.find(',', from);
                            const std::string row =
                                comma == std::string::npos || comma > close
                                    ? text.substr(from, close - from)
                                    : text.substr(from, comma - from);
                            const std::string cut = trimmed(row);
                            if (!cut.empty()) one.push_back(
                                std::strtod(cut.c_str(), nullptr));
                            if (comma == std::string::npos || comma > close)
                                break;
                            from = comma + 1;
                        }
                        rows.push_back(one);
                        at = close + 1;
                    }
                    i = shut + 1;
                } else {
                    size_t shut = i + 1;
                    while (shut < text.size() && text[shut] != ']') ++shut;
                    if (shut >= text.size()) break;
                    size_t from = i + 1;
                    for (;;) {
                        const size_t comma = text.find(',', from);
                        const std::string one =
                            comma == std::string::npos || comma > shut
                                ? text.substr(from, shut - from)
                                : text.substr(from, comma - from);
                        const std::string cut = trimmed(one);
                        if (!cut.empty())
                            ns.push_back(std::strtod(cut.c_str(), nullptr));
                        if (comma == std::string::npos || comma > shut) break;
                        from = comma + 1;
                    }
                    i = shut + 1;
                }
            } else if (i < text.size() && (text[i] == '\'' || text[i] == '"')) {
                skip_quoted(i);
            } else {
                size_t end = i;
                while (end < text.size() && text[end] != ',' && text[end] != '}' &&
                       !blank(text[end]))
                    ++end;
                const std::string cut = trimmed(text.substr(i, end - i));
                // A bare true or false - the plain words a hand would
                // sooner write than a number - stand for one and nought.
                const std::string cut_l = lowered(cut);
                if (cut_l == "true")
                    ns.push_back(1.0);
                else if (cut_l == "false")
                    ns.push_back(0.0);
                else if (!cut.empty())
                    ns.push_back(std::strtod(cut.c_str(), nullptr));
                i = end;
            }
            ++keys_read;
            const std::string key_l = lowered(key);
            // The sites the map names its zombie fronts at, site by
            // site: a pair names a cell, a triple names the ground
            // layer the site stands on besides. The world holds ten
            // sites at most - the first ten stand.
            if (key_l == "zombie_spawn_position" && !rows.empty()) {
                for (const std::vector<double>& row : rows) {
                    if (row.size() < 2) continue;
                    if (map_spawn_x.size() >=
                        static_cast<size_t>(horde::Config::kSpawnSites))
                        break;
                    map_spawn_x.push_back(static_cast<int>(row[0]));
                    map_spawn_y.push_back(static_cast<int>(row[1]));
                    map_spawn_z.push_back(row.size() >= 3
                                             ? static_cast<int>(row[2]) : -1);
                }
            } else if ((key_l == "core_position" || key_l == "core") &&
                       ns.size() >= 2) {
                map_core_x = static_cast<int>(ns[0]);
                map_core_y = static_cast<int>(ns[1]);
                if (ns.size() >= 3) map_core_z = static_cast<int>(ns[2]);
            } else if (key_l == "zombie_debug" && !ns.empty()) {
                map_probe = ns[0] >= 0.5 ? 1 : 0;
            }
        }
        // A dict that closes early - one stray sign and the rest of it
        // dies unread - says so here, loud: the half the reader kept
        // would pass for settings otherwise, and the quiet loss takes a
        // whole session of field logs to find.
        const bool closed_early = i < text.size() && text[i] != '}';
        if (closed_early)
            log("map settings: the extensions dict closed early: "
                "%d keys stood",
                keys_read);
        if (!map_spawn_x.empty())
            log("map settings: %d zombie spawn sites named",
                static_cast<int>(map_spawn_x.size()));
        if (map_core_x >= 0 && map_core_z >= 0)
            log("map settings: core at %d, %d, foot layer %d",
                map_core_x, map_core_y, map_core_z);
        else if (map_core_x >= 0)
            log("map settings: core at %d, %d", map_core_x, map_core_y);
        else
            log("map settings: no core_position; the settings' own cell stands");
        if (map_probe)
            log("map settings: the zombie debug probe speaks for the pinned");
    }
    bool aim_mode() const { return cfg.mode == training::Mode::Aim; }
    bool custom_map() const override { return !cfg.map_file.empty(); }
    bool tower_defense_mode() const {
        return cfg.mode == training::Mode::TowerDefense;
    }
    // Ztalkah: the loot mode. No waves and no course; a player spawns
    // empty-handed in the starting zone.
    bool ztalkah_mode() const {
        return cfg.mode == training::Mode::Ztalkah;
    }
    // The modes that play one of the roster's whole maps: the tower
    // defense and the loot mode share the maps the menu offers.
    bool map_mode() const {
        return tower_defense_mode() || ztalkah_mode();
    }
    // The war lets no stock run out: rounds, grenades and bricks are
    // refilled without a word (the range restocks its own, with one).
    // The waves are what make a war of the world.
    bool stock_is_endless() const { return waves != nullptr; }
    // The spawn sites the map settings list, when they list any (the
    // zombie_spawn_position key): the fronts come from these cells, in
    // the order the file lists them, and no site is added beyond them.
    std::vector<int> map_spawn_x, map_spawn_y, map_spawn_z;
    void serve_maps() {
        if (job_running && job_done.load()) {
            map_job.join();
            job_running = false;
            map_cache = job_result;
            cache_rev = job_rev;
        }
        bool waiting = false;
        for (auto& pp : players) {
            if (!pp || !pp->loading || pp->map_data) continue;
            if (map_cache && cache_rev >= pp->need_rev) start_map(*pp);
            else waiting = true;
        }
        if (!waiting || job_running) return;
        if (!snapshot) snapshot = std::make_unique<VoxelMap>();
        *snapshot = map;
        job_rev = map_rev;
        job_done = false;
        job_running = true;
        map_job = std::thread([this]() {
            job_result = std::make_shared<const std::vector<uint8_t>>(snapshot->save_compressed());
            job_done = true;
        });
    }
    void start_map(Player& p) {
        p.map_data = map_cache;
        p.map_off = 0;
        ByteWriter start;
        start.write_u8(static_cast<uint8_t>(PacketId::MapStart));
        start.write_u32(static_cast<uint32_t>(p.map_data->size()));
        send(p, start);
    }
    void touched(const std::vector<Cell>& cells, bool solid) override {
        for (const Cell& c : cells) phys_map.set_block(c.x, c.y, c.z, solid);
        if (cells.empty()) return;
        ++map_rev;
        if (horde) horde->on_map_edited();   // the field follows every edit
        // Loot boxes follow their own ground: dug from under, a box
        // falls to whatever the map keeps below it.
        if (containers) containers->settle();
    }

    // pyspades get_random_location: a land column in the box, on its top.
    Vec3 random_location(int x1, int y1, int x2, int y2) {
        int x, y;
        map.random_point(x1, y1, x2, y2, rng, x, y);
        return Vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(map.get_z(x, y))};
    }

    // --- StateData --------------------------------------------------------
    // Territory control with no territories: the course has nothing to
    // capture, so it is never won. The horde is capture the flag, with
    // nothing to capture: team 0's flag stands for the core, and the
    // server never picks an intel up, so it stands there the whole game.
    // The client draws an intel - Models/MapObjects/Intel.kv6 - at the
    // flag's place, which is what the core is drawn as.
    ByteWriter state_data(int player_id) {
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::StateData));
        bw.write_u8(static_cast<uint8_t>(player_id));
        write_color(bw, fog);
        write_color(bw, team_color[0]);
        write_color(bw, team_color[1]);
        bw.write_fixed_string("Blue", 10);
        bw.write_fixed_string(zombies ? "Zombies" : "Green", 10);
        if (zone) {
            bw.write_u8(0);                    // Capture the Flag
            bw.write_u8(0);                    // captures: team 0
            bw.write_u8(0);                    // captures: the horde
            bw.write_u8(10);                   // captures to win: never reached
            bw.write_u8(0);                    // nobody holds an intel
            bw.write_vec(zone->core_intel_pos());    // team 0's flag: the core
            bw.write_vec(zone->under_core());        // team 1's flag, buried
            bw.write_vec(zone->core_base_pos());    // team 0's base: the tent
            bw.write_vec(zone->under_core());        // team 1's base, buried
        } else {
            bw.write_u8(1);
            bw.write_u8(0);
        }
        for (size_t i = 0; i < 16; ++i)
            for (int k = 0; k < 13; ++k) bw.write_u8(0);
        return bw;
    }

    // --- connecting -------------------------------------------------------
    void on_connect(ENetPeer* peer, uint32_t version) {
        if (version != proto::PROTOCOL_VERSION) {
            enet_peer_disconnect(peer, kErrorWrongVersion);
            return;
        }
        int id = -1;
        int count = 0;
        for (int i = 0; i < kSlots; ++i) {
            if (players[i]) ++count;
            else if (id < 0) id = i;
        }
        if (id < 0 || count >= cfg.max_players + bot_count) {
            enet_peer_disconnect(peer, kErrorFull);
            return;
        }
        // ENet's packet throttle drops unreliable packets when the round trip
        // grows, which is a guess about a congested internet link. On
        // loopback it only makes things worse: a deceleration of zero holds the
        // throttle open, and ENet passes the setting to the client's end too.
        enet_peer_throttle_configure(peer, ENET_PEER_PACKET_THROTTLE_INTERVAL,
                                     ENET_PEER_PACKET_THROTTLE_SCALE, 0);
        peer->packetThrottle = ENET_PEER_PACKET_THROTTLE_SCALE;
        auto p = std::make_unique<Player>();
        p->peer = peer;
        p->id = id;
        p->loading = true;
        peer->data = p.get();
        // What arrives after the map: everybody already here, then the state.
        for (auto& o : players) {
            if (!o || !o->named) continue;
            ByteWriter bw;
            bw.write_u8(static_cast<uint8_t>(PacketId::ExistingPlayer));
            bw.write_u8(static_cast<uint8_t>(o->id));
            bw.write_u8(static_cast<uint8_t>(static_cast<int8_t>(o->team)));
            bw.write_u8(static_cast<uint8_t>(o->weapon));
            bw.write_u8(static_cast<uint8_t>(o->tool));
            bw.write_u32(static_cast<uint32_t>(o->kills));
            write_color(bw, o->color);
            bw.write_cstring(o->name);
            p->saved.push_back(bw.data);
        }
        p->saved.push_back(state_data(id).data);
        p->need_rev = map_rev;
        players[id] = std::move(p);
        features.join(*this, id);
        Player& pr = *players[id];
        // MapStart goes first, before anything but the handshake; it waits for
        // a map at least as new as this moment (serve_maps).
        if (map_cache && cache_rev >= pr.need_rev) start_map(pr);
        send_handshake(pr);
        log("player #%d connecting", id);
    }
    void send_handshake(Player& p) {
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::VersionHandshakeInit));
        bw.write_u32(42);
        send(p, bw);
    }
    // Map chunks this pass may still send, across every joining player.
    int chunk_budget = 0;
    void continue_map(Player& p) {
        if (!p.loading || !p.map_data) return;
        // Loopback has no loss and no queue worth speaking of: keep a few
        // hundred KB in flight and the whole map is over in well under a
        // second, where pyspades' ten chunks a frame take several.
        int sent = 0;
        while (p.map_off < p.map_data->size() && sent < 32 && chunk_budget > 0 &&
               p.peer->reliableDataInTransit < 512 * 1024) {
            --chunk_budget;
            const size_t n = std::min(kMapChunk, p.map_data->size() - p.map_off);
            ByteWriter bw;
            bw.write_u8(static_cast<uint8_t>(PacketId::MapChunk));
            bw.write_bytes(p.map_data->data() + p.map_off, n);
            send(p, bw);
            p.map_off += n;
            ++sent;
        }
        if (p.map_off < p.map_data->size()) return;
        p.map_data.reset();
        p.loading = false;
        for (auto& d : p.saved) {
            ENetPacket* pkt = enet_packet_create(d.data(), d.size(), ENET_PACKET_FLAG_RELIABLE);
            enet_peer_send(p.peer, 0, pkt);
        }
        p.saved.clear();
        // The store's own word, now that the client is in the world and can
        // hear it: a store that only arrived on the next five-second
        // refresh would leave the store's button hidden for five seconds
        // after the map was drawn.
        if (shop) shop->store_state_send();
    }

    void on_disconnect(Player& p) {
        if (p.named) {
            ByteWriter bw;
            bw.write_u8(static_cast<uint8_t>(PacketId::PlayerLeft));
            bw.write_u8(static_cast<uint8_t>(p.id));
            broadcast(bw, true, p.id);
            log("%s left", p.name.c_str());
        }
        players[p.id].reset();
    }

    // --- a player's life --------------------------------------------------
    void set_weapon(Player& p, int weapon) override {
        p.weapon = std::min(std::max(weapon, 0), 2);
        p.gun = Gun{};
        p.gun.type = p.weapon;
        p.gun.tier = gun_tier(p, p.weapon);
        p.gun.reset();
    }

    void refill(Player& p) {
        p.hp = 100;
        // Ztalkah: a player spawns empty-handed. The gun, its rounds,
        // the grenades and the bricks are all loot's to give.
        if (ztalkah_mode()) {
            p.grenades = 0;
            p.blocks = 0;
            p.gun.ammo = 0;
            p.gun.stock = 0;
            return;
        }
        p.grenades = grenade_allowance(p);
        p.blocks = 50;
        p.gun.restock();
    }

    // The gun's own two counts, told to its owner alone: the clip it
    // holds and the reserve behind it, the same word a finished reload
    // speaks, which the owner reads as a plain resync when no reload of
    // theirs is playing. Each count is a byte on the wire, so a reserve
    // past 255 is said as 255.
    void send_gun_state(Player& p) override {
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::WeaponReload));
        bw.write_u8(static_cast<uint8_t>(p.id));
        bw.write_u8(static_cast<uint8_t>(std::max(0, p.gun.ammo)));
        const int reserve = std::min(255, std::max(0, p.gun.stock));
        bw.write_u8(static_cast<uint8_t>(reserve));
        send(p, bw);
    }

    // Training never runs out: a person nearly out of reserve ammo, grenades or
    // blocks is given more (Restock: health, grenades, blocks and reserve to
    // full on the client too). Only when nearly out, since a restock plays its
    // sound; not in the middle of a reload, which carries on with what it had.
    void keep_stocked(Player& p) {
        // Ztalkah: the loot alone feeds. The keeper would fill the
        // client's pouch with fifty bricks, three grenades and a
        // full reserve the mode never gave, over and over - so the
        // keeper keeps out of the loot's way, core and all.
        if (ztalkah_mode()) return;
        core_mend(p);
        // The war hands its grenades out by the wave alone and keeps no
        // nurse on the field: the range restocks its own, the war does not.
        if (stock_is_endless()) return;
        if (!p.peer || !p.alive || p.aim_bot || p.zombie || p.gun.reloading) return;
        const bool low = p.gun.stock <= p.gun.spec().clip || p.grenades <= 0 || p.blocks <= 10;
        if (!low || world_time - p.last_restock < 1.5) return;
        p.last_restock = world_time;
        refill(p);
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::Restock));
        bw.write_u8(static_cast<uint8_t>(p.id));
        send(p, bw);
    }

    // The core restocks a defender standing at it: health, grenades,
    // blocks and reserve to full, with the restock's green flash, at most
    // every kCoreMendGap seconds and only when something is short.
    void core_mend(Player& p) {
        constexpr double kCoreMendGap = 1.5;
        if (!zone || !horde) return;
        if (!p.peer || !p.alive || p.zombie || p.aim_bot || p.team != kPeople ||
            p.spectator() || !p.playing() || p.gun.reloading)
            return;
        const int cx = static_cast<int>(std::floor(p.body.pos.x));
        const int cy = static_cast<int>(std::floor(p.body.pos.y));
        const int fz = static_cast<int>(std::floor(p.body.pos.z + 2.25f));
        if (!horde->near_core(cx, cy, 3) || fz <= zone->core_ground_z - 3 ||
            fz > zone->core_ground_z + 1)
            return;
        const bool wanting = p.hp < 100 || p.grenades < grenade_allowance(p) ||
                             p.blocks < 50 || p.gun.stock <= p.gun.spec().clip;
        if (!wanting || world_time - p.last_restock < kCoreMendGap) return;
        p.last_restock = world_time;
        refill(p);
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::Restock));
        bw.write_u8(static_cast<uint8_t>(p.id));
        send(p, bw);
    }

    // A defender's spawn in the tower defense: a random cell on a ring
    // around the core, kept 30 blocks off any living zombie. The ring starts
    // 50 out and widens by 25 (16 tries a ring) up to 600; with no clean
    // cell anywhere, the core itself.
    Vec3 defender_spawn() {
        constexpr float kSpawnKeep = 30.0F;
        constexpr float kSpawnRing = 50.0F;
        constexpr int kSpawnRolls = 16;
        for (float radius = kSpawnRing; radius < 600.0F; radius += 25.0F) {
            const int reach = static_cast<int>(radius);
            const int x1 = std::max(0, horde_cfg.core_x - reach);
            const int y1 = std::max(0, horde_cfg.core_y - reach);
            const int x2 = std::min(511, horde_cfg.core_x + reach);
            const int y2 = std::min(511, horde_cfg.core_y + reach);
            for (int roll = 0; roll < kSpawnRolls; ++roll) {
                const Vec3 at = random_location(x1, y1, x2, y2);
                bool clean = true;
                for (auto& z : players) {
                    if (!z || !z->alive || !z->zombie) continue;
                    const float dx = z->body.pos.x - at.x;
                    const float dy = z->body.pos.y - at.y;
                    if (dx * dx + dy * dy < kSpawnKeep * kSpawnKeep) {
                        clean = false;
                        break;
                    }
                }
                if (clean) return at;
            }
        }
        return random_location(horde_cfg.core_x - 2, horde_cfg.core_y - 2,
                               horde_cfg.core_x + 3, horde_cfg.core_y + 3);
    }

    // A target on its lane of the range, a person at the start.
    Vec3 spawn_location(Player& p) {
        if (p.zombie && p.has_spawn_at) return p.spawn_at;
        if (p.aim_bot && p.has_spawn_at) return p.spawn_at;
        // Ztalkah's starting zone: a cell of land around the zone's
        // centre, the same ground everyone spawns from.
        if (ztalkah_mode() && !p.zombie) {
            const int r = training::kZtalkahSpawnRadius;
            const int x1 = std::max(1, training::kZtalkahSpawnX - r);
            const int y1 = std::max(1, training::kZtalkahSpawnY - r);
            const int x2 = std::min(510, training::kZtalkahSpawnX + r);
            const int y2 = std::min(510, training::kZtalkahSpawnY + r);
            return random_location(x1, y1, x2, y2);
        }
        if (zone) {
            if (!p.zombie) return defender_spawn();
            return random_location(horde_cfg.core_x - 2, horde_cfg.core_y - 2,
                                   horde_cfg.core_x + 3, horde_cfg.core_y + 3);
        }
        if (aim_mode() && !p.aim_bot)
            return Vec3{static_cast<float>(training::kAimSpawnX), static_cast<float>(training::kAimSpawnY),
                        static_cast<float>(map.get_z(training::kAimSpawnX, training::kAimSpawnY))};
        if (p.lane >= 0) {
            const int x = training::kLaneX[p.lane];
            return Vec3{static_cast<float>(x), 256.0f, static_cast<float>(map.get_z(x, 256))};
        }
        return random_location(training::kSpawnX - 2, training::kSpawnY - 2, training::kSpawnX + 3,
                               training::kSpawnY + 3);
    }

    void spawn(Player& p) override {
        p.respawn_at = -1;
        if (p.team == -2) return;
        // The purse opens once: the first rise of a person - never a
        // walker, never a range target - is where the opening hand of
        // the economy lands.
        if (econ && p.playing() && !p.zombie &&
            econ->open(p.id))
            system_chat(std::to_string(purse(p)) + " Zedcreds in hand.", p.id);
        // The ladder's free dresses (the Shop) and the like.
        features.spawn(*this, p.id);
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::CreatePlayer));
        bw.write_u8(static_cast<uint8_t>(p.id));
        bw.write_u8(static_cast<uint8_t>(p.weapon));
        bw.write_u8(static_cast<uint8_t>(static_cast<int8_t>(p.team)));
        if (!p.spectator()) {
            Vec3 at = spawn_location(p);
            at.x += 0.5f;
            at.y += 0.5f;
            at.z -= 2.4f;
            p.body = physics::Body{};
            p.body.pos = at;
            p.body.eye = at;
            p.body.ori = Vec3{p.team == 0 ? 1.0f : -1.0f, 0, 0};
            p.input = physics::Input{};
            p.net_input = 0;
            p.swing_shown = false;
            p.stuck_at = -1.0;
            p.stuck_ref = p.body.pos;
            p.spade_at = -1e9;   // a fresh rise owes no workgate
            p.foot_dist = -1;
            p.stall_windows = 0;
            p.dig_watch_at = -1.0;
            p.detour_at = -1.0;
            p.hurt_at = -1.0;   // a fresh spawn starts without the blink
            p.alive = true;
            p.tool = kToolWeapon;
            // The walker never fires a shot, and Ztalkah's player
            // spawns with bare hands: the gun and the spade alike
            // are loot's to give.
            if (p.zombie) p.tool = kToolSpade;
            if (ztalkah_mode()) p.tool = kToolFists;
            p.gun.type = p.weapon;
            p.gun.tier = gun_tier(p, p.weapon);
            // A fresh rise owes nothing to the armory: a worn gun
            // is loot's to give again.
            p.gun.armory = -1;
            p.gun.reset();
            refill(p);
            bw.write_vec(at);
        } else {
            p.alive = false;
            bw.write_vec(Vec3{0, 0, 0});
        }
        bw.write_cstring(p.name);
        broadcast(bw, true);
        // Ztalkah: death costs everything the loot gave. The risen
        // body stands bare - the pockets empty, the tier back at
        // the first backpack, the spade and the armor gone - and
        // the inventory word that follows the CreatePlayer one
        // tells the client so.
        if (ztalkah_mode() && containers) containers->reset_player(p.id);
        // The slot remembers a face: whoever is no walker stands
        // where one may have stood, and a client that was told a
        // face for the slot still draws it. So the team word is
        // said at their every spawn - the word erases the held
        // face, and the usual parts draw them again.
        if (!p.zombie) {
            ByteWriter outfits_bytes;
            proto::write_set_outfit(outfits_bytes,
                                    static_cast<uint8_t>(p.id),
                                    static_cast<uint8_t>(255));
            for (auto& c : players) {
                if (!c || !c->ext_outfit || c->zombie || c->aim_bot)
                    continue;
                if (c->loading) c->saved.push_back(outfits_bytes.data);
                else send(*c, outfits_bytes);
            }
        }
        if (!p.client_info) send_handshake(p);
        p.appeared_at = world_time;
        if (p.aim_bot) {
            p.home_y = p.body.pos.y;
            p.strafe_until = 0;
            if (cfg.highlight_targets) send_mark(p);
        } else if (p.zombie) {
            p.walk_ref = p.body.pos;
            p.walk_ref_at = world_time;
            p.foot_dist = -1;
            p.stall_windows = 0;
            // Its hands, not a gun: a spade, drawn by the grunts' Tool model.
            ByteWriter tool;
            tool.write_u8(static_cast<uint8_t>(PacketId::SetTool));
            tool.write_u8(static_cast<uint8_t>(p.id));
            tool.write_u8(static_cast<uint8_t>(kToolSpade));
            broadcast(tool, true);
            // A brute stands out of the crowd from the door, its
            // silhouette flared the colour of its skin - and the mark
            // dies with the body, the slot free for the next walker.
            if (p.brute >= 0 && zombies)
                send_mark(p, feature::Zombies::brute_flare(p.brute), 1);
        } else if (ztalkah_mode()) {
            // The risen player stands with the bare fists - death
            // took the gun, the spade and the armor, and a box
            // fills the hands again. Everyone, the spawned one
            // first, is told so: the bare hands draw the arms
            // alone.
            p.tool = kToolFists;
            ByteWriter tool;
            tool.write_u8(static_cast<uint8_t>(PacketId::SetTool));
            tool.write_u8(static_cast<uint8_t>(p.id));
            tool.write_u8(static_cast<uint8_t>(kToolFists));
            broadcast(tool, true);
        }
    }

    float respawn_seconds(const Player& p) const {
        if (p.aim_bot) return static_cast<float>(p.respawn_delay);
        return p.lane >= 0 ? kTargetRespawn : cfg.respawn_sec;
    }
    void schedule_respawn(Player& p) {
        if (p.respawn_at < 0) p.respawn_at = world_time + respawn_seconds(p);
    }

    void kill(Player& p, Player* by, int kill_type) override {
        if (!p.alive) return;
        if (p.zombie && horde && zombies) zombies->fallen(p, by);
        if (p.aim_bot) {
            if (by && !by->aim_bot && aim.phase == training::AimPhase::Running) {
                aim.kills += 1;
                aim.ttk_sum += static_cast<float>(world_time - p.appeared_at);
                aim.ttk_count += 1;
            }
            place_aim_bot(p, true);
        }
        p.alive = false;
        p.hp = 0;
        p.gun.reset();
        p.lamp = false; // every client puts it out on the Kill Action
        float delay = respawn_seconds(p);
        if (p.zombie) delay = 2.0f;   // its slot is freed, not a respawn
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::KillAction));
        bw.write_u8(static_cast<uint8_t>(p.id));
        bw.write_u8(static_cast<uint8_t>(by ? by->id : p.id));
        bw.write_u8(static_cast<uint8_t>(kill_type));
        bw.write_u8(static_cast<uint8_t>(std::min(255, static_cast<int>(delay) + 1)));
        broadcast(bw, true);
        if (by && by != &p) by->kills += 1;
        // A boomer dies as it lived: loudly. Any road out of the
        // world ends in the burst, the shot as much as the wick.
        if (zombies && p.zombie && p.brute == kBoomer)
            zombies->boom_blast(p);
        if (p.zombie) {
            p.respawn_at = -1;
            p.free_slot_at = world_time + delay;
        } else {
            p.respawn_at = world_time + delay;
        }
    }

    void set_hp(Player& p, int value, Player* by, int kill_type, const Vec3* source) override {
        // The tank's hide: each hurt leaves it standing a share of
        // itself, and the rounds a volley pays whole come a tenth at a
        // time, gathering on the hide until a whole rounds off. A heal
        // reads the other way and rides through untouched.
        // A defender just hurt takes no more for kInvulnTime.
        if (value < p.hp && !p.zombie && p.team == kPeople) {
            if (p.hurt_at >= 0.0 && world_time - p.hurt_at < kInvulnTime) return;
            p.hurt_at = world_time;
        }
        if (zombies) value = zombies->tank_hide(p, value);
        p.hp = std::max(0, std::min(100, value));
        if (p.hp <= 0) {
            kill(p, by, kill_type);
            return;
        }
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::SetHP));
        bw.write_u8(static_cast<uint8_t>(p.hp));
        bw.write_u8(kill_type == kFallKill ? 0 : 1);
        Vec3 src{0, 0, 0};
        if (source) src = *source;
        else if (by && by != &p) src = by->body.pos;
        bw.write_vec(src);
        send(p, bw);
    }

    void hit(Player& victim, int amount, Player* by, int kill_type) override {
        if (!victim.alive) return;
        if (by && by != &victim && by->team == victim.team) return;
        set_hp(victim, victim.hp - amount, by, kill_type, nullptr);
    }

    // --- the range's targets ----------------------------------------------
    // The server's own players, with no connection behind them: they walk a
    // line and fall over, which needs no AI.
    void add_targets() {
        for (int lane = 0; lane < training::kLaneCount; ++lane) {
            int id = -1;
            for (int i = 0; i < kSlots && id < 0; ++i)
                if (!players[i]) id = i;
            if (id < 0) return;
            auto p = std::make_unique<Player>();
            p->id = id;
            p->named = true;
            p->name = "Target " + std::to_string(lane + 1);
            p->team = kTargets;
            p->lane = lane;
            p->client_info = true; // nobody to send a handshake to
            players[id] = std::move(p);
            features.join(*this, id);
            spawn(*players[id]);
        }
    }
    // Across the corridor and back: face the end it is going to and walk.
    void steer_target(Player& p) {
        auto end = [&] { return p.to_far ? training::kLaneY1 : training::kLaneY0; };
        if (std::fabs(p.body.pos.y - end()) < 0.75f) p.to_far = !p.to_far;
        p.body.ori = Vec3{0.0f, end() > p.body.pos.y ? 1.0f : -1.0f, 0.0f};
        p.input = physics::Input{};
        p.input.mf = true;
    }

    // --- the aim scenarios --------------------------------------------------
    Player* person() {
        for (auto& pp : players)
            if (pp && pp->peer && pp->playing()) return pp.get();
        return nullptr;
    }
    int bots_for(training::Scenario sc) const {
        switch (sc) {
            case training::Scenario::Gridshot: return 3;
            case training::Scenario::Flick: return 1;
            case training::Scenario::Tracking: return 1;
            case training::Scenario::StrafeDuel: return 2;
            case training::Scenario::LongRange: return training::kFarLaneCount;
            default: return 1;
        }
    }
    void add_aim_bots() {
        const int n = bots_for(cfg.scenario);
        for (int k = 0; k < n; ++k) {
            int id = -1;
            for (int i = 0; i < kSlots && id < 0; ++i)
                if (!players[i]) id = i;
            if (id < 0) return;
            auto p = std::make_unique<Player>();
            p->id = id;
            p->named = true;
            p->name = "Target " + std::to_string(k + 1);
            p->team = kTargets;
            p->aim_bot = true;
            if (cfg.scenario == training::Scenario::LongRange) p->far_lane = k;
            p->client_info = true;
            players[id] = std::move(p);
            features.join(*this, id);
            ++bot_count;
            place_aim_bot(*players[id], false);
            spawn(*players[id]);
        }
    }
    // A ground voxel at `x`, `y` in the arena, kept off its walls.
    Vec3 arena_ground(float fx, float fy) {
        const int x = std::min(std::max(static_cast<int>(fx), training::kArenaX0 + 2), training::kArenaX1 - 2);
        const int y = std::min(std::max(static_cast<int>(fy), training::kArenaY0 + 2), training::kArenaY1 - 2);
        return Vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(map.get_z(x, y))};
    }
    // Somewhere around the player's spot: `deg` either side of straight ahead,
    // between `d0` and `d1` blocks out.
    Vec3 arena_arc(float deg, float d0, float d1) {
        const float a = uniform(-deg, deg) * 3.14159265f / 180.0f, d = uniform(d0, d1);
        return arena_ground(training::kAimSpawnX + std::cos(a) * d, training::kAimSpawnY + std::sin(a) * d);
    }
    bool clear_of_bots(const Player& self, const Vec3& at, float gap) {
        for (auto& pp : players) {
            if (!pp || pp.get() == &self || !pp->aim_bot || !pp->alive) continue;
            if (std::fabs(pp->body.pos.x - at.x) < gap && std::fabs(pp->body.pos.y - at.y) < gap) return false;
        }
        return true;
    }
    // Where an aim target comes back, and after how long; `pinged` sends the
    // spot ahead of it in Flick.
    void place_aim_bot(Player& p, bool pinged) {
        using training::Scenario;
        Vec3 at{};
        double delay = 0.0;
        for (int tries = 0; tries < 20; ++tries) {
            switch (cfg.scenario) {
                case Scenario::Gridshot: {
                    const int st = std::uniform_int_distribution<int>(0, training::kStandCount - 1)(rng);
                    at = arena_ground(uniform(training::kStandX[st] + 1.0f,
                                              training::kStandX[st] + training::kStandDepth - 1.0f),
                                      uniform(training::kStandY0 + 1.0f, training::kStandY1 - 1.0f));
                    break;
                }
                case Scenario::Flick: at = arena_arc(70.0f, 10.0f, 32.0f); break;
                case Scenario::Tracking: at = arena_ground(training::kAimSpawnX + 20.0f, training::kAimSpawnY); break;
                case Scenario::StrafeDuel: at = arena_arc(45.0f, 15.0f, 35.0f); break;
                case Scenario::LongRange:
                    at = arena_ground(static_cast<float>(training::kFarLaneX[std::max(0, p.far_lane)]),
                                      uniform(training::kFarLaneY0, training::kFarLaneY1));
                    break;
                default: at = arena_arc(45.0f, 15.0f, 30.0f); break;
            }
            if (clear_of_bots(p, at, 3.0f)) break;
        }
        switch (cfg.scenario) {
            case Scenario::Gridshot: delay = 0.0; break;
            case Scenario::Flick: delay = uniform(0.35f, 0.7f); break;
            case Scenario::StrafeDuel: delay = 0.6; break;
            case Scenario::LongRange: delay = 1.0; break;
            default: delay = 0.5; break;
        }
        p.spawn_at = at;
        p.has_spawn_at = true;
        p.respawn_delay = delay;
        if (pinged && cfg.scenario == Scenario::Flick)
            send_ping(Vec3{at.x + 0.5f, at.y + 0.5f, at.z - 1.5f}, static_cast<float>(delay) + 0.2f, 0xFF9020, "");
    }
    // The aim targets' own minds: still, strafing and jumping, or walking.
    void steer_aim_bot(Player& p) {
        using training::Scenario;
        p.input = physics::Input{};
        const Player* who = person();
        // Facing the player, always.
        if (who) {
            float dx = who->body.pos.x - p.body.pos.x, dy = who->body.pos.y - p.body.pos.y;
            const float l = std::sqrt(dx * dx + dy * dy);
            if (l > 1e-3f) p.body.ori = Vec3{dx / l, dy / l, 0.0f};
        }
        switch (cfg.scenario) {
            case Scenario::Tracking:
            case Scenario::StrafeDuel: {
                if (world_time >= p.strafe_until) {
                    const float stop = cfg.scenario == Scenario::StrafeDuel ? 0.3f : 0.1f;
                    p.strafe = uniform(0.0f, 1.0f) < stop ? 0 : (uniform(0.0f, 1.0f) < 0.5f ? -1 : 1);
                    p.strafe_until = world_time + uniform(0.35f, 1.4f);
                }
                // Back towards where it started when it strays too far: whichever
                // way it steps, turned round if that takes it further out.
                const float off = p.body.pos.y - p.home_y;
                // Judged now and then, as a turn takes the body a moment.
                if (std::fabs(off) > 9.0f && world_time >= p.recover_at) {
                    if (p.strafe == 0) p.strafe = 1;
                    else if ((off > 0.0f) == (p.body.vel.y > 0.0f)) p.strafe = -p.strafe;
                    p.strafe_until = world_time + 0.6;
                    p.recover_at = world_time + 0.4;
                }
                p.input.ml = p.strafe < 0;
                p.input.mr = p.strafe > 0;
                if (world_time >= p.next_jump) {
                    p.input.jump = p.body.vel.z >= 0 && p.body.vel.z < 0.017f;
                    p.next_jump = world_time + uniform(1.5f, 4.0f);
                }
                break;
            }
            case Scenario::LongRange: {
                const float end = p.to_far ? training::kFarLaneY1 : training::kFarLaneY0;
                if (std::fabs(p.body.pos.y - end) < 0.75f) p.to_far = !p.to_far;
                p.body.ori = Vec3{0.0f, end > p.body.pos.y ? 1.0f : -1.0f, 0.0f};
                p.input.mf = true;
                break;
            }
            default: break;  // still
        }
    }
    // when it has none.
    std::string score_name_of() const {
        const std::string& own = !cfg.map_name.empty() ? cfg.map_name : cfg.map_file;
        return feature::ScoreBook::name_of(
            own, cfg.map_data.empty() ? "TheCourse" : "Termina_FieldsTD");
    }
    // The cheat words, /dosh and /clearwave, shut the run out of the book.
    void foul_score() {
        if (scores) scores->foul(*this);
    }

    // /dosh: a fistful of Zedcreds out of thin air - at the price the
    // foul above puts on the run it reaches into.
    void dosh_command(Player& p, const std::string& text) {
        const long give = std::strtol(text.c_str() + 5, nullptr, 10);
        if (give <= 0 || give > 100000) {
            system_chat("The dosh reads nothing: /dosh 50", p.id);
            return;
        }
        earn_zc(p, give);
        char said[96];
        std::snprintf(said, sizeof said, "%ld more Zedcreds in hand.",
                      give);
        system_chat(said, p.id);
        foul_score();
    }

    // towerdefense.toml beside the server, seen again at every start of
    // a tower defense world: sections under [brackets], `key = value`
    // lines, values a number or a list of numbers in brackets, comments
    // from # or ; to the end of the line. Unknown keys and sections are
    // skipped, a malformed line is skipped, and no file at all changes
    // nothing: the defaults are the game as the fork always played it.
    void load_turrets_tuning() {
        if (cfg.tuning_toml.empty()) {
            log("no towerdefense.toml found: the guns stand "
                "on their own defaults");
            return;
        }
        // The file is read once; each feature takes its own sections and
        // says its summary line, in this order.
        const feature::Toml toml = feature::Toml::parse(cfg.tuning_toml);
        sentries->load_tuning(toml);
        econ->load_tuning(toml, *this);
        shop->load_tuning(toml);
        zombies->load_tuning(toml);
    }

    // The tower defense is these features and nothing else: the order they
    // are added in is the order of their hooks - a tick's words to the
    // clients (the guns, the core, then the store), the chat lines, a
    // spawn's - so a feature that must follow another is added after it.
    // Another mode adds the ones it wants, in an order of its own.
    void add_tower_defense_features() {
        // The money, the record book the game keeps for it, the sentry
        // guns and the core.
        econ = &features.add<feature::Economy>();
        scores = &features.add<feature::ScoreBook>(score_name_of());
        scores->read = cfg.read_scores;
        scores->write = cfg.write_scores;
        // The guns before the core: each tick they say their word to
        // the clients in this order.
        sentries = &features.add<feature::Turrets>(*this);
        zone = &features.add<feature::ObjectiveZone>(*this);
        // The store last of those: its word to the clients follows the guns'
        // and the core's each tick.
        shop = &features.add<feature::Shop>(*this);
        waves = &features.add<feature::Waves>(*this);
        zombies = &features.add<feature::Zombies>(*this);
        // The ball last: its beat follows the horde's and the guns'.
        bosses = &features.add<feature::Bosses>(*this);
        // The host's own word for the guns' tables, when it wrote one:
        // towerdefense.toml in the directory the server runs in, seen
        // again at every start of a tower defense world.
        load_turrets_tuning();
        // The store's words for its prices, from the same file the pak
        // ships: what the shelf says is what the purse pays.
        shop->load_store_items_txt(cfg.store_items);
    }

    // Ztalkah's own feature: the loot containers. The config comes
    // the tower defense's way - the game reads stalkah.toml through
    // its file manager and the world only carries the text; with no
    // file at all the placeholders stand on their own defaults.
    void add_ztalkah_features() {
        containers = &features.add<feature::Containers>(*this);
        // The models' voxel sizes come the same way: the game read
        // the kv6 headers, and the server places the boxes on its
        // own map with them.
        containers->load_sizes(std::move(cfg.model_sizes));
        if (cfg.stalkah_toml.empty()) {
            log("no stalkah.toml found: the containers stand on their own defaults");
            return;
        }
        containers->load_tuning(feature::Toml::parse(cfg.stalkah_toml));
    }

    // One block's worth of the pillar, aired to the clients as the work of
    // the server's own nobody: a block built by a player that is not one
    // is drawn in the last colour the nobody was said to wear, so the
    // level's colour is said - the SetColor - before the builds that wear
    // it, and the packets a loading client keeps go out in that order.
    void turret_colour_said(uint32_t rgb) override {
        ByteWriter c;
        c.write_u8(static_cast<uint8_t>(PacketId::SetColor));
        c.write_u8(kTurretBlockId);
        write_color(c, rgb);
        broadcast(c, true);
    }
    void turret_block_built(int x, int y, int z) override {
        ByteWriter bw;
        bw.write_u8(static_cast<uint8_t>(PacketId::BlockAction));
        bw.write_u8(kTurretBlockId);
        bw.write_u8(static_cast<uint8_t>(kBuildBlock));
        bw.write_i32(x);
        bw.write_i32(y);
        bw.write_i32(z);
        broadcast(bw, true);
    }

    // /va: the map after this one, of those the game files carry. A world
    // cannot swap its own ground under the feet of a client mid-game, so it
    // only asks the menu thread - the flag read when the mode starts again -
    // and says which map to pick then; leaving and pressing Tower Defense
    // plays it.
    void map_advance_command(Player& p) {
        if (cfg.map_roster.empty()) {
            system_chat("Map advance: no other map stands beside the course "
                        "in the game files.", p.id);
            return;
        }
        std::string next = cfg.map_roster[0];
        for (size_t i = 0; i < cfg.map_roster.size(); i++) {
            if (cfg.map_name == cfg.map_roster[i]) {
                next = cfg.map_roster[(i + 1) % cfg.map_roster.size()];
                break;
            }
        }
        std::string name = next;
        const size_t slash = name.rfind('/');
        if (slash != std::string::npos) name = name.substr(slash + 1);
        const size_t dot = name.rfind('.');
        if (dot != std::string::npos) name = name.substr(0, dot);
        if (cfg.tower_defense) {
            std::lock_guard<std::mutex> lock(cfg.tower_defense->mutex);
            cfg.tower_defense->map_advance = true;
        }
        system_chat("Map advance: " + name + " stands next - leave and press "
                     "Tower Defense to play it.", p.id);
    }

    // Vapour on a bed id: the spit's landing wears it twice - a cloud
    // of green that breaks open where it struck and thins inside a
    // blink, and a bed of green held over its paint for the whole of
    // the melt - and the healer lays its pale blue at the feet of the
    // dead it works among. Neither hisses, and both ride bands held
    // off the top of the client's own bed budget, said to every smoke
    // the client claimed: a way read as paths wears these all the same.
    void vapour(const uint8_t id, const proto::SmokeStyle style,
                const Vec3& at, const uint8_t radius, const uint8_t red,
                const uint8_t green, const uint8_t blue,
                const uint8_t opacity, const uint16_t stay,
                const uint8_t fade) override {
        ByteWriter bw;
        proto::write_smoke(bw, id, style, at, radius, red, green, blue,
                           opacity, stay, fade, static_cast<uint8_t>(0));
        for (auto& o : players)
            if (o && o->peer && !o->loading && o->ext_smoke &&
                o->playing()) send(*o, bw);
    }

    // Whether `who` is looking at `t`: their view's ray passing within a body's
    // half width of it, from the eye down to the knees.
    static bool aimed_at(const Player& who, const Player& t) {
        const Vec3& o = who.body.pos;
        const Vec3& d = who.body.ori;
        for (int i = 0; i <= 4; ++i) {
            const Vec3 c{t.body.pos.x, t.body.pos.y, t.body.pos.z + 0.45f * static_cast<float>(i)};
            const Vec3 v{c.x - o.x, c.y - o.y, c.z - o.z};
            const float along = v.x * d.x + v.y * d.y + v.z * d.z;
            if (along <= 0.0f) continue;
            const Vec3 q{v.x - d.x * along, v.y - d.y * along, v.z - d.z * along};
            if (q.x * q.x + q.y * q.y + q.z * q.z < 0.6f * 0.6f) return true;
        }
        return false;
    }
    void reset_run() {
        const int run = aim.run + 1;
        aim = training::AimStatus{};
        aim.scenario = cfg.scenario;
        aim.run = run;
        aim.phase = training::AimPhase::Waiting;
        for (auto& pp : players) {
            if (!pp || !pp->aim_bot) continue;
            place_aim_bot(*pp, false);
            if (pp->alive) {
