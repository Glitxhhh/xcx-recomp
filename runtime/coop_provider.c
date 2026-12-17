// The game's network backend for a co-op session (coop_provider.h, docs/sim-online/provider.md).
#include "coop_provider.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "coop_transport.h"

// The backend as the game uses it: its functions, and the fields the game's own code reads without asking.
enum {
    BACKEND_BYTES = 0x400,
    BACKEND_STATION = 0x210,        // u32: this game's station, read by main+0xbf7a48
    BACKEND_MESSAGING = 0x278,      // a shared pointer: the session messages' object, read by main+0x3bdbf0
    BACKEND_HOST = 0x2e0,           // a weak pointer: the host's station record, read by main+0xc019f0
    // A station's record: its number, whether it is there, and weak pointers to what the game's own parts made for it.
    RECORD_BYTES = 0x100,
    RECORD_STATION = 0,
    RECORD_STATE = 8,
    RECORD_PARTS = 0x30, RECORD_PARTS_END = 0x60,
    STATION_THERE = 2, STATION_GONE = 3,
    HOST_STATION = 1,
};
// What the state function answers.
enum { STATE_NEW = 1, STATE_OPEN = 2, STATE_CLOSING = 3, STATE_CLOSED = 4 };

// The game's listener (the session's adapter) and the functions it is told with.
#define LISTENER_READY COOP_MAIN(0xc07b80)      // (listener)
#define LISTENER_STATION COOP_MAIN(0xc07ac0)    // (listener, record pair, 1): a station is there
#define LISTENER_GONE COOP_MAIN(0xc07b20)       // (listener, record pair, 3): it left
#define LISTENER_PACKETS COOP_MAIN(0xc078f0)    // (listener, record pair, begin, end): returns how much it took
#define LISTENER_CLOSED COOP_MAIN(0xc07bd0)     // (listener)
#define RECORD_CLEAR COOP_MAIN(0xba6020)        // (record pair, 2): lets go of a gone station's parts
#define BACKEND_LOCAL COOP_MAIN(0xbf7a48)       // the game's own "which station am I"
#define BACKEND_HOST_RECORD COOP_MAIN(0xc019f0) // and "the host's record"

// The backend object, with what the game never looks at behind it.
typedef struct {
    uint8_t native[BACKEND_BYTES];
    CoopProvider *owner;                    // NULL once the object was disposed
    CoopPair argument;                      // a record pair for a call into the game
    uint8_t packet[COOP_WIRE_MESSAGE_MAX];  // a received packet, where the game can read it
} Backend;

struct CoopProvider {
    CoopProviderLink link;
    unsigned station;
    CoopPair backend, operation, host;
    CoopPair record[COOP_MAX_PEERS + 1];    // by station; {0, 0}: not there
    uint64_t listener;
    atomic_uint state;
    int told_ready;
};

static uint64_t *vtable;

static Backend *backend_of(const CoopProvider *p) { return (Backend *)(uintptr_t)p->backend.object; }
static uint8_t *bytes_at(uint64_t object, unsigned offset) { return (uint8_t *)(uintptr_t)object + offset; }
static void put(uint64_t object, unsigned offset, const void *value, size_t size) {
    memcpy(bytes_at(object, offset), value, size);
}

static CoopProvider *provider_of(const Cpu *c) { return ((Backend *)(uintptr_t)c->x[0])->owner; }
static unsigned station_at(const CoopProvider *p, uint64_t pair_address) {
    CoopPair pair;
    if (!p || !coop_read(pair_address, &pair, sizeof pair) || !pair.object) return 0;
    for (unsigned s = 1; s <= COOP_MAX_PEERS; s++)
        if (p->record[s].object == pair.object) return s;
    return 0;
}

