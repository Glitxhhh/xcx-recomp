// Bosses in a co-op room (coop_bosses.h, docs/sim-online/enemies.md "Bosses").
//
// A quest's boss is an enemy of a placement's spawner, like any other: a script asks for it by its pop id
// (RequestEnpop, main+0x3df610, which calls the spawner's request main+0x3835a4 and needs the spawner's flag bit 0) or
// a quest enables its spawner by a condition (its method main+0x383cd0 reads the game's own quest state). The spawner
// then places it through its spawning update (main+0x383e40) and counts it in its list; when the last enemy of a
// spawner a script asked for leaves that list, its removal method (main+0x382ba0) sets "extinct", which the script
// reads as the boss's end (CheckExtinctEnpop).
//
// In a room the owner's enemies are the shared ones (coop_enemies.c): a joined game's placements wait while the
// session is up. A boss's spawner of a joined game is let run once the owner's copy of the enemy it is about to place
// stands near it, and the spawn is answered with that copy, so the joined game's own spawner counts the shared boss and
// its own script follows it (the mod's played path: V195 to V287, with the owner leading the story). Until then the
// joined game asks the owner for the spawner of that bank and row; the owner asks its own spawner with the script's
// request (forced, as ForceRequestEnpop's worker), and its condition method answers "passes" for that spawner while
// the request stands, because the game serves a requested queue only for spawners whose condition passes (main+0x37eb98
// in the budget pass). The owner's enemy is a network one (coop_enemies.c), so its copy comes to the joined game.
//
// A copy leaves a joined game's spawner by the game's retirement (main+0x1ef7e0, at the session's end), which does not
// take it out of the spawner's list: the spawner keeps counting one enemy whose handle no longer resolves, and the
// script's CheckEnHpRatio (main+0x3df910) answers "at or below the ratio" for such a handle, so a story script moves on
// as if the boss were beaten (game run: the next scene and story step about 5 s after the owner left). Before a living
// copy is retired it therefore leaves the spawner by the spawner's own removal (main+0x382ba0), and the spawner is
// asked again at once with the script's own request, which clears the "extinct" that removal sets: the script keeps
// waiting, and after the session the spawner places its own boss. A copy that died (its HP at 0) is left as the game
// has it.
#include "coop_bosses.h"

#include <stdatomic.h>

#include "coop_enemies.h"
#include "coop_guest.h"
#include "coop_wire.h"
#include "dispatch.h"

enum {
    // a spawner (the fields read here, main+0x383e40 and main+0x382ba0)
    SPAWNER_PLACE = 0x10, SPAWNER_ROW = 0x44, SPAWNER_BANK = 0x4c, SPAWNER_ENTRIES = 0x88, SPAWNER_ENTRY = 0x1c,
    SPAWNER_PICK = 0xe8, SPAWNER_QUEUE = 0x178, SPAWNER_QUEUED = 0x1cc, SPAWNER_MOST = 0x210, SPAWNER_LIVE = 0x214,
    SPAWNER_TIMERS = 0x228, SPAWNER_FLAGS = 0x2a8, SPAWNER_STATE = 0x2ac, SPAWNER_SIZE = 0x2b8,
    FLAG_REQUESTED = 1, FLAG_APPEARED = 1 << 3, FLAG_EXTINCT = 1 << 5, FLAG_IN_ORDER = 1 << 8,
    NODE_PICK = 0x10,
    // the rows of the loaded banks (main+0x384aa0): two banks, each its rows and their count
    ROWS_READY = 0x100, ROWS_BANK0 = 0x10, ROWS_BANK1 = 0x88, ROWS_TABLE = 0x78, ROWS_COUNT = 0x80, ROW_BYTES = 0x98,
    ROW_LEVEL_LOW = 0x30, ROW_LEVEL_HIGH = 0x34,
    ACTOR_PLACE = 0x50, ACTOR_HANDLE = 0x130, ACTOR_BATTLE = 0x200, ACTOR_DATA = 0x28c, BATTLE_HP = 0x250,
    REQUEST_ARGUMENT = 0x64,    // what RequestEnpop passes the request (main+0x3df650)
};

