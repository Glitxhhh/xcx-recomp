// Built-in mods (docs/builtin-mods.md): mods shipped inside xcx.exe and put in the mods folder at every start, before
// any mod is read. Each is a game-file mod like any other (mod.json, library.ini, romfs/), managed in the F1 Mods tab
// and XCX Setup, with three differences:
// - library.ini builtin = 1: Remove is grayed (it can't be downloaded again); it can only be turned off;
// - library.ini default = on|off: whether it is on after its first install (the Classic group's parts are off); from
//   then on, on or off is the player's choice and no later build changes it;
// - its files are the ones in this build: every start compares each file in mods/<id>/ with the bytes built in, writes
//   back any that differ or are missing, and deletes files under its romfs/ the build doesn't have. The runtime code
//   a built-in part switches on (its mod.json features) assumes exactly these rows and patches, so a hand-edited copy
//   never runs; an author who wants a changed one copies it under another id.
//
// Sources: tools/data/builtin-mods/<id>/ holds mod.json, library.ini and files/, which is installed as romfs/.
// tools/gen_builtin_mods.py writes runtime/builtin_mods_files.inc (the list and one #embed per file);
// tests/builtin_mods_test.py checks that it is current.
//
// mods/builtin-mods.txt lists the parts installed once, so a first install is told from a part the player turned off.
// A listed part this build no longer ships is turned off and its folder deleted (it can't be removed by hand).
// XCX_BUILTIN_MODS=0: none of this. A mods folder that is a link to another place (test instances share Game\mods)
// is never written from here.
#include "builtin_mods.h"
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *mod;    // the part's id: its folder under mods/
    const char *path;   // below the folder: mod.json, library.ini, romfs/...
    const unsigned char *data;
    size_t size;
} BuiltinFile;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"   // the runtime builds as C17; clang has #embed in every mode
#ifndef BUILTIN_MODS_FILES   // tests/builtin_mods_check.c gives a list of its own
#define BUILTIN_MODS_FILES "builtin_mods_files.inc"
#endif
#include BUILTIN_MODS_FILES
#pragma clang diagnostic pop

#define RECORD "builtin-mods.txt"

// Whether the text (a record file or a library.ini) has the line `key` alone, or `key = value` when value is given.
static int has_line(const char *text, size_t n, const char *key, const char *value) {
    size_t kl = strlen(key);
    for (const char *p = text, *end = text + n; p < end;) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *e = nl ? nl : end;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        const char *le = e;
        while (le > p && (le[-1] == '\r' || le[-1] == ' ' || le[-1] == '\t')) le--;
        if ((size_t)(le - p) >= kl && !strncmp(p, key, kl)) {
            const char *v = p + kl;
            if (!value) {
                if (v == le) return 1;
            } else {
                while (v < le && (*v == ' ' || *v == '\t')) v++;
                if (v < le && *v == '=') {
                    for (v++; v < le && (*v == ' ' || *v == '\t'); v++) {}
                    if ((size_t)(le - v) == strlen(value) && !strncmp(v, value, (size_t)(le - v))) return 1;
                }
            }
        }
        p = nl ? nl + 1 : end;
    }
    return 0;
}

// Writes the file when it is missing or differs from the built-in bytes; 1 when written, -1 when it could not be.
static int put_file(const char *root, const BuiltinFile *f) {
    char path[1400];
    snprintf(path, sizeof path, "%s/%s/%s", root, f->mod, f->path);
    uint64_t n = 0;
    uint8_t *have = plat_file_read(path, &n);
    // An empty file reads as NULL: it is the same when one is there.
    int same = have ? n == f->size && !memcmp(have, f->data, f->size) : !f->size && plat_fs_kind(path) == PLAT_FS_FILE;
    free(have);
    if (same) return 0;
    char dir[1400];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        plat_file_mkdir_p(dir);
    }
    return plat_file_write_atomic(path, f->data, f->size) ? 1 : -1;
}

typedef struct {
    const char *mod;
    char rel[700];   // below mods/<mod>/, the folder being listed (romfs/...)
    int deleted;
} Sweep;

static int built_in(const char *mod, const char *rel) {
    for (size_t i = 0; i < BUILTIN_COUNT; i++)
        if (!strcmp(builtin_files[i].mod, mod) && !strcmp(builtin_files[i].path, rel)) return 1;
    return 0;
}

static void sweep_dir(const char *root, Sweep *s);

static int sweep_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Sweep *s = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 1;
    char rel[700];
    snprintf(rel, sizeof rel, "%s/%s", s->rel, name);
    const char *root = romfs_mods_dir();
    char path[1400];
    snprintf(path, sizeof path, "%s/%s/%s", root, s->mod, rel);
    if (kind == PLAT_FS_DIR) {
        Sweep sub = {s->mod, "", 0};
        snprintf(sub.rel, sizeof sub.rel, "%s", rel);
        sweep_dir(root, &sub);
        s->deleted += sub.deleted;
        plat_fs_rmdir(path);   // only when it is empty now
    } else if (!built_in(s->mod, rel)) {   // a file or a link this build doesn't ship: never followed, just removed
        plat_fs_unlink(path);
        s->deleted++;
    }
    return 1;
}

