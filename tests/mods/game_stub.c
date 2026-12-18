// The game side of the Lua host (runtime/mod_game.h) for its tests: with MOD_TEST_GAME set, three game events wait
// (two enemy.defeated, one zone.entered) once a package listens for them; actions are printed.
#include "mod_game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned wanted;
static int taken;
int mod_game_kind(const char *name) {
    return !strcmp(name,"enemy.defeated")?1:!strcmp(name,"save.loaded")?2:!strcmp(name,"zone.entered")?3:0;
}
void mod_game_want(int kind) { if (kind>0 && kind<MOD_GAME_KINDS) wanted|=1u<<kind; }
// MOD_TEST_GAME=fault: enemy.defeated rows 1, 2 and 3, with a save load before row 3 (mod_game_loads)
static uint32_t loads = 1;
uint32_t mod_game_loads(void) { return loads; }
// MOD_TEST_GAME=bench:N: N enemy.defeated events instead, for the driver's timing (tests/mods/driver.c)
static long bench_left = -1;
int mod_game_take(ModGameEvent *out) {
    const char *g = getenv("MOD_TEST_GAME");
    if (!g) return 0;
    if (!strcmp(g, "fault")) {
        static int next = 1;
        if (next > 3 || !(wanted >> 1 & 1)) return 0;
        if (next == 3) loads++;
        memset(out, 0, sizeof *out); out->kind = 1; strcpy(out->name, "enemy.defeated"); out->n = 1;
        strcpy(out->field[0], "row"); out->value[0] = (uint32_t)next++;
        return 1;
    }
    if (!strncmp(g, "bench:", 6)) {
        if (bench_left < 0) bench_left = atol(g + 6);
        if (!bench_left || !(wanted >> 1 & 1)) return 0;
        bench_left--;
        memset(out, 0, sizeof *out); out->kind = 1; strcpy(out->name, "enemy.defeated"); out->n = 3;
        strcpy(out->field[0], "row"); strcpy(out->field[1], "family"); strcpy(out->field[2], "kind");
        out->value[0] = 2021 + (uint32_t)(bench_left & 7); out->value[1] = 610; out->value[2] = 610;
        return 1;
    }
    static const struct { int kind; const char *name; uint32_t a,b,c; } script[]={{1,"enemy.defeated",2021,610,610},{3,"zone.entered",1501,0,0},{1,"enemy.defeated",2022,610,610}};
    while (taken<3 && !(wanted>>script[taken].kind&1)) taken++;
    if (taken>=3) return 0;
    memset(out,0,sizeof *out); out->kind=script[taken].kind; snprintf(out->name,sizeof out->name,"%s",script[taken].name);
    if (out->kind==1) { out->n=3; strcpy(out->field[0],"row"); strcpy(out->field[1],"family"); strcpy(out->field[2],"kind"); }
    else { out->n=2; strcpy(out->field[0],"zone"); strcpy(out->field[1],"from"); }
    out->value[0]=script[taken].a; out->value[1]=script[taken].b; out->value[2]=script[taken].c; taken++;
    return 1;
}
void mod_game_set_wake(void (*wake)(void)) { (void)wake; }
void mod_game_delivered(const ModGameEvent *e) { (void)e; }
int mod_game_flag(const char *owner,const char *name,uint32_t value) { printf("game: %s flag %s = %u\n",owner,name,value); return 1; }
int mod_game_give(const char *owner,uint32_t type,uint32_t id,uint32_t count) { printf("game: %s give %u %u %u\n",owner,type,id,count); return 1; }
int mod_game_toast(const char *owner,const char *text) { if (bench_left < 0) printf("game: %s toast %s\n",owner,text); return 1; }   // quiet in the bench
// A mod.json package named "refused" is left out as a data mod.
int mod_game_let_in(const char *owner) { return strcmp(owner,"refused") != 0; }
// One declared flag ("badge", 7) for every package.
int mod_game_flag_get(const char *owner,const char *name,uint32_t *value) { (void)owner; if (strcmp(name,"badge")) return 0; *value=7; return 1; }
int mod_game_value_get(const char *owner,const char *name,uint32_t *value) { (void)owner; if (strcmp(name,"kills")) return 0; *value=3; return 1; }