typedef struct {
    CoopBossRequest r;
    uint64_t spawner;           // this game's spawner that waits
} Wait;
typedef struct {
    uint32_t handle;            // a copy a spawner of this game holds
    uint64_t spawner;
} Bound;
typedef struct {
    uint64_t spawner;
    uint16_t bank, row;
} Followed;

static atomic_int on;
static uint64_t thread;
static unsigned own_station, owner_station;
static unsigned lines;
// a joined game
static Wait waits[COOP_BOSS_REQUESTS];
static uint16_t serial;
static uint64_t updating;               // the spawner whose spawning update runs now
static Bound bound[COOP_BOSS_BOUND];
// the owner
static CoopBossRequest asked[COOP_MAX_PEERS + 1][COOP_BOSS_REQUESTS];
static uint16_t handled[COOP_MAX_PEERS + 1][COOP_BOSS_REQUESTS];
static Followed followed[COOP_BOSS_FOLLOWED];
static int probing;

void coop_bosses_begin(uint64_t of_thread, unsigned self, unsigned owner) {
    memset(waits, 0, sizeof waits), memset(asked, 0, sizeof asked), memset(handled, 0, sizeof handled);
    memset(followed, 0, sizeof followed);
    updating = 0, lines = 0;
    thread = of_thread, own_station = self, owner_station = owner;
    atomic_store_explicit(&on, 1, memory_order_release);
}
void coop_bosses_end(void) {
    atomic_store_explicit(&on, 0, memory_order_release);
    memset(waits, 0, sizeof waits), memset(followed, 0, sizeof followed);
}
static int here(void) { return atomic_load_explicit(&on, memory_order_acquire) && thread == plat_thread_id(); }
static int owner(void) { return own_station == owner_station; }
static uint16_t u16(uint64_t base, unsigned offset) {
    uint16_t v = 0;
    coop_read(base + offset, &v, sizeof v);
    return v;
}

