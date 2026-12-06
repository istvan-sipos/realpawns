#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "store.h"
#include "game.h"
#include "patch.h"

struct entry {
    struct rp_clone c;
    FILETIME        mtime;
    DWORD           size;
    int             seen;     /* rescan mark */
};

struct pending { uint32_t key, origin; };

static char            g_dir[MAX_PATH];   /* with trailing backslash */
static struct entry   *g_entries;
static int             g_count, g_cap;
static struct pending  g_pending[16];
static int             g_npending;
static uint32_t        g_next = 1;        /* next clone number */
static int             g_copy_main;       /* main pawn copy asked for */
static uint32_t        g_copy_key;        /* its clone key, once given */
static uint32_t        g_left[8];         /* clones that left the party */
static int             g_nleft;
static CRITICAL_SECTION g_lock;
static int             g_lock_ready;

static const char k_header_fmt[] = "<!-- realpawns clone of %08X -->\n";

/* ---- files -------------------------------------------------------------- */

static int read_file(const char *path, char **buf, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char *b = NULL;
    long n = -1;
    if (fseek(f, 0, SEEK_END) == 0) n = ftell(f);
    if (n > 0 && n < (8L << 20) && fseek(f, 0, SEEK_SET) == 0 &&
        (b = malloc((size_t)n + 1)) && fread(b, 1, (size_t)n, f) == (size_t)n) {
        fclose(f);
        b[n] = 0;
        *buf = b;
        *len = (size_t)n;
        return 0;
    }
    free(b);
    fclose(f);
    return -1;
}

static int write_file(const char *path, const char *a, size_t alen,
                      const char *b, size_t blen)
{
    char tmp[MAX_PATH + 8];
    _snprintf(tmp, sizeof tmp, "%s.tmp", path);
    tmp[sizeof tmp - 1] = 0;
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(a, 1, alen, f) == alen && fwrite(b, 1, blen, f) == blen;
    ok = (fclose(f) == 0) && ok;
    if (!ok || !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(tmp);
        return -1;
    }
    return 0;
}

static void clone_path(char *out, size_t n, uint32_t key)
{
    _snprintf(out, n, "%s%08X.xml", g_dir, key);
    out[n - 1] = 0;
}

