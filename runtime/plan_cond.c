// The test plan's conditions (plan_cond.h).
#include "plan_cond.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dev_state.h"
#include "plan_log.h"

// A frame count in a plan line: digits only, 1 to 10000000 (about 46 hours at 60 fps)
int plan_count_ok(const char *w) {
    if (!*w || strlen(w) > 12) return 0;
    for (const char *c = w; *c; c++)
        if (!isdigit((unsigned char)*c)) return 0;
    long v = atol(w);
    return v >= 1 && v <= 10000000;
}

// until / press / skipif conditions. One term: flag:<bits>:<index><op><value> (a flag store value, dev_state.c
// dev_state_flag), event<op><value> (the game's event state, dev_state_event) or log:<regex> (a line written to the
// log since the wait began, plan_log.cpp; until and press only); terms joined by '|' hold when any does; a trailing
// /<n> asks for n frames in a row. With check set, only whether the text is one (the plan's parse);
// otherwise whether it holds now, a value that cannot be read counting as not holding.
static int plan_term(const char *t, int check) {
    uint32_t have = 0, bits = 0, index = 0;
    const char *p;
    if (!strncmp(t, "log:", 4)) return check ? plan_log_term_check(t) : plan_log_hit(t + 4);
    if (!strncmp(t, "flag:", 5)) {
        char *e;
        if (!isdigit((unsigned char)t[5])) return 0;
        bits = (uint32_t)strtoul(t + 5, &e, 10);
        if (*e != ':' || !(bits == 1 || bits == 2 || bits == 4 || bits == 8 || bits == 16 || bits == 32)) return 0;
        const char *d = e + 1;
        if (!isdigit((unsigned char)*d)) return 0;
        unsigned long long ix = strtoull(d, &e, 10);
        if (ix > 0xFFFFFFFFull) return 0;
        index = (uint32_t)ix;
        p = e;
        if (!check && !dev_state_flag(bits, index, &have)) return 0;
    } else if (!strncmp(t, "event", 5)) {
        p = t + 5;
        if (!check && !dev_state_event(&have)) return 0;
    } else return 0;
    static const char *const ops[] = {"==", "!=", ">=", "<=", "=", ">", "<"};   // two-character ones first
    int k = 0, n = 0;
    for (; k < 7; k++)
        if (!strncmp(p, ops[k], n = (int)strlen(ops[k]))) break;
    if (k == 7 || !isdigit((unsigned char)p[n])) return 0;   // a whole number: no sign, no space
    char *e;
    unsigned long long vv = strtoull(p + n, &e, 10);
    if (*e || vv > 0xFFFFFFFFull) return 0;
    uint32_t v = (uint32_t)vv;
    if (check) return !bits || dev_state_flag_ok(bits, index, v);   // the index and the value fit the width
    const char *op = ops[k];
    if (!strcmp(op, "=") || !strcmp(op, "==")) return have == v;
    if (!strcmp(op, "!=")) return have != v;
    if (!strcmp(op, ">=")) return have >= v;
    if (!strcmp(op, "<=")) return have <= v;
    if (!strcmp(op, ">")) return have > v;
    if (!strcmp(op, "<")) return have < v;
    return 0;
}

// Any term holds now (check: every term is well formed, and the /<n> too).
static int cond_read(const char *cond, int check) {
    char buf[160];
    if (snprintf(buf, sizeof buf, "%s", cond) >= (int)sizeof buf) return 0;
    char *slash = strrchr(buf, '/');
    if (slash) {
        if (check && !plan_count_ok(slash + 1)) return 0;
        *slash = 0;
    }
    if (check && (!*buf || plan_log_terms(buf) > PLAN_LOG_TERMS)) return 0;
    for (char *t = buf; t;) {   // terms joined by '|'
        char *bar = strchr(t, '|');
        if (bar) *bar = 0;
        int ok = plan_term(t, check);
        if (check && !ok) return 0;
        if (!check && ok) return 1;
        t = bar ? bar + 1 : NULL;
    }
    return check;
}

int plan_cond_ok(const char *cond) { return cond_read(cond, 1); }
int plan_cond_now(const char *cond) { return cond_read(cond, 0); }