// ---- a joined game
// The spawner places no level of its own: its row's level range is empty (main+0x384b4c..0x384b78 then passes 0).
static int no_level(uint64_t spawner) {
    uint64_t rows = coop_u64(COOP_MAIN(0x1d59838), 0);
    unsigned bank = coop_u32(spawner, SPAWNER_BANK), row = coop_u32(spawner, SPAWNER_ROW), at;
    if (!coop_pointer(rows) || !coop_u64(rows, ROWS_READY)) return 0;
    if (coop_u32(rows, ROWS_BANK0) == bank) at = 0;
    else if (coop_u32(rows, ROWS_BANK1) == bank) at = 0xf * 8;
    else return 0;
    uint64_t table = coop_u64(rows, at + ROWS_TABLE);
    if (!coop_pointer(table) || (int32_t)row < 0 || row >= coop_u32(rows, at + ROWS_COUNT)) return 0;
    uint64_t r = table + (uint64_t)row * ROW_BYTES;
    return !coop_u32(r, ROW_LEVEL_LOW) || !coop_u32(r, ROW_LEVEL_HIGH);
}
// The enemy the spawner places next, as its update picks the node (main+0x383f7c..0x383fe8, 0x384048..0x384054): the
// first one in order, or the first whose timer has run out; 0 for none.
static uint16_t next_enemy(uint64_t spawner) {
    uint64_t head = coop_u64(spawner, SPAWNER_QUEUE), node = head;
    if (!coop_pointer(head)) return 0;
    int in_order = (u16(spawner, SPAWNER_FLAGS) & FLAG_IN_ORDER) != 0;
    if (in_order && !coop_u32(spawner, SPAWNER_QUEUED)) return 0;
    for (unsigned n = 0; n < 256; n++) {
        node = coop_u64(node, 0);
        if (!coop_pointer(node) || node == head) return 0;
        int8_t pick[2] = {0, 0};
        int k = (int8_t)coop_u8(node, NODE_PICK);
        if (!coop_read(spawner + SPAWNER_PICK + 2 * k, pick, 2)) return 0;
        if (!in_order) {
            float timer = 1;
            uint64_t timers = coop_u64(spawner, SPAWNER_TIMERS + 0x28 * pick[0]);
            if (!coop_read(timers + 4 * pick[1], &timer, 4)) return 0;
            if (timer > 0) continue;
        }
        return u16(spawner + SPAWNER_ENTRIES + SPAWNER_ENTRY * pick[0], 0);
    }
    return 0;
}
static int is_bound(uint32_t handle) {
    for (unsigned i = 0; i < COOP_BOSS_BOUND; i++)
        if (bound[i].handle == handle && coop_actor(handle)) return 1;
    return 0;
}
// The nearest copy of the owner's enemy `data` within reach of `place` that no spawner of this game holds; 0 for none.
static uint64_t copy_near(uint16_t data, const float place[3]) {
    uint32_t handles[COOP_ENEMIES_COPIES];
    unsigned n = coop_enemies_copies(handles, COOP_ENEMIES_COPIES);
    uint64_t best = 0;
    float best_d = (float)COOP_BOSS_REACH * COOP_BOSS_REACH;
    for (unsigned i = 0; i < n; i++) {
        uint64_t actor = coop_actor(handles[i]);
        float p[3];
        if (!actor || u16(actor, ACTOR_DATA) != data || is_bound(handles[i]) ||
            (int32_t)coop_u32(coop_u64(actor, ACTOR_BATTLE), BATTLE_HP) <= 0 || !coop_read(actor + ACTOR_PLACE, p, 12))
            continue;
        float d = (p[0] - place[0]) * (p[0] - place[0]) + (p[1] - place[1]) * (p[1] - place[1]) +
                  (p[2] - place[2]) * (p[2] - place[2]);
        if (d <= best_d) best = actor, best_d = d;
    }
    return best;
}
static Wait *wait_of(uint64_t spawner) {
    for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++)
        if (waits[i].r.serial && waits[i].spawner == spawner) return &waits[i];
    return NULL;
}
// The spawner waits for the owner's enemy: a request is kept for it (a new one only when it waits for another enemy).
static void wait_for(uint64_t spawner, uint16_t data, const float place[3]) {
    Wait *w = wait_of(spawner);
    if (w && w->r.data == data) return;
    if (!w) {
        uint16_t oldest = 0;
        for (unsigned i = 0; i < COOP_BOSS_REQUESTS && !w; i++)
            if (!waits[i].r.serial) w = &waits[i];
        for (unsigned i = 0; i < COOP_BOSS_REQUESTS && !w; i++)        // full: the oldest gives way
            if ((uint16_t)(serial - waits[i].r.serial) >= oldest) oldest = (uint16_t)(serial - waits[i].r.serial);
        for (unsigned i = 0; i < COOP_BOSS_REQUESTS && !w; i++)
            if ((uint16_t)(serial - waits[i].r.serial) == oldest) w = &waits[i];
    }
    serial = (uint16_t)(serial == UINT16_MAX ? 1 : serial + 1);
    uint16_t bank = (uint16_t)coop_u32(spawner, SPAWNER_BANK), row = (uint16_t)coop_u32(spawner, SPAWNER_ROW);
    w->r = (CoopBossRequest){serial, bank, row, data, {place[0], place[1], place[2]}};
    w->spawner = spawner;
    if (lines++ < 32)
        rt_log("coop: a boss of this game's (%u, bank %u row %u) waits for the owner's", data, w->r.bank, w->r.row);
}

int coop_bosses_placement(Cpu *c, uint64_t spawner) {
    (void)c;
    updating = 0;
    uint16_t flags = u16(spawner, SPAWNER_FLAGS);
    if (!coop_boss_spawner(flags & FLAG_REQUESTED, (coop_u8(spawner, SPAWNER_SIZE) & 0xfe) == 4, no_level(spawner)))
        return 0;
    // what the update returns at before it takes a node runs as it is: it places nothing
    if ((flags & FLAG_APPEARED) || (int32_t)coop_u32(spawner, SPAWNER_MOST) <= (int32_t)coop_u32(spawner, SPAWNER_LIVE))
        return 1;
    uint16_t data = next_enemy(spawner);
    if (!data) return 1;
    float place[3];
    if (!coop_read(spawner + SPAWNER_PLACE, place, 12)) return 0;
    if (!copy_near(data, place)) {
        wait_for(spawner, data, place);
        return 0;
    }
    updating = spawner;
    return 1;
}