static int hex8_name(const char *fn, uint32_t *key)
{
    /* exactly "XXXXXXXX.xml" */
    if (strlen(fn) != 12 || _stricmp(fn + 8, ".xml") != 0) return 0;
    uint32_t v = 0;
    for (int i = 0; i < 8; i++) {
        char c = fn[i];
        int d = (c >= '0' && c <= '9') ? c - '0' :
                (c >= 'a' && c <= 'f') ? c - 'a' + 10 :
                (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        v = (v << 4) | (uint32_t)d;
    }
    *key = v;
    return 1;
}

/* ---- counter ------------------------------------------------------------ */

static void counter_path(char *out, size_t n)
{
    _snprintf(out, n, "%snext_id.txt", g_dir);
    out[n - 1] = 0;
}

static void counter_read(void)
{
    char path[MAX_PATH + 16];
    counter_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    unsigned long v = 0;
    if (fscanf(f, "%lu", &v) == 1 && v > g_next) g_next = (uint32_t)v;
    fclose(f);
}

static int counter_write(void)
{
    char path[MAX_PATH + 16], txt[32];
    counter_path(path, sizeof path);
    int n = _snprintf(txt, sizeof txt, "%u\n", g_next);
    return write_file(path, txt, (size_t)n, "", 0);
}

/* ---- cache -------------------------------------------------------------- */

static struct entry *find(uint32_t key)
{
    for (int i = 0; i < g_count; i++)
        if (g_entries[i].c.key == key) return &g_entries[i];
    return NULL;
}

static struct entry *slot_for(uint32_t key)
{
    struct entry *e = find(key);
    if (e) return e;
    if (g_count == g_cap) {
        int cap = g_cap ? g_cap * 2 : 64;
        struct entry *n = realloc(g_entries, (size_t)cap * sizeof *n);
        if (!n) return NULL;
        g_entries = n;
        g_cap = cap;
    }
    e = &g_entries[g_count++];
    memset(e, 0, sizeof *e);
    e->c.key = key;
    return e;
}

static void bump_next(uint32_t key)
{
    uint32_t n = (key & RP_CLONE_MAX) + 1;
    if (n > g_next) g_next = n;
}

/* Parse a clone file.  0 on success, else a negative code. */
static int load_clone(const char *path, uint32_t key, struct rp_clone *out)
{
    char *buf;
    size_t len;
    if (read_file(path, &buf, &len) != 0) return -100;
    unsigned origin = 0;
    int rc = 0;
    if (sscanf(buf, "<!-- realpawns clone of %8x -->", &origin) != 1)
        rc = -103;
    if (rc == 0) rc = rp_parse_cmc(buf, len, &out->pawn);
    free(buf);
    if (rc == 0 && out->pawn.key != key) rc = -101;
    if (rc == 0 && (out->pawn.level < 1 || out->pawn.level > 200)) rc = -104;
    out->key = key;
    out->origin = origin;
    return rc;
}

static int scan(int verbose)
{
    for (int i = 0; i < g_count; i++) g_entries[i].seen = 0;

    char pat[MAX_PATH + 16];
    _snprintf(pat, sizeof pat, "%s*.xml", g_dir);
    pat[sizeof pat - 1] = 0;
    int added = 0, updated = 0, legacy = 0;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            uint32_t key;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!hex8_name(fd.cFileName, &key)) continue;
            if (!rp_key_clone(key)) {
                if (rp_key_vanilla(key) || rp_key_story(key)) legacy++;
                continue;
            }
            bump_next(key);
            struct entry *e = find(key);
            if (e && CompareFileTime(&e->mtime, &fd.ftLastWriteTime) == 0 &&
                e->size == fd.nFileSizeLow) {
                e->seen = 1;
                continue;
            }
            char path[MAX_PATH + 16];
            _snprintf(path, sizeof path, "%s%s", g_dir, fd.cFileName);
            path[sizeof path - 1] = 0;
            struct rp_clone c;
            int rc = load_clone(path, key, &c);
            if (rc != 0) {
                /* keep a previously good copy out of the lists too */
                if (e) e->seen = 0;
                patch_logf("store: skipping %s (error %d)", fd.cFileName, rc);
                continue;
            }
            int is_new = e == NULL;
            e = slot_for(key);
            if (!e) continue;
            e->c = c;
            e->mtime = fd.ftLastWriteTime;
            e->size = fd.nFileSizeLow;
            e->seen = 1;
            if (is_new) added++; else updated++;
            if (verbose >= 2 || (!is_new && verbose))
                patch_logf("store: %08X '%s' lv %u (clone of %08X) %s",
                           key, c.pawn.name, c.pawn.level, c.origin,
                           is_new ? "loaded" : "reloaded");
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }

    int removed = 0;
    for (int i = 0; i < g_count; ) {
        if (g_entries[i].seen) { i++; continue; }
        if (verbose)
            patch_logf("store: %08X '%s' gone from the folder",
                       g_entries[i].c.key, g_entries[i].c.pawn.name);
        g_entries[i] = g_entries[--g_count];
        removed++;
    }
    if (verbose >= 2 && legacy)
        patch_logf("store: ignoring %d file(s) from realpawns 1.2 or older "
                   "(keys 10.../2...); they can be deleted", legacy);
    return added + updated + removed;
}

/* ---- public ------------------------------------------------------------- */

void store_init(const char *dll_dir)
{
    if (!g_lock_ready) {
        InitializeCriticalSection(&g_lock);
        g_lock_ready = 1;
    }
    _snprintf(g_dir, sizeof g_dir, "%srealpawns\\", dll_dir);
    g_dir[sizeof g_dir - 1] = 0;
    if (!CreateDirectoryA(g_dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
        patch_logf("store: cannot create %s (err %lu)", g_dir, GetLastError());
        g_dir[0] = 0;
        return;
    }
    counter_read();
    EnterCriticalSection(&g_lock);
    scan(2);
    LeaveCriticalSection(&g_lock);
    patch_logf("store: %d clone(s) in %s, next clone number %u",
               g_count, g_dir, g_next);
}

void store_rescan(void)
{
    if (!g_lock_ready || !g_dir[0]) return;
    EnterCriticalSection(&g_lock);
    scan(1);
    LeaveCriticalSection(&g_lock);
}

const struct rp_clone *store_get(uint32_t key)
{
    if (!g_lock_ready) return NULL;
    EnterCriticalSection(&g_lock);
    struct entry *e = find(key);
    LeaveCriticalSection(&g_lock);
    /* the cache only changes on the game thread, the same thread the rift
     * hooks run on */
    return e ? &e->c : NULL;
}

int store_origin(uint32_t key, uint32_t *origin)
{
    const struct rp_clone *c = store_get(key);
    if (c) { *origin = c->origin; return 1; }
    for (int i = 0; i < g_npending; i++)
        if (g_pending[i].key == key) { *origin = g_pending[i].origin; return 1; }
    return 0;
}

int store_by_level(int level, uint32_t *keys, int max)
{
    int n = 0;
    if (!g_lock_ready) return 0;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < g_count && n < max; i++)
        if (g_entries[i].c.pawn.level == level) keys[n++] = g_entries[i].c.key;
    LeaveCriticalSection(&g_lock);
    /* newest first */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && keys[j] > keys[j - 1]; j--) {
            uint32_t t = keys[j]; keys[j] = keys[j - 1]; keys[j - 1] = t;
        }
    return n;
}