static void sweep_dir(const char *root, Sweep *s) {
    char path[1400];
    snprintf(path, sizeof path, "%s/%s/%s", root, s->mod, s->rel);
    plat_fs_list(path, sweep_entry, s);
}

// Deletes a part's folder this build no longer ships (files, then folders; links removed, never followed).
static void remove_part(const char *root, const char *mod) {
    Sweep s = {mod, "", 0};
    char path[1400];
    snprintf(path, sizeof path, "%s/%s", root, mod);
    plat_fs_list(path, sweep_entry, &s);   // nothing is built in for it any more: every file goes
    plat_fs_rmdir(path);
}

static int listed_before(const char *mod, size_t i) {
    for (size_t k = 0; k < i; k++)
        if (!strcmp(builtin_files[k].mod, mod)) return 1;
    return 0;
}

// The part's library.ini text, built in (NULL when it has none).
static const BuiltinFile *part_file(const char *mod, const char *path) {
    for (size_t i = 0; i < BUILTIN_COUNT; i++)
        if (!strcmp(builtin_files[i].mod, mod) && !strcmp(builtin_files[i].path, path)) return &builtin_files[i];
    return NULL;
}

void builtin_mods_install(void) {
    const char *e = cfg_get("XCX_BUILTIN_MODS");
    if (e && !strcmp(e, "0")) return;
    const char *root = romfs_mods_dir();
    if (!root) return;
    if (plat_fs_kind(root) == PLAT_FS_LINK) {
        rt_log("built-in mods: the mods folder is a link to another place; not installed from here");
        return;
    }
    plat_file_mkdir_p(root);
    char rec_path[1200];
    snprintf(rec_path, sizeof rec_path, "%s/%s", root, RECORD);
    uint64_t rn = 0;
    char *rec = (char *)plat_file_read(rec_path, &rn);
    char out[4096];
    size_t on = (size_t)snprintf(out, sizeof out,
                                 "# Mods that come with XCX Recomp, installed once (runtime/builtin_mods.c). Each one's "
                                 "files are put back at every start; it can be turned off, not removed.\n");
    int changed = 0;
    for (size_t i = 0; i < BUILTIN_COUNT; i++) {
        const char *mod = builtin_files[i].mod;
        if (listed_before(mod, i)) continue;
        int first = !rec || !has_line(rec, (size_t)rn, mod, NULL);
        char dir[1200];
        snprintf(dir, sizeof dir, "%s/%s/romfs", root, mod);
        plat_file_mkdir_p(dir);   // a game-file mod is known by its romfs folder, even an empty one
        int wrote = 0, failed = 0;
        for (size_t k = i; k < BUILTIN_COUNT; k++) {
            if (strcmp(builtin_files[k].mod, mod)) continue;
            int r = put_file(root, &builtin_files[k]);
            wrote += r > 0;
            failed += r < 0;
        }
        Sweep s = {mod, "romfs", 0};
        sweep_dir(root, &s);
        if (first) {
            const BuiltinFile *ini = part_file(mod, "library.ini");
            int default_on = ini && has_line((const char *)ini->data, ini->size, "default", "on");
            if (default_on) romfs_mods_set(mod, 1);
            rt_log("built-in mods: %s installed%s%s", mod, default_on ? " and on" : " (off until turned on)",
                   failed ? "; a file could NOT be written" : "");
            changed = 1;
        } else if (wrote || failed || s.deleted) {
            rt_log("built-in mods: %s: %d file(s) put back as built, %d not built in deleted%s", mod, wrote, s.deleted,
                   failed ? "; a file could NOT be written" : "");
            romfs_mods_reload();
        }
        if (on < sizeof out) on += (size_t)snprintf(out + on, sizeof out - on, "%s\n", mod);
    }
    // Parts an earlier build installed that this one doesn't ship: off, and their folders gone.
    for (const char *p = rec, *end = rec ? rec + rn : NULL; p && p < end;) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *le = nl ? nl : end;
        while (le > p && (le[-1] == '\r' || le[-1] == ' ')) le--;
        char id[65];
        size_t len = (size_t)(le - p);
        if (len && len < sizeof id && *p != '#') {
            memcpy(id, p, len);
            id[len] = 0;
            int shipped = 0;
            for (size_t i = 0; i < BUILTIN_COUNT && !shipped; i++)
                shipped = !strcmp(builtin_files[i].mod, id);
            if (!shipped && !strchr(id, '/') && !strchr(id, '\\') && strcmp(id, ".") && strcmp(id, "..")) {
                romfs_mods_set(id, 0);
                remove_part(root, id);
                rt_log("built-in mods: %s is no longer built in; turned off and its folder deleted", id);
                changed = 1;
            }
        }
        p = nl ? nl + 1 : end;
    }
    if (changed || !rec) plat_file_write_atomic(rec_path, out, on < sizeof out ? on : sizeof out - 1);
    free(rec);
}
