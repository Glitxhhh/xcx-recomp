// Starts and ends the game's own play session on the co-op provider (docs/sim-online/provider.md, "Start and end").
//
// Online, the game starts a session as host or joins one through its network library. Both of its functions do the same
// after the library's part: they build the session's adapter, packet builder, reliable channel and clock around the
// library's backend. Here the game's ordinary calls are made, and only those two inner functions are replaced, by the
// same building steps around our backend.
//
// One session at a time, and the thread that updates the online controller makes every call.
#ifndef COOP_START_H
#define COOP_START_H

#include "coop_guest.h"
#include "coop_provider.h"

int coop_start_register(void);          // once, before the first start; 0 without memory
// Why a session cannot be started right now, in words; NULL when it can. Reads only: ask again at a later update.
const char *coop_start_blocked(uint64_t controller);
// Starts it: 1, or 0 when the game did not build it (then coop_start_end all the same).
int coop_start_begin(Cpu *c, uint64_t controller, int host, CoopProvider *provider);

int coop_start_attached(void);          // the controller still has this session
int coop_start_listening(int host);     // the game's own listeners for other stations are in
int coop_start_ready(Cpu *c);           // the game's own answer to "is the session up"
int coop_start_clock(void);             // its shared clock is set
unsigned coop_start_players(void);      // players in the controller's own list, this game's included

void coop_start_end(Cpu *c);            // the game's own close; the provider is closed first
// 1 once the game holds nothing of the session any more and our references are gone; 0: ask again.
int coop_start_ended(Cpu *c);
void coop_start_forget(void);           // gives the session up: what the game still holds stays allocated

// The entry hooks (recomp/coop_hooks.py): 1 when the call was answered here.
int rt_coop_start_host(Cpu *c);
int rt_coop_start_join(Cpu *c);
int rt_coop_start_config(Cpu *c);
int rt_coop_start_connection(Cpu *c);
// Before the game looks up the character or the Skell of a station that left, by party entry.
void rt_coop_start_left(Cpu *c);
// Before the game tells the world (x0) that a session is over: 1 to leave the call out, since there is no world.
int rt_coop_start_over(Cpu *c);

#endif