uint32_t store_new_clone(uint32_t origin)
{
    if (!g_lock_ready || !g_dir[0]) return 0;
    if (g_next > RP_CLONE_MAX) {
        patch_logf("clone: all %u clone numbers are used up", RP_CLONE_MAX);
        return 0;
    }
    uint32_t key = RP_CLONE_BASE | g_next;
    g_next++;
    if (counter_write() != 0) {
        g_next--;
        patch_logf("clone: cannot write %snext_id.txt", g_dir);
        return 0;
    }
    if (g_npending == (int)(sizeof g_pending / sizeof g_pending[0])) {
        memmove(g_pending, g_pending + 1, sizeof g_pending - sizeof g_pending[0]);
        g_npending--;
    }
    g_pending[g_npending].key = key;
    g_pending[g_npending].origin = origin;
    g_npending++;
    return key;
}

static void store_forget(uint32_t key)
{
    for (int i = 0; i < g_npending; i++)
        if (g_pending[i].key == key) {
            g_pending[i] = g_pending[--g_npending];
            return;
        }
}

int store_clones_of(uint32_t origin, uint32_t *keys, int max)
{
    int n = 0;
    if (!g_lock_ready) return 0;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < g_count && n < max; i++)
        if (g_entries[i].c.origin == origin) keys[n++] = g_entries[i].c.key;
    LeaveCriticalSection(&g_lock);
    return n;
}

int store_count(void)
{
    return g_count;
}

/* Where a capture came from: party slot 2/3, the main pawn (1), or the
 * recently used pawns (0). */
static const char *where(int slot)
{
    static const char *const W[] = { "left the party", "main pawn", "slot 2", "slot 3" };
    return slot >= 0 && slot <= 3 ? W[slot] : "?";
}

static void log_capture(int slot, const struct rp_clone *c, const char *what)
{
    static const char *const INCLN[RP_INCL] = {
        "Scather", "Medicant", "Mitigator", "Challenger", "Utilitarian",
        "Guardian", "Nexus", "Pioneer", "Acquisitor" };
    const struct rp_pawn *p = &c->pawn;
    char incl[160] = "";
    int n = 0;
    for (int k = 0; p->has_incl && k < RP_INCL; k++)
        if (p->incl_status[k] && n < (int)sizeof incl - 32)
            n += _snprintf(incl + n, sizeof incl - n, "%s%s %.0f",
                           n ? ", " : "", INCLN[k], p->incl_value[k]);
    incl[sizeof incl - 1] = 0;
    patch_logf("capture: %s: '%s' %08X (clone of %08X) lv %u exp %u/%u, "
               "voc %u rank %u, DP %d, inclination %s: %s", where(slot), p->name,
               c->key, c->origin, p->level, p->exp, p->next_exp, p->job,
               p->job < RP_JOBS ? p->job_level[p->job] : 0, p->job_point,
               !p->has_incl ? "missing" : n ? incl : "none", what);
}

static int write_clone(int slot, struct rp_clone *cp, const char *blk,
                       size_t blen, const char *what);

static int capture_slot(int slot, const char *blk, size_t blen)
{
    struct rp_clone c;
    int rc = rp_parse_cmc(blk, blen, &c.pawn);
    if (rc != 0) {
        patch_logf("capture: %s: parse error %d, not saved", where(slot), rc);
        return 0;
    }
    uint32_t key = c.pawn.key;

    if (rp_key_vanilla(key)) {
        patch_logf("capture: %s: '%s' %08X: rift pawn, not kept (a "
                   "Wakestone makes it a clone)", where(slot), c.pawn.name, key);
        return 0;
    } else if (rp_key_clone(key)) {
        c.key = key;
        if (!store_origin(key, &c.origin)) {
            patch_logf("capture: %s: '%s' %08X: origin unknown (file "
                       "deleted?), not saved", where(slot), c.pawn.name, key);
            return 0;
        }
    } else {
        patch_logf("capture: %s: '%s' %08X is not a rift pawn clone, "
                   "skipped", where(slot), c.pawn.name, key);
        return 0;
    }
    return write_clone(slot, &c, blk, blen, "saved");
}