int coop_bosses_spawn(Cpu *c) {
    uint64_t spawner = updating;
    updating = 0;
    if (!spawner) return 0;
    float place[3];
    uint64_t copy = coop_read(c->x[4], place, 12) ? copy_near((uint16_t)c->x[3], place) : 0;
    if (!copy) {        // the copy went between the update's start and its spawn: nothing placed, as before 9b
        c->x[0] = 0;
        return 1;
    }
    Bound *b = NULL;
    for (unsigned i = 0; i < COOP_BOSS_BOUND && !b; i++)
        if (!bound[i].handle || !coop_actor(bound[i].handle)) b = &bound[i];
    if (!b) {
        c->x[0] = 0;
        if (lines++ < 32) rt_log("coop: more than %u bosses of the owner's held here: one waits", COOP_BOSS_BOUND);
        return 1;
    }
    *b = (Bound){coop_u32(copy, ACTOR_HANDLE), spawner};
    Wait *w = wait_of(spawner);
    if (w) memset(w, 0, sizeof *w);
    if (lines++ < 32)
        rt_log("coop: a boss of this game's (%u, bank %u row %u) is the owner's", (unsigned)(uint16_t)c->x[3],
               coop_u32(spawner, SPAWNER_BANK), coop_u32(spawner, SPAWNER_ROW));
    c->x[0] = copy;
    return 1;
}

unsigned coop_bosses_requests(uint8_t out[COOP_BOSS_REQUESTS * COOP_BOSS_BYTES]) {
    unsigned any = 0;
    for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++) {
        coop_boss_encode(&waits[i].r, out + i * COOP_BOSS_BYTES);
        any |= waits[i].r.serial;
    }
    return any ? COOP_BOSS_REQUESTS * COOP_BOSS_BYTES : 0;
}

// A copy leaves a spawner of this game. One that is alive is not the boss's end: the removal runs, and the spawner,
// if a script asked for it, is asked again with the script's own request (which takes back the "extinct" the removal
// set), so it places its boss again.
void coop_bosses_leaving(Cpu *c, uint64_t actor) {
    if (!coop_pointer(actor) || thread != plat_thread_id()) return;
    uint32_t handle = coop_u32(actor, ACTOR_HANDLE);
    for (unsigned i = 0; i < COOP_BOSS_BOUND; i++) {
        if (!bound[i].handle || bound[i].handle != handle) continue;
        uint64_t spawner = bound[i].spawner;
        memset(&bound[i], 0, sizeof bound[i]);
        if (!(u16(spawner, SPAWNER_FLAGS) & FLAG_REQUESTED) ||
            (int32_t)coop_u32(coop_u64(actor, ACTOR_BATTLE), BATTLE_HP) <= 0)
            return;
        coop_call(c, COOP_MAIN(0x382ba0), spawner, actor, 0, 0, 0);
        uint64_t asked_again = coop_call(c, COOP_MAIN(0x3835a4), spawner, REQUEST_ARGUMENT, 1, 0, 0) & 1;
        if (lines++ < 32)
            rt_log("coop: the owner's boss leaves this game's spawner (bank %u row %u) alive: %s",
                   coop_u32(spawner, SPAWNER_BANK), coop_u32(spawner, SPAWNER_ROW),
                   asked_again ? "the spawner is asked for it again" : "the spawner took no request");
        return;
    }
}

