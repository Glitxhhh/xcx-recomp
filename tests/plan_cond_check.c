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
int plan_log_term_check(const char *term) { return !strncmp(term, "log:", 4) && term[4]; }
int plan_log_hit(const char *regex) { return !strcmp(regex, log_hit); }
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

int main(void) {
    shapes();
    now();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