/* Write clone `c` (block `blk`) to its file and the cache. */
static int write_clone(int slot, struct rp_clone *cp, const char *blk,
                       size_t blen, const char *what)
{
    struct rp_clone c = *cp;
    if (c.pawn.level < 1 || c.pawn.level > 200) {
        patch_logf("capture: %s: '%s' %08X: level %u, not saved",
                   where(slot), c.pawn.name, c.key, c.pawn.level);
        return 0;
    }

    char path[MAX_PATH + 16], hdr[64];
    clone_path(path, sizeof path, c.key);
    int hl = _snprintf(hdr, sizeof hdr, k_header_fmt, c.origin);
    if (write_file(path, hdr, (size_t)hl, blk, blen) != 0) {
        patch_logf("capture: %s: cannot write %s", where(slot), path);
        return 0;
    }

    WIN32_FILE_ATTRIBUTE_DATA fa;
    int have_fa = GetFileAttributesExA(path, GetFileExInfoStandard, &fa);
    EnterCriticalSection(&g_lock);
    struct entry *e = slot_for(c.key);
    if (e) {
        e->c = c;
        if (have_fa) {
            e->mtime = fa.ftLastWriteTime;
            e->size = fa.nFileSizeLow;
        }
        e->seen = 1;
    }
    LeaveCriticalSection(&g_lock);
    store_forget(c.key);
    log_capture(slot, &c, what);
    return 1;
}

/* Copy of `blk` with the value of scalar `name` set to `value`.  Caller
 * frees.  NULL when the scalar is missing. */
static char *set_scalar(const char *blk, size_t len, const char *name,
                        long long value, size_t *out_len)
{
    char tag[96];
    int tl = _snprintf(tag, sizeof tag, "name=\"%s\" value=\"", name);
    if (tl <= 0 || tl >= (int)sizeof tag) return NULL;
    const char *end = blk + len, *v = NULL;
    for (const char *p = blk; p + tl <= end; p++)
        if (*p == 'n' && memcmp(p, tag, (size_t)tl) == 0) { v = p + tl; break; }
    if (!v) return NULL;
    const char *q = memchr(v, '"', (size_t)(end - v));
    if (!q) return NULL;
    char num[24];
    int nl = _snprintf(num, sizeof num, "%lld", value);
    size_t n = (size_t)(v - blk) + (size_t)nl + (size_t)(end - q);
    char *o = malloc(n);
    if (!o) return NULL;
    memcpy(o, blk, (size_t)(v - blk));
    memcpy(o + (v - blk), num, (size_t)nl);
    memcpy(o + (v - blk) + nl, q, (size_t)(end - q));
    *out_len = n;
    return o;
}

/* The main pawn's block becomes a new clone's file: its own key, and
 * mPawnType 0 (1 marks the player's own pawn).  The main pawn itself is
 * left as it is. */
static int copy_main(const char *blk, size_t blen)
{
    struct rp_clone c;
    int rc = rp_parse_cmc(blk, blen, &c.pawn);
    if (rc != 0 || !c.pawn.has_edit) {
        patch_logf("capture: main pawn: parse error %d%s, copy not saved "
                   "(retried at the next save)", rc,
                   rc ? "" : " (no mEdit)");
        return 0;
    }
    uint32_t origin = c.pawn.key;
    if (!g_copy_key) g_copy_key = store_new_clone(origin);
    if (!g_copy_key) {
        g_copy_main = 0;
        patch_logf("capture: main pawn: no clone number, copy dropped");
        return 0;
    }
    size_t l1, l2;
    char *t1 = set_scalar(blk, blen, "mRomPawnUniqueID", g_copy_key, &l1);
    char *t2 = t1 ? set_scalar(t1, l1, "mPawnType", 0, &l2) : NULL;
    free(t1);
    if (!t2 || rp_parse_cmc(t2, l2, &c.pawn) != 0 || c.pawn.key != g_copy_key) {
        free(t2);
        patch_logf("capture: main pawn: cannot rewrite its block, copy not "
                   "saved (retried at the next save)");
        return 0;
    }
    c.key = g_copy_key;
    c.origin = origin;
    int ok = write_clone(1, &c, t2, l2, "main pawn copied");
    free(t2);
    if (ok) {
        g_copy_main = 0;
        g_copy_key = 0;
    }
    return ok;
}