// ---- the owner
// Its spawner of that bank and row with pop entries, from the placement manager's two containers through their own
// "count" and "item" methods (the manager's passes main+0x36740c and main+0x37e730 read them so); 0 for none.
static uint64_t spawner_of(Cpu *c, unsigned bank, unsigned row) {
    uint64_t manager = coop_u64(coop_u64(coop_u64(COOP_MAIN(0x1d55668), 0), 0), 0x88);
    if (!coop_pointer(manager)) return 0;
    for (unsigned k = 0; k < 2; k++) {
        uint64_t container = coop_u64(manager, 8 + 8 * k), methods = coop_u64(container, 0);
        uint64_t count_of = coop_u64(methods, 0x20), item = coop_u64(methods, 0x40);
        if (!coop_pointer(container) || !rt_dispatch_lookup(count_of) || !rt_dispatch_lookup(item)) continue;
        uint32_t count = (uint32_t)coop_call(c, count_of, container, 0, 0, 0, 0);
        for (uint32_t i = 0; i < count && i < COOP_BOSS_WALK; i++) {
            uint64_t s = coop_call(c, item, container, i, 0, 0, 0);
            if (coop_pointer(s) && coop_u32(s, SPAWNER_BANK) == bank && coop_u32(s, SPAWNER_ROW) == row &&
                coop_u64(s, 0xe0))
                return s;
        }
    }
    return 0;
}
static void follow(uint64_t spawner, uint16_t bank, uint16_t row) {
    Followed *f = &followed[0];
    for (unsigned i = 0; i < COOP_BOSS_FOLLOWED; i++) {
        if (followed[i].spawner == spawner) return;
        if (!followed[i].spawner) f = &followed[i];
    }
    *f = (Followed){spawner, bank, row};
}
static int ask(Cpu *c, unsigned s, const CoopBossRequest *r) {
    uint64_t spawner = spawner_of(c, r->bank, r->row);
    int own = 0;
    if (spawner) {
        probing = 1;
        own = (coop_call(c, COOP_MAIN(0x383cd0), spawner, 0, 0, 0, 0) & 1) != 0;
        probing = 0;
    }
    uint16_t flags = spawner ? u16(spawner, SPAWNER_FLAGS) : 0;
    int verdict = coop_boss_verdict(spawner != 0, own, spawner ? coop_u32(spawner, SPAWNER_LIVE) : 0,
                                    spawner ? coop_u32(spawner, SPAWNER_QUEUED) : 0,
                                    spawner ? coop_u8(spawner, SPAWNER_STATE) : 0, flags & FLAG_REQUESTED);
    uint64_t done = 0;
    if (verdict == COOP_BOSS_ASK) {
        done = coop_call(c, COOP_MAIN(0x3835a4), spawner, REQUEST_ARGUMENT, 1, 0, 0) & 1;
        if (done) follow(spawner, r->bank, r->row);
    }
    if (lines++ < 32)
        rt_log("coop: station %u asks for the boss %u (bank %u row %u): %s", s, r->data, r->bank, r->row,
               verdict == COOP_BOSS_NONE  ? "no such spawner here"
               : verdict == COOP_BOSS_OWN   ? "this game places it at its own time"
               : verdict == COOP_BOSS_THERE ? "it is there or on its way"
               : verdict == COOP_BOSS_BUSY  ? "its enemies are being removed: asked again later"
               : done                       ? "its spawner is asked for it"
                                            : "its spawner took no request");
    return verdict != COOP_BOSS_BUSY;
}

void coop_bosses_requested(unsigned s, const uint8_t *f, unsigned count) {
    if (s == 0 || s > COOP_MAX_PEERS) return;
    for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++) {
        CoopBossRequest r = {0};
        if (i < count && !coop_boss_decode(f + i * COOP_BOSS_BYTES, &r)) memset(&r, 0, sizeof r);
        asked[s][i] = r;
    }
}

void coop_bosses_update(Cpu *c) {
    if (!here() || !owner()) return;
    for (unsigned s = 1; s <= COOP_MAX_PEERS; s++)
        for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++)
            if (asked[s][i].serial && asked[s][i].serial != handled[s][i] && ask(c, s, &asked[s][i]))
                handled[s][i] = asked[s][i].serial;
}

// The condition method of a spawner the owner asked for another game answers "passes" while that request stands;
// every other spawner, and this one after, gets the game's own answer.
int rt_coop_boss_condition(Cpu *c) {
    if (probing || !here() || !owner()) return 0;
    uint64_t spawner = c->x[0];
    for (unsigned i = 0; i < COOP_BOSS_FOLLOWED; i++) {
        Followed *f = &followed[i];
        if (!f->spawner || f->spawner != spawner) continue;
        uint16_t flags = u16(spawner, SPAWNER_FLAGS);
        if (coop_u32(spawner, SPAWNER_BANK) != f->bank || coop_u32(spawner, SPAWNER_ROW) != f->row ||
            !coop_boss_stands(flags & FLAG_REQUESTED, coop_u32(spawner, SPAWNER_LIVE), (flags & FLAG_EXTINCT) != 0)) {
            memset(f, 0, sizeof *f);
            return 0;
        }
        c->x[0] = 1;
        return 1;
    }
    return 0;
}
