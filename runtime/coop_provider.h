// The co-op provider: the network backend that the game's own play session runs on (docs/sim-online/provider.md).
// Online, the game gets this object from its network library; here it is one of ours with the same interface, and the
// game's session, packet builder, reliable channel and clock above it stay the game's own code. It knows stations (1
// for the host), not peer ids, and moves the game's packets as they are: it does not read them.
//
// One thread, the one that updates the game's online controller, makes every call here, and the game makes its calls
// to the object there too, except for "is it done", its state and a close, which any thread may ask.
#ifndef COOP_PROVIDER_H
#define COOP_PROVIDER_H

#include "coop_guest.h"
#include "coop_wire.h"

// How the provider reaches the other members. `station` is a station that was added.
typedef struct {
    int (*send)(void *context, unsigned station, const void *packet, size_t size);   // 1: handed on
    unsigned (*budget)(void *context, unsigned station);    // packets that station takes in this pass
    void *context;
} CoopProviderLink;

typedef struct CoopProvider CoopProvider;

int coop_provider_register(void);       // before hostfn_seal
// The backend of a game that is `station` in its session. `messaging` is the object behind the game's session messages
// (coop_topic.h); the provider takes over the caller's ownership of it. NULL without memory.
CoopProvider *coop_provider_new(unsigned station, const CoopProviderLink *link, CoopPair messaging);
CoopPair coop_provider_object(const CoopProvider *p);       // the backend; the provider's own reference, not a new one
CoopPair coop_provider_operation(const CoopProvider *p);    // the start's operation: pending, then done or failed

int coop_provider_connect(CoopProvider *p);             // the session's listener is in: 1, and the next pump tells it ready
void coop_provider_pump(Cpu *c, CoopProvider *p);       // once per update: what is due is told to the game's listener
int coop_provider_ready(const CoopProvider *p);         // the game was told that the session may begin
int coop_provider_closing(const CoopProvider *p);       // closed, by us or by the game
int coop_provider_closed(const CoopProvider *p);        // and the game's listener was told everything

int coop_provider_add(Cpu *c, CoopProvider *p, unsigned station);       // the game's session sees this station
void coop_provider_remove(Cpu *c, CoopProvider *p, unsigned station);   // it is gone
int coop_provider_has(const CoopProvider *p, unsigned station);
// Hands a packet from `station` to the game's receiver. 1 when the game took all of it.
int coop_provider_receive(Cpu *c, CoopProvider *p, unsigned station, const void *packet, size_t size);

void coop_provider_close(CoopProvider *p);              // any thread
// Once closed, and once the game holds nothing of it any more: 1, and p is gone. 0: ask again later.
int coop_provider_free(Cpu *c, CoopProvider *p);

#endif