void store_request_main_copy(void)
{
    g_copy_main = 1;
    patch_logf("wakestone: main pawn: a copy is saved at the next save");
}

int store_main_copy_pending(void)
{
    return g_copy_main;
}

/* Key in live party slot `slot` (0 when no save is loaded). */
static uint32_t party_key(int slot)
{
    uint8_t *b = game_pbase();
    if (!b) return 0;
    return *(uint32_t*)(b + PARTY_PARAM_BASE +
                        (uint32_t)slot * PARTY_PARAM_STRIDE + PARAM_OFF_KEY);
}

void store_left_party(uint32_t key)
{
    if (!g_lock_ready || !rp_key_clone(key)) return;
    EnterCriticalSection(&g_lock);
    int i;
    for (i = 0; i < g_nleft && g_left[i] != key; i++) ;
    if (i == g_nleft) {
        if (g_nleft == (int)(sizeof g_left / sizeof *g_left)) {
            memmove(g_left, g_left + 1, (size_t)(g_nleft - 1) * sizeof *g_left);
            g_nleft--;
        }
        g_left[g_nleft++] = key;
    }
    LeaveCriticalSection(&g_lock);
}

/* Write each clone that left the party since the last save from its block in
 * mCloseFriendPawn (the recently used pawns): the game files a pawn's full
 * state there when it leaves, and strips the gear from the party slot it
 * leaves behind.  A clone back in the party (`live`) was captured from its
 * slot already.  Every mark is cleared: found or not, the list won't change
 * for it before it is hired again. */
static int capture_left(const char *xml, size_t len, const uint32_t live[2])
{
    uint32_t keys[8];
    EnterCriticalSection(&g_lock);
    int n = g_nleft;
    memcpy(keys, g_left, (size_t)n * sizeof *keys);
    g_nleft = 0;
    LeaveCriticalSection(&g_lock);

    int written = 0;
    for (int i = 0; i < n; i++) {
        uint32_t key = keys[i];
        if (key == live[0] || key == live[1]) continue;
        struct rp_span b;
        if (!rp_find_block_by_key(xml, len, "mCloseFriendPawn", key, &b)) {
            patch_logf("capture: %08X left the party but isn't in the recently "
                       "used pawns: keeps its last save", key);
            continue;
        }
        written += capture_slot(0, b.p, b.len);
    }
    return written;
}

int store_capture_save(const void *sav, int len)
{
    if (!g_lock_ready || !g_dir[0]) return 0;
    const uint8_t *b = sav;
    if (!b || len < 32) return 0;
    uint32_t real_size, comp_size;
    memcpy(&real_size, b + 4, 4);
    memcpy(&comp_size, b + 8, 4);
    if (comp_size == 0 || comp_size > (uint32_t)(len - 32) ||
        real_size == 0 || real_size > (64u << 20)) {
        patch_logf("capture: unexpected save header (real=%u comp=%u len=%d)",
                   real_size, comp_size, len);
        return 0;
    }
    char *xml = malloc(real_size);
    if (!xml) return 0;
    uLongf out_len = real_size;
    if (uncompress((Bytef*)xml, &out_len, b + 32, comp_size) != Z_OK ||
        out_len != real_size) {
        patch_logf("capture: inflate failed");
        free(xml);
        return 0;
    }

    struct rp_span blk[3];
    rp_find_party_blocks(xml, out_len, blk);
    int written = 0;
    uint32_t live[2] = { 0, 0 };
    for (int slot = 2; slot <= 3; slot++)
        if (blk[slot - 1].len && game_slot_alive(slot)) {
            written += capture_slot(slot, blk[slot - 1].p, blk[slot - 1].len);
            live[slot - 2] = party_key(slot);
        }
    written += capture_left(xml, out_len, live);
    if (g_copy_main) {
        if (blk[0].len) written += copy_main(blk[0].p, blk[0].len);
        else patch_logf("capture: main pawn block not found, copy not saved "
                        "(retried at the next save)");
    }
    free(xml);
    return written;
}