// ---- the functions the game calls on the backend
static void abi_close(Cpu *c) {
    CoopProvider *p = provider_of(c);
    if (p) coop_provider_close(p);
    c->x[0] = p != NULL;
}
static void abi_done(Cpu *c) {
    CoopProvider *p = provider_of(c);
    c->x[0] = !p || atomic_load(&p->state) == STATE_CLOSED;
}
static void abi_state(Cpu *c) {
    CoopProvider *p = provider_of(c);
    c->x[0] = p ? atomic_load(&p->state) : (unsigned)STATE_CLOSED;
}
static void abi_listen(Cpu *c) {
    CoopProvider *p = provider_of(c);
    if (p) p->listener = c->x[1];
    c->x[0] = p != NULL;
}
// Runs the caller's function object once for each station that is there. It gets a reference of its own, which it may
// keep (it then clears the pair).
static void abi_stations(Cpu *c) {
    CoopProvider *p = provider_of(c);
    uint64_t callable = c->x[1], call = coop_u64(coop_u64(callable, 0), 0x10);
    int any = 0;
    for (unsigned s = 1; p && call && s <= COOP_MAX_PEERS; s++) {
        if (!coop_provider_has(p, s)) continue;
        CoopPair *argument = &backend_of(p)->argument;
        coop_shared_own(p->record[s]);
        *argument = p->record[s];
        coop_call(c, call, callable, coop_address(argument), 0, 0, 0);
        coop_shared_release(c, argument);
        any = 1;
    }
    c->x[0] = (uint64_t)any;
}
// The bytes one packet to this station may have, and how many packets it takes in this pass. The game builds packets
// until the count is used up: with too low a count a large fragment, which needs a packet without acknowledgements,
// would wait for good (the first packet of a pass carries them).
static void abi_capacity(Cpu *c) {
    c->x[0] = station_at(provider_of(c), c->x[1]) ? COOP_TP_PACKET : 0;
}
static void abi_budget(Cpu *c) {
    CoopProvider *p = provider_of(c);
    unsigned station = station_at(p, c->x[1]);
    c->x[0] = station ? p->link.budget(p->link.context, station) : 0;
}
// Sends the pieces of one packet: a count, then that many [begin, end) pairs.
static void abi_send(Cpu *c) {
    enum { PIECES_MAX = 64 };
    CoopProvider *p = provider_of(c);
    unsigned station = station_at(p, c->x[1]);
    uint64_t pieces = c->x[2], count = 0;
    uint8_t packet[COOP_TP_PACKET];
    size_t size = 0;
    c->x[0] = 0;
    if (!station || !coop_read(pieces, &count, sizeof count) || !count || count > PIECES_MAX) return;
    for (uint64_t i = 0; i < count; i++) {
        uint64_t piece[2];
        if (!coop_read(pieces + 8 + 16 * i, piece, sizeof piece) || piece[1] < piece[0] ||
            piece[1] - piece[0] > sizeof packet - size) return;
        size_t n = (size_t)(piece[1] - piece[0]);
        if (n && !coop_read(piece[0], packet + size, n)) return;
        size += n;
    }
    if (size) c->x[0] = (uint64_t)(p->link.send(p->link.context, station, packet, size) == 1);
}
// The entries whose use no session of two games has shown. Named in the log, once each, if a session ever calls one.
static void abi_unknown(Cpu *c) {
    static atomic_int said;
    if (!atomic_exchange(&said, 1))
        rt_log("coop: the game called a backend function the provider does not have (from %#llx)",
               (unsigned long long)(c->x[30] - MOD_MAIN_BASE));
    c->x[0] = 0;
}

int coop_provider_register(void) {
    enum { WORDS = 12 };
    if (vtable) return 1;
    if (!coop_shared_register()) return 0;
    uint64_t *v = mem_kernel_alloc(WORDS * sizeof *v, 8);
    if (!v) return 0;
    uint64_t unknown = hostfn_register("coop: backend function", abi_unknown);
    for (unsigned i = 0; i < WORDS; i++) v[i] = unknown;
    v[2] = hostfn_register("coop: backend close", abi_close);
    v[3] = hostfn_register("coop: backend done", abi_done);
    v[4] = hostfn_register("coop: backend state", abi_state);
    v[5] = BACKEND_LOCAL;
    v[6] = hostfn_register("coop: backend listener", abi_listen);
    v[7] = hostfn_register("coop: backend stations", abi_stations);
    v[8] = BACKEND_HOST_RECORD;
    v[9] = hostfn_register("coop: backend send", abi_send);
    v[10] = hostfn_register("coop: backend capacity", abi_capacity);
    v[11] = hostfn_register("coop: backend budget", abi_budget);
    vtable = v;
    return 1;
}

static CoopPair record_new(unsigned station) {
    CoopPair record = coop_shared_new(RECORD_BYTES, NULL);
    if (!record.object) return record;
    uint64_t number = station;
    put(record.object, RECORD_STATION, &number, sizeof number);
    *bytes_at(record.object, RECORD_STATE) = STATION_THERE;
    return record;
}

// The game's last reference to the backend went: let go of what its fields hold.
static void backend_dispose(Cpu *c, void *object) {
    Backend *b = object;
    CoopPair pair;
    b->owner = NULL;
    memcpy(&pair, b->native + BACKEND_HOST, sizeof pair);
    memset(b->native + BACKEND_HOST, 0, sizeof pair);
    coop_shared_unwatch(c, &pair);
    memcpy(&pair, b->native + BACKEND_MESSAGING, sizeof pair);
    memset(b->native + BACKEND_MESSAGING, 0, sizeof pair);
    coop_shared_release(c, &pair);
}

CoopProvider *coop_provider_new(unsigned station, const CoopProviderLink *link, CoopPair messaging) {
    CoopProvider *p = vtable && station && station <= COOP_MAX_PEERS ? calloc(1, sizeof *p) : NULL;
    if (!p) return NULL;
    p->backend = coop_shared_new(sizeof(Backend), backend_dispose);
    p->operation = coop_operation_new(COOP_OPERATION_PENDING);
    p->host = record_new(HOST_STATION);
    if (!p->backend.object || !p->operation.object || !p->host.object) {
        // out of kernel memory: nothing of these three was shown to the game yet, and the game is about to end anyway
        free(p);
        return NULL;
    }
    uint64_t backend = p->backend.object;
    uint32_t number = station;
    p->link = *link;
    p->station = station;
    atomic_store(&p->state, STATE_NEW);
    uint64_t functions = coop_address(vtable);
    put(backend, 0, &functions, sizeof functions);
    put(backend, BACKEND_STATION, &number, sizeof number);
    put(backend, BACKEND_MESSAGING, &messaging, sizeof messaging);
    put(backend, BACKEND_HOST, &p->host, sizeof p->host);
    coop_shared_watch(p->host);
    backend_of(p)->owner = p;
    return p;
}

