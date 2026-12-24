// runtime/plan_cond.c on made-up game values: which texts are conditions of a test plan, and when they hold. No game.
// Built and run by tests/plan_cond_test.py.
#include "../runtime/plan_cond.c"

static int fails, checks;
#define WANT(c, ...) (checks++, (c) ? 0 : (fails++, printf("%d: ", __LINE__), printf(__VA_ARGS__), puts("")))
#define OK(c) WANT(plan_cond_ok(c), "refused: %s", c)
#define NO(c) WANT(!plan_cond_ok(c), "taken: %s", c)
#define HOLDS(c) WANT(plan_cond_ok(c) && plan_cond_now(c), "does not hold: %s", c)
#define FALSE(c) WANT(plan_cond_ok(c) && !plan_cond_now(c), "holds or is refused: %s", c)

// ---- what the game has: a flag store with one value, the event state, the log terms that have matched
static int readable = 1;
static uint32_t flag_value = 2, event_state;
static const char *log_hit = "";
int dev_state_flag(uint32_t bits, uint32_t index, uint32_t *out) {
    return readable && bits == 2 && index == 1234 ? (*out = flag_value, 1) : 0;
}
int dev_state_flag_ok(uint32_t bits, uint32_t index, uint32_t value) { return index < 5000 && (bits == 32 || value < 1u << bits); }
int dev_state_event(uint32_t *out) { return readable ? (*out = event_state, 1) : 0; }

// ---- a leader and the enemy they target, 0 when there is none
enum { ME = 100, FOE = 200 };
static uint64_t leader = ME, target = FOE;
static uint32_t fights = 1, row = 1900, aim = 3, hp[2] = {1, 60001}, most[2] = {1000, 100000}, tp = 3000, charge = 1, cursor = 141, od_hits = 65;
static float dist = 7.2f, od_left = 12.5f, place[3] = {10, 500, -20};
static BattleBuff buffs[3] = {{30, 5, 12.5f, 0}, {99, 1, INFINITY, 0}, {46, 5, 20, 3}};
static int n_buffs = 3, standing = 1;
uint64_t battle_actor_leader(void) { return leader; }
int battle_actor_target(uint64_t a, uint64_t *out) { return a == ME && readable ? (*out = target, 1) : 0; }
int battle_actor_fighting(uint64_t a, uint32_t *out) { return a == ME && readable ? (*out = fights, 1) : 0; }
int battle_actor_row(uint64_t a, uint32_t *out) { return a == FOE && row ? (*out = row, 1) : 0; }
int battle_actor_aim(uint64_t a, uint32_t *out) { return a == ME && readable ? (*out = aim, 1) : 0; }
int battle_actor_dist(uint64_t a, uint64_t b, float *out) { return a == ME && b == FOE ? (*out = dist, 1) : 0; }
int battle_actor_hp(uint64_t a, uint32_t *now, uint32_t *max) {
    return (a == ME || a == FOE) && readable ? (*now = hp[a == FOE], *max = most[a == FOE], 1) : 0;
}
int battle_actor_tp(uint64_t a, uint32_t *out) { return a == ME ? (*out = tp, 1) : 0; }
int battle_actor_art(uint64_t a, uint32_t art, uint32_t *out) { return a == ME && art == 141 ? (*out = charge, 1) : 0; }
int battle_actor_cursor(uint64_t a, uint32_t *out) { return a == ME ? (*out = cursor, 1) : 0; }
int battle_actor_buffs(uint64_t a, BattleBuff *out) { return a == ME && readable ? (memcpy(out, buffs, sizeof buffs), n_buffs) : -1; }
int battle_overdrive(uint32_t *hits, float *left) { return *hits = od_hits, *left = od_left, readable; }
int dev_warp_player_pos(float p[3]) { return memcpy(p, place, sizeof place), standing; }

static int asked;   // log terms looked at
int plan_log_term_check(const char *term) { return !strncmp(term, "log:", 4) && term[4]; }
int plan_log_hit(const char *regex) { return asked++, !strcmp(regex, log_hit); }
int plan_log_terms(const char *cond) {
    int n = 0;
    for (const char *p = cond; (p = strstr(p, "log:")); p += 4) n++;
    return n;
}

static void shapes(void) {
    OK("event==0"), OK("event=0/40"), OK("flag:2:1234>=2"), OK("event!=0|flag:1:7==1/3"), OK("log:x|event>1");
    NO(""), NO("/5"), NO("event"), NO("event=="), NO("event==-1"), NO("event==1x"), NO("event==4294967296"), NO("evnt==1");
    NO("event==0/0"), NO("event==0/"), NO("event==0/10000001"), NO("event==0|"), NO("|event==0"), NO("event==0||event==1");
    NO("flag:3:1==1"), NO("flag:2:1234==4"), NO("flag:2:5000==1"), NO("flag:2:x==1"), NO("log:");
    char many[160] = "log:a";
    for (int i = 0; i < 8; i++) strcat(many, "|log:a");
    NO(many);   // nine log terms
    char deep[200];
    memset(deep, '0', sizeof deep - 1), memcpy(deep, "event==", 7), deep[sizeof deep - 1] = 0;
    NO(deep);
    WANT(plan_count_ok("1") && plan_count_ok("10000000") && !plan_count_ok("0") && !plan_count_ok("+1") && !plan_count_ok(""),
         "frame counts");
}

