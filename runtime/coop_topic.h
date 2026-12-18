// The session messages of the game's play session, between co-op games (docs/sim-online/provider.md, "The session
// messages").
//
// Beside its packets, the game's session has one message topic ("docs/__gs/m") on Nintendo's messaging service, where a
// game publishes three settings of the session and the others get them. The session does not become ready without it.
// Here the topic's service is this file: the game subscribes and publishes as it always does, the three values go to
// the other members by the adapter, and what comes from them reaches the game through the callbacks it subscribed with.
//
// Same thread as the provider: the online controller's. The game subscribes in a start and publishes in the
// controller's update, so the three hooks answer on that thread only. The game's other topics pass, on any thread.
#ifndef COOP_TOPIC_H
#define COOP_TOPIC_H

#include "coop_guest.h"

typedef struct {
    uint8_t can_join, in_progress, flag;    // "cp", "ip" and "ebf" in the game's own message, each 0 or 1
} CoopTopicValue;

int coop_topic_register(void);          // before hostfn_seal
// A new topic service for one session: the object the provider gives the game. {0, 0} when one is there already.
CoopPair coop_topic_new(Cpu *c);
// Binds the subscription once the game's controller has its subscriber, and gives it the topic's first value and
// "ready". Once per update. 1 while all is well, 0 when the subscription failed.
int coop_topic_pump(Cpu *c, uint64_t controller);
int coop_topic_ready(void);             // the game took the first value and works with the topic
// What this game wants published since the last call: 1 and the value. The publication stays pending until done().
int coop_topic_take(CoopTopicValue *out);
void coop_topic_done(Cpu *c, int published);
// A value another member published. 0: not yet (the subscription is still starting), ask again.
int coop_topic_receive(Cpu *c, const CoopTopicValue *value);
// Ends the subscription: 1 when the game has nothing of it queued any more, 0 to ask again at the next update.
int coop_topic_close(Cpu *c);
void coop_topic_free(Cpu *c);           // after the close, or when the session did not come to be

// The game's three functions on a topic (recomp/coop_hooks.py): 1 when the topic is this one and was answered.
int rt_coop_topic_allocator(Cpu *c);
int rt_coop_topic_subscribe(Cpu *c);
int rt_coop_topic_publish(Cpu *c);

#endif