CoopPair coop_provider_object(const CoopProvider *p) { return p->backend; }
CoopPair coop_provider_operation(const CoopProvider *p) { return p->operation; }
int coop_provider_ready(const CoopProvider *p) { return p->told_ready && atomic_load(&p->state) == STATE_OPEN; }
int coop_provider_closing(const CoopProvider *p) { return atomic_load(&p->state) >= STATE_CLOSING; }
int coop_provider_closed(const CoopProvider *p) { return atomic_load(&p->state) == STATE_CLOSED; }
int coop_provider_has(const CoopProvider *p, unsigned station) {
    return station && station <= COOP_MAX_PEERS && p->record[station].object &&
           *bytes_at(p->record[station].object, RECORD_STATE) == STATION_THERE;
}

int coop_provider_connect(CoopProvider *p) {
    unsigned was = STATE_NEW;
    return p->listener && atomic_compare_exchange_strong(&p->state, &was, STATE_OPEN);
}

void coop_provider_close(CoopProvider *p) {
    unsigned was = atomic_load(&p->state);
    while (was < STATE_CLOSING && !atomic_compare_exchange_weak(&p->state, &was, STATE_CLOSING)) {}
    coop_operation_set(p->operation, COOP_OPERATION_FAILED);    // no effect on a start that is done
}

int coop_provider_add(Cpu *c, CoopProvider *p, unsigned station) {
    if (!coop_provider_ready(p) || !station || station > COOP_MAX_PEERS || station == p->station ||
        p->record[station].object) return 0;
    if (station == HOST_STATION) {
        coop_shared_own(p->host);
        p->record[station] = p->host;
    } else {
        p->record[station] = record_new(station);
        if (!p->record[station].object) return 0;
    }
    backend_of(p)->argument = p->record[station];
    coop_call(c, LISTENER_STATION, p->listener, coop_address(&backend_of(p)->argument), 1, 0, 0);
    return 1;
}

void coop_provider_remove(Cpu *c, CoopProvider *p, unsigned station) {
    if (!coop_provider_has(p, station)) return;
    CoopPair *record = &p->record[station], *argument = &backend_of(p)->argument;
    *bytes_at(record->object, RECORD_STATE) = STATION_GONE;
    *argument = *record;
    if (p->listener) coop_call(c, LISTENER_GONE, p->listener, coop_address(argument), STATION_GONE, 0, 0);
    for (unsigned part = RECORD_PARTS; part < RECORD_PARTS_END; part += sizeof(CoopPair)) {
        if (!coop_u64(record->object, part + 8)) continue;
        *argument = *record;
        coop_call(c, RECORD_CLEAR, coop_address(argument), 2, 0, 0, 0);
        break;
    }
    *argument = (CoopPair){0, 0};
    coop_shared_release(c, record);
}

int coop_provider_receive(Cpu *c, CoopProvider *p, unsigned station, const void *packet, size_t size) {
    Backend *b = backend_of(p);
    if (!coop_provider_ready(p) || !coop_provider_has(p, station) || !size || size > sizeof b->packet) return 0;
    memcpy(b->packet, packet, size);
    b->argument = p->record[station];
    uint64_t begin = coop_address(b->packet);
    return coop_call(c, LISTENER_PACKETS, p->listener, coop_address(&b->argument), begin, begin + size, 0) == size;
}

void coop_provider_pump(Cpu *c, CoopProvider *p) {
    unsigned state = atomic_load(&p->state);
    if (state == STATE_OPEN && !p->told_ready) {
        p->told_ready = 1;
        coop_call(c, LISTENER_READY, p->listener, 0, 0, 0, 0);
        coop_operation_set(p->operation, COOP_OPERATION_DONE);
        return;
    }
    if (state != STATE_CLOSING) return;
    for (unsigned s = 1; s <= COOP_MAX_PEERS; s++) coop_provider_remove(c, p, s);
    if (p->listener) coop_call(c, LISTENER_CLOSED, p->listener, 0, 0, 0, 0);
    p->listener = 0;
    atomic_store(&p->state, STATE_CLOSED);
}

int coop_provider_free(Cpu *c, CoopProvider *p) {
    if (!coop_provider_closed(p) || coop_shared_owners(p->backend) != 1) return 0;
    coop_shared_release(c, &p->backend);
    coop_shared_release(c, &p->operation);
    coop_shared_release(c, &p->host);
    free(p);
    return 1;
}