static void now(void) {
    static const struct { const char *cond; int at[3]; } ops[] = {   // with the event state 4, 5 and 6
        {"event==5", {0, 1, 0}}, {"event=5", {0, 1, 0}}, {"event!=5", {1, 0, 1}}, {"event>=5", {0, 1, 1}},
        {"event<=5", {1, 1, 0}}, {"event>5", {0, 0, 1}}, {"event<5", {1, 0, 0}},
    };
    for (size_t i = 0; i < sizeof ops / sizeof *ops; i++)
        for (int k = 0; k < 3; k++) {
            event_state = (uint32_t)k + 4;
            WANT(plan_cond_now(ops[i].cond) == ops[i].at[k], "%s with %u", ops[i].cond, event_state);
        }
    event_state = 0;
    HOLDS("event==0/40"), HOLDS("event==1|flag:2:1234==2"), FALSE("event==1|flag:2:1234==1");
    readable = 0;
    FALSE("event==0"), FALSE("event!=0"), FALSE("flag:2:1234<3");   // what cannot be read holds for nothing
    readable = 1;
    log_hit = "ready";
    HOLDS("log:ready"), FALSE("log:other"), HOLDS("event==1|log:ready");
}

static void joined(void) {
    event_state = 0, log_hit = "";
    HOLDS("event==0&flag:2:1234==2"), FALSE("event==0&event==1"), FALSE("event==1&event==0"), HOLDS("event==1&event==2|event==0/3");
    HOLDS("event==0|event==1&event==2"), FALSE("event==1|event==0&event==2");   // '&' binds tighter
    NO("event==0&"), NO("&event==0"), NO("event==0&&event==0"), NO("event==0&x==1");
    asked = 0;
    WANT(!plan_cond_now("event==1&log:a|log:b&event==1") && asked == 2, "every log term is looked at: %d of 2", asked);
    log_hit = "a";
    HOLDS("event==0&log:a"), FALSE("event==1&log:a"), OK("log:a\\x26b"), NO("log:a&b");
}

static void fight(void) {
    HOLDS("battle==1"), HOLDS("target==1900"), HOLDS("part==3"), HOLDS("tp>=3000"), HOLDS("cursor==141");
    HOLDS("dist==8"), HOLDS("hp==1"), HOLDS("foehp==61"), HOLDS("foehpleft==60001");   // rounded up; each name as a whole
    HOLDS("hits==65"), HOLDS("clock==13"), HOLDS("art:141==1"), FALSE("art:142==0");
    HOLDS("buff:30==13"), HOLDS("buff:99==9999"), HOLDS("buff:31==0"), HOLDS("decoy==3"), HOLDS("near:7,-24==5"), HOLDS("near:10.0,-20==0");
    HOLDS("art:141>=1&dist<=8&tp>2000|battle==0");
    NO("hpx==1"), NO("h==1"), NO("foe==1"), NO("battle"), NO("battle=="), NO("art:==1"), NO("art:0==1"), NO("art:65536==1"), NO("buff:x==1");
    NO("near:1==1"), NO("near:1,==1"), NO("near:1, 2==1"), NO("near:nan,1==1"), NO("near:1,100001==1"), NO("near:1,2,3==1"), NO("near:0x10,1==1"), NO("near:1,1e3==1"), NO("near:-,1==1"), NO("near:1-2,1==1"), NO("dist==1.5");
    n_buffs = 1, hp[0] = 0, od_hits = 0, od_left = 0;
    HOLDS("decoy==0"), HOLDS("hp==0"), HOLDS("hits==0"), HOLDS("clock==0");
    dist = od_left = place[0] = buffs[0].left = NAN;   // not a number: not read
    FALSE("dist>=0"), FALSE("clock>=0"), FALSE("near:0,0>=0"), FALSE("buff:30>=0");
    fights = 0;
    HOLDS("battle==0");
    // no target: 0 for whom and which part, nothing to measure
    target = 0;
    HOLDS("target==0"), HOLDS("part==0"), FALSE("dist<=1000"), FALSE("foehp<=100"), FALSE("foehpleft>=0");
    target = FOE, row = 0;
    FALSE("target==0");   // there is one, but not to be read
    static const char *const all[] = {"battle==0", "battle==1", "target==0", "target!=0", "part>=0", "hp>=0", "foehp>=0", "buff:30>=0", "decoy>=0", "hits>=0", "clock>=0"};
    readable = 0;
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) FALSE(all[i]);
    readable = 1, leader = 0, standing = 0;   // the title, a load
    static const char *const none[] = {"battle==0", "target==0", "part==0", "tp>=0", "cursor>=0", "hp>=0", "dist>=0", "art:141>=0",
                                       "buff:30==0", "decoy==0", "near:0,0>=0"};
    for (size_t i = 0; i < sizeof none / sizeof *none; i++) FALSE(none[i]);
}

int main(void) {
    shapes();
    now();
    joined();
    fight();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
