/* vocation: vocation change for support pawns.
 *
 * The vocation screen (uGUIJobChange, vtable 0x01563728) has exactly two
 * rows and two character tabs: row 0 = the Arisen (left tab), row 1 =
 * party slot 1, the main pawn (right tab).  We keep the two rows and let
 * row 1 stand for any present pawn: every place in the screen's code that
 * turns row 1 into a party slot is patched to read `rp_vc_row1` instead.
 *
 * The character tab list gets one entry per target: the Arisen, then
 * every present pawn (slot 1, 2, 3).  Its values stay {0, 1, 1, 1} (the
 * row), so the screen's code never sees anything but rows 0 and 1;
 * Ins / PgUp (LB / RB) move the list cursor through the entries and stop
 * at the ends.  When the cursor lands on a different pawn, row 1's
 * per-pawn state (chosen vocation, changed flag, unlock costs) is swapped
 * out to `g_pend`, the new pawn's state swapped in, its models rebuilt
 * and the right tab renamed.  The right tab stays highlighted for every
 * pawn; its arrow stays enabled while there is a next pawn.  Changes for
 * every pawn are applied when the screen closes.
 *
 *   init  vtable[1] 0x00670130 wrapped: pick the targets before, fix the
 *         row-1 unlock costs after.
 *   A     0x006701F8 / 0x0067020B / 0x00670527 / 0x006707A6  init: row 1
 *         present test, current job, alive/actor test, name.
 *   B     0x0067220C  FUN_006721b0: row DP for the cost display.
 *   C     IMUL r,0x1660 sites 0x006734EC 0x006736F1 0x00673D62 0x006740D6
 *         0x00674430 (skill list, vocation list, list build, can-select).
 *   D     0x0067179B  unlock step: param whose DP pays the unlock cost.
 *   E     0x006717E4  unlock step: skip the shared (main pawn) unlock flag
 *         for a redirected row.
 *   F     0x006713AF  close: wait for the pawns' refresh flags.
 *   G     0x00674360  apply: replaced (every target's vocation).
 *   H     0x00670456  init: character tab list built with every target.
 *   I     0x00673830 / 0x00673920  tab callbacks (left / right): switch
 *         row 1 to the pawn under the cursor first.
 *   J     0x0067395C  right callback: right arrow stays enabled while a
 *         next pawn exists.
 *   K     0x0067331A  exit: any target with a pending change (not just
 *         rows 0 / 1) opens the confirmation.
 *   M     0x006747E5  mouse: clicking the right tab while on a pawn moves
 *         to the next pawn.
 *
 * See realpawns.md, "Vocation change via the character tabs". */

#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "vocation.h"
#include "game.h"
#include "patch.h"

#define VA_ACTORS_PTR    0x018DB4CCu
#define VA_VTBL_INIT     0x0156373Cu   /* uGUIJobChange vtable[1]       */
#define VA_INIT          0x00670130u
#define VA_FLAGS         0x014F9024u   /* s16[2][10] unlock flag ids    */
#define VA_COSTS         0x014F904Cu   /* s16[10] unlock DP cost        */
#define VA_SPECIAL_IDS   0x0153EA38u   /* s16[5], FUN_0044d580          */
#define VA_NO_TEXT       0x018B6908u   /* char*: missing message        */

#define PARAM_OFF_ARISEN 0xA76D0u
#define PBASE_OFF_REFRESH 0xAC3C0u     /* u32[4] per-slot model refresh */
#define PBASE_OFF_UNLOCK  0xAC6E4u     /* u32[] unlock flag bits        */
#define P_GONE   0x354u
#define P_SLOT   0x008u
#define P_JOB    0x010u
#define P_JOBLV  0x2CCu                /* u32[10] */
#define P_JOBNXT 0x31Cu                /* u32[10] */
#define P_NAMEID 0x704u
#define P_NAMEP  0x708u
#define P_NAME   0x70Cu

#define G_LAYOUT    0x104u             /* layout objects (tab labels)    */
#define G_COST      0x270u             /* s16[2][10]                     */
#define G_GAMESTART 0x298u             /* u8: character-creation mode   */
#define G_JOB       0x29Cu             /* s32[2] chosen job per row     */
#define G_CHANGED   0x2A4u             /* u8[2]                          */
#define G_TABS      0x2C0u             /* character tab list             */
#define L_CURSOR    0x09Cu

/* read by the asm shims */
uint32_t rp_vc_row1 = 1;              /* party slot shown in row 1 */
uint32_t rp_vc_off  = PARTY_PARAM_BASE + PARTY_PARAM_STRIDE;  /* its param offset */
uint8_t  rp_vc_has_next;              /* a pawn after the one in row 1 */

void *rp_vc_fn_init, *rp_vc_fn_442570, *rp_vc_fn_401280;
void *rp_vc_fn_671d00, *rp_vc_fn_77dd00, *rp_vc_fn_77dfb0;
void *rp_vc_fn_4e7fc0, *rp_vc_fn_674090;
void *rp_vc_res_a1, *rp_vc_res_a2, *rp_vc_res_a3ok, *rp_vc_res_a3no, *rp_vc_res_a4;
void *rp_vc_res_b, *rp_vc_res_f;
void *rp_vc_res_c1, *rp_vc_res_c2, *rp_vc_res_c3, *rp_vc_res_c4, *rp_vc_res_c5;
void *rp_vc_res_left, *rp_vc_res_right, *rp_vc_res_j;
void *rp_vc_res_k_none, *rp_vc_res_k_some, *rp_vc_res_m_go, *rp_vc_res_m_done;

/* Targets in tab order: g_slots[i] is the party slot of tab entry i. */
static uint32_t g_slots[4] = { 0, 1 };
static uint32_t g_count = 2;
static int32_t  g_values[4] = { 0, 1, 1, 1 };   /* tab values = rows */

/* Row-1 state of every pawn (slots 1..3) while the screen is open. */
struct pend {
    int32_t job;
    uint8_t changed;
    int16_t cost[10];
};
static struct pend g_pend[4];

static void set_row1(uint32_t slot)
{
    rp_vc_row1 = slot;
    rp_vc_off  = PARTY_PARAM_BASE + slot * PARTY_PARAM_STRIDE;
}

static uint8_t *slot_param(uint8_t *b, uint32_t slot)
{
    return slot == 0 ? b + PARAM_OFF_ARISEN
                     : b + PARTY_PARAM_BASE + slot * PARTY_PARAM_STRIDE;
}

static const uint8_t *actor_of(const uint8_t *param)
{
    const uint8_t *act = *(const uint8_t**)patch_va(VA_ACTORS_PTR);
    if (!act) return NULL;
    uint32_t idx = *(const uint32_t*)(param + P_SLOT);
    if (idx == 0) return *(const uint8_t**)(act + 0x99C);
    if (idx - 1 > 2) return NULL;
    return *(const uint8_t**)(act + 0x9A0 + (idx - 1) * 4);
}

/* Same test as FUN_0077da70. */
static int present(const uint8_t *param)
{
    return param[PARAM_OFF_ALIVE] && !param[P_GONE] && actor_of(param);
}

/* ---- per-pawn row-1 state ------------------------------------------- */

/* User rule: a vocation is locked for a pawn when its rank is 1 and its
 * next-rank threshold is 0.  The game never writes that for rift pawns
 * (they start with every vocation at rank 1 and a nonzero threshold), so
 * in practice they pay nothing. */
static int locked(const uint8_t *param, int j)
{
    return *(const uint32_t*)(param + P_JOBLV + j * 4) == 1 &&
           *(const uint32_t*)(param + P_JOBNXT + j * 4) == 0;
}

/* Row-1 unlock costs for `slot`.  The main pawn's come from the shared
 * unlock flags, exactly as init computes them; support pawns' from the
 * rule above. */
static void compute_costs(uint8_t *b, uint32_t slot, int16_t out[10])
{
    const int16_t *flags = (const int16_t*)patch_va(VA_FLAGS) + 10;
    const int16_t *costs = (const int16_t*)patch_va(VA_COSTS);
    const uint8_t *p = slot_param(b, slot);
    const uint32_t *bits = (const uint32_t*)(b + PBASE_OFF_UNLOCK);
    for (int j = 0; j < 10; j++) {
        int id = flags[j];
        if (id < 0) { out[j] = 0; continue; }
        if (slot == 1) {
            int set = id < 0x600 && (bits[id >> 5] & (0x80000000u >> (id & 31)));
            out[j] = set ? 0 : costs[j];
        } else {
            out[j] = locked(p, j) ? costs[j] : 0;
        }
    }
}

static void save_row1(const uint8_t *gui)
{
    struct pend *s = &g_pend[rp_vc_row1];
    s->job     = *(const int32_t*)(gui + G_JOB + 4);
    s->changed = gui[G_CHANGED + 1];
    memcpy(s->cost, gui + G_COST + 20, sizeof s->cost);
}

static void load_row1(uint8_t *gui)
{
    const struct pend *s = &g_pend[rp_vc_row1];
    *(int32_t*)(gui + G_JOB + 4) = s->job;
    gui[G_CHANGED + 1] = s->changed;
    memcpy(gui + G_COST + 20, s->cost, sizeof s->cost);
}

/* ---- game calls -------------------------------------------------------- */

/* FUN_00674090(gui, row, job): stdcall, builds the row's vocation models */
__attribute__((naked, used))
static void __cdecl call_build_models(uint8_t *gui, int row, int job)
{
    __asm__ (
        "pushl  12(%esp)               \n"   /* job */
        "pushl  12(%esp)               \n"   /* row */
        "pushl  12(%esp)               \n"   /* gui */
        "call   *_rp_vc_fn_674090      \n"   /* ret 0xC */
        "ret                           \n"
    );
}

/* text object vtable[0x54]: thiscall(text, a, b, len), ret 0x10 */
__attribute__((naked, used))
static void __cdecl call_set_text(void *obj, const char *s, int c, int len)
{
    __asm__ (
        "pushl  16(%esp)               \n"   /* len */
        "pushl  16(%esp)               \n"   /* c   */
        "pushl  20(%esp)               \n"   /* c   */
        "pushl  20(%esp)               \n"   /* s   */
        "movl   20(%esp), %ecx         \n"   /* obj */
        "movl   (%ecx), %eax           \n"
        "call   *0x54(%eax)            \n"
        "ret                           \n"
    );
}

/* The name init writes on a pawn's tab (0x006707A6..0x00670877). */
static const char *tab_name(uint8_t *b, const uint8_t *p)
{
    if (!present(p)) return "";
    int16_t id = (int16_t)*(const int32_t*)(p + P_NAMEID);
    int story = *(const int32_t*)(b + 0x30) < 1000;
    if (!story) {
        const int16_t *sp = (const int16_t*)patch_va(VA_SPECIAL_IDS);
        for (int i = 0; i < 5; i++) if (sp[i] == id) story = 1;
    }
    if (story && *(const int32_t*)(b + 0x16D8)) {
        const uint8_t *tbl = *(const uint8_t**)(b + 0xBE348);
        uint32_t n = *(const uint32_t*)(p + P_NAMEID);
        if (tbl && n < *(const uint32_t*)(tbl + 0x80))
            return *(const char**)(*(const uint8_t**)(tbl + 0x90) + n * 4);
        return *(const char**)patch_va(VA_NO_TEXT);
    }
    const uint8_t *q = *(const uint8_t**)(p + P_NAMEP);
    return q ? (const char*)(q + 8) : (const char*)(p + P_NAME);
}

static void set_row1_name(uint8_t *gui, uint8_t *b)
{
    const uint8_t *o = *(const uint8_t**)(gui + G_LAYOUT);
    if (!o || !(o = *(const uint8_t**)(o + 4)) ||
        !(o = *(const uint8_t**)(o + 0xE8)) ||
        !(o = *(const uint8_t**)(o + 0x2C)))
        return;
    const char *name = tab_name(b, slot_param(b, rp_vc_row1));
    if (!name) name = "";
    int c = (*(const int32_t*)(b + 0xA76DC) != 0) + 1;
    call_set_text((void*)o, name, c, (int)strlen(name));
}

/* ---- init wrapper ---------------------------------------------------- */

__attribute__((used))
static void __cdecl voc_open(uint8_t *gui)
{
    set_row1(1);
    g_slots[0] = 0; g_slots[1] = 1; g_count = 2;
    rp_vc_has_next = 0;
    memset(g_pend, 0, sizeof g_pend);
    uint8_t *b = game_pbase();
    if (!b || gui[G_GAMESTART]) return;

    uint32_t n = 1;
    for (uint32_t s = 1; s <= 3; s++)
        if (present(slot_param(b, s))) g_slots[n++] = s;
    g_count = n;
    if (n > 1) set_row1(g_slots[1]);

    for (uint32_t s = 1; s <= 3; s++) {
        g_pend[s].job = *(const int32_t*)(slot_param(b, s) + P_JOB);
        compute_costs(b, s, g_pend[s].cost);
    }
    char list[16] = "none";
    for (uint32_t i = 1, k = 0; i < n; i++) {
        if (k) list[k++] = ' ';
        list[k++] = (char)('0' + g_slots[i]);
        list[k] = 0;
    }
    patch_logf("vocation: pawn tab cycles through slot(s): %s", list);
}

__attribute__((used))
static void __cdecl voc_after_init(uint8_t *gui)
{
    if (rp_vc_row1 != 1) load_row1(gui);   /* init used slot 1's costs */
}

__attribute__((naked, used))
static void init_shim(void)
{
    __asm__ (
        "pushl  %ecx                   \n"   /* gui (kept for after) */
        "pushl  %ecx                   \n"
        "call   _voc_open              \n"
        "addl   $4, %esp               \n"
        "movl   (%esp), %ecx           \n"
        "call   *_rp_vc_fn_init        \n"   /* fastcall, plain ret */
        "call   _voc_after_init        \n"   /* arg still at (%esp) */
        "addl   $4, %esp               \n"
        "ret                           \n"
    );
}

/* ---- H: character tab list ------------------------------------------ */

/* args = FUN_004e7fc0's (gui, count, values); count is 2 when init found
 * row 1 present (it is the first target, so that matches g_count > 1). */
__attribute__((used))
static void __cdecl voc_tabs(uint32_t *args)
{
    const uint8_t *gui = (const uint8_t*)args[0];
    if (gui[G_GAMESTART] || args[1] < 2 || g_count < 2) return;
    args[1] = g_count;
    args[2] = (uint32_t)(uintptr_t)g_values;
}

__attribute__((naked, used))
static void tabs_shim(void)
{   /* replaces CALL FUN_004e7fc0 (stdcall gui, count, values) */
    __asm__ (
        "pushal                        \n"
        "leal   0x24(%esp), %eax       \n"   /* &args: 32 pushal + 4 ret */
        "pushl  %eax                   \n"
        "call   _voc_tabs              \n"
        "addl   $4, %esp               \n"
        "popal                         \n"
        "jmp    *_rp_vc_fn_4e7fc0      \n"
    );
}

/* ---- I: tab callbacks --------------------------------------------------- */

/* Returns 0 to run the Arisen tab's code (FUN_00673830), 1 for the pawn
 * tab's (FUN_00673920), after pointing row 1 at the pawn under the
 * cursor. */
__attribute__((used))
static int __cdecl voc_tab_pre(uint8_t *gui)
{
    const uint8_t *list = *(const uint8_t**)(gui + G_TABS);
    uint32_t idx = list ? *(const uint32_t*)(list + L_CURSOR) : 0;
    if (idx >= g_count) idx = g_count - 1;
    uint32_t slot = g_slots[idx];
    rp_vc_has_next = idx + 1 < g_count;
    if (slot == 0) return 0;
    if (slot != rp_vc_row1) {
        uint8_t *b = game_pbase();
        if (!b) return 1;
        uint32_t old = rp_vc_row1;
        save_row1(gui);
        set_row1(slot);
        load_row1(gui);
        call_build_models(gui, 1, g_pend[slot].job);
        set_row1_name(gui, b);
        patch_logf("vocation: pawn tab: slot %u -> %u", old, slot);
    }
    return 1;
}

__attribute__((naked, used))
static void tab_cb_shim(void)
{   /* replaces the entry of both callbacks: fastcall(ECX = gui; 1 arg) */
    __asm__ (
        "pushal                        \n"
        "pushl  %ecx                   \n"
        "call   _voc_tab_pre           \n"
        "addl   $4, %esp               \n"
        "testl  %eax, %eax             \n"
        "popal                         \n"   /* flags survive */
        "pushl  %esi                   \n"   /* the stolen prologue */
        "movl   %ecx, %esi             \n"
        "jnz    1f                     \n"
        "cmpl   $0x12, 0x10c(%esi)     \n"
        "jmp    *_rp_vc_res_left       \n"
        "1:                            \n"
        "cmpl   $0x12, 0x10c(%esi)     \n"
        "jmp    *_rp_vc_res_right      \n"
    );
}

/* ---- J: right arrow ----------------------------------------------------- */

__attribute__((naked, used)) static void j_shim(void)
{   /* replaces PUSH 0 ; PUSH 0x141 (right arrow off) before the CALL */
    __asm__ (
        "pushl  $0                     \n"
        "cmpb   $0, _rp_vc_has_next    \n"
        "je     1f                     \n"
        "pushl  $0x8e                  \n"   /* as init: arrow on */
        "jmp    *_rp_vc_res_j          \n"
        "1:                            \n"
        "pushl  $0x141                 \n"
        "jmp    *_rp_vc_res_j          \n"
    );
}

/* ---- K: exit confirmation -------------------------------------------- */

__attribute__((used))
static int __cdecl voc_any_change(const uint8_t *gui)
{
    for (int r = 0; r < 2; r++)
        if (*(const int32_t*)(gui + G_JOB + r * 4) > 0 && gui[G_CHANGED + r])
            return 1;
    for (uint32_t s = 1; s <= 3; s++)
        if (s != rp_vc_row1 && g_pend[s].job > 0 && g_pend[s].changed)
            return 1;
    return 0;
}

__attribute__((naked, used)) static void k_shim(void)
{   /* ESI = gui */
    __asm__ (
        "pushal                        \n"
        "pushl  %esi                   \n"
        "call   _voc_any_change        \n"
        "addl   $4, %esp               \n"
        "testl  %eax, %eax             \n"
        "popal                         \n"
        "jnz    1f                     \n"
        "jmp    *_rp_vc_res_k_none     \n"
        "1:                            \n"
        "jmp    *_rp_vc_res_k_some     \n"
    );
}

/* ---- M: mouse on the right tab ------------------------------------------ */

__attribute__((naked, used)) static void m_shim(void)
{   /* EBX = tab clicked (0/1), [ESP+0xC] = cursor, ESI = gui */
    __asm__ (
        "cmpl   $1, %ebx               \n"
        "jne    2f                     \n"
        "cmpl   $1, 0xc(%esp)          \n"
        "jl     2f                     \n"
        "movl   0x2c0(%esi), %ecx      \n"   /* on a pawn: next pawn */
        "movl   (%ecx), %eax           \n"
        "call   *0x58(%eax)            \n"
        "jmp    *_rp_vc_res_m_done     \n"
        "2:                            \n"
        "cmpl   %ebx, 0xc(%esp)        \n"
        "je     3f                     \n"
        "jmp    *_rp_vc_res_m_go       \n"
        "3:                            \n"
        "jmp    *_rp_vc_res_m_done     \n"
    );
}

/* ---- A: init, hardcoded slot 1 --------------------------------------- */

__attribute__((naked, used)) static void a1_shim(void)
{   /* LEA EAX,[ESI+0xA7EC0] */
    __asm__ ("movl _rp_vc_off, %eax\n addl %esi, %eax\n jmp *_rp_vc_res_a1\n");
}
__attribute__((naked, used)) static void a2_shim(void)
{   /* MOV EAX,[ESI+0xA7ED0] */
    __asm__ ("movl _rp_vc_off, %eax\n movl 0x10(%esi,%eax), %eax\n jmp *_rp_vc_res_a2\n");
}
__attribute__((naked, used)) static void a3_shim(void)
{   /* EAX = pBase: alive, gone, then EAX = slot index; else skip */
    __asm__ (
        "pushl  %edx                   \n"
        "movl   _rp_vc_off, %edx       \n"
        "addl   %eax, %edx             \n"
        "cmpb   $0, 4(%edx)            \n"
        "je     1f                     \n"
        "cmpb   $0, 0x354(%edx)        \n"
        "jne    1f                     \n"
        "movl   8(%edx), %eax          \n"
        "popl   %edx                   \n"
        "jmp    *_rp_vc_res_a3ok       \n"
        "1:                            \n"
        "popl   %edx                   \n"
        "jmp    *_rp_vc_res_a3no       \n"
    );
}
__attribute__((naked, used)) static void a4_shim(void)
{   /* LEA EDX,[ESI+0xA7EC0] */
    __asm__ ("movl _rp_vc_off, %edx\n addl %esi, %edx\n jmp *_rp_vc_res_a4\n");
}

/* ---- B: cost display -------------------------------------------------- */

__attribute__((naked, used)) static void b_shim(void)
{   /* ADD EAX,0xA7EC0 */
    __asm__ ("addl _rp_vc_off, %eax\n jmp *_rp_vc_res_b\n");
}

/* ---- C: IMUL r,r,0x1660 with r = row ---------------------------------- */

#define IMUL_SHIM(name, reg, res)                                          \
    __attribute__((naked, used)) static void name(void)                    \
    {                                                                      \
        __asm__ (                                                          \
            "cmpl   $1, %" reg "           \n"                             \
            "jne    1f                     \n"                             \
            "movl   _rp_vc_row1, %" reg "  \n"                             \
            "1:                            \n"                             \
            "imull  $0x1660, %" reg ", %" reg "\n"                         \
            "jmp    *_" res "              \n");                           \
    }
IMUL_SHIM(c1_shim, "eax", "rp_vc_res_c1")
IMUL_SHIM(c2_shim, "eax", "rp_vc_res_c2")
IMUL_SHIM(c3_shim, "eax", "rp_vc_res_c3")
IMUL_SHIM(c4_shim, "eax", "rp_vc_res_c4")
IMUL_SHIM(c5_shim, "edx", "rp_vc_res_c5")

/* ---- D/E: unlock step (ESI = row) ------------------------------------ */

__attribute__((naked, used)) static void d_shim(void)
{   /* replaces CALL FUN_00442570 (EAX = row, ECX = pBase) */
    __asm__ (
        "cmpl   $1, %eax               \n"
        "jne    1f                     \n"
        "movl   _rp_vc_row1, %eax      \n"
        "1:                            \n"
        "jmp    *_rp_vc_fn_442570      \n"
    );
}
__attribute__((naked, used)) static void e_shim(void)
{   /* replaces CALL FUN_00401280 (set unlock flag EDI) */
    __asm__ (
        "cmpl   $1, %esi               \n"
        "jne    1f                     \n"
        "cmpl   $1, _rp_vc_row1        \n"
        "je     1f                     \n"
        "ret                           \n"   /* redirected: not shared */
        "1:                            \n"
        "jmp    *_rp_vc_fn_401280      \n"
    );
}

/* ---- F: close waits for the refresh flags (ESI = row, ECX = pBase) ---- */

__attribute__((naked, used)) static void f_shim(void)
{   /* row 1: any pawn changed in this screen may still be refreshing */
    __asm__ (
        "cmpl   $1, %esi               \n"
        "jne    1f                     \n"
        "pushl  %eax                   \n"
        "movl   0xac3c4(%ecx), %eax    \n"
        "orl    0xac3c8(%ecx), %eax    \n"
        "orl    0xac3cc(%ecx), %eax    \n"
        "popl   %eax                   \n"   /* flags survive */
        "jmp    *_rp_vc_res_f          \n"
        "1:                            \n"
        "cmpl   $0, 0xac3c0(%ecx,%esi,4)\n"
        "jmp    *_rp_vc_res_f          \n"
    );
}

/* ---- G: apply --------------------------------------------------------- */

/* One row of the original FUN_00674360 loop, with its register setup:
 * EBX = gui, ESI = slot, EDI = param. */
__attribute__((naked, used))
static void __cdecl apply_row(uint8_t *gui, uint32_t slot, uint8_t *param, int job)
{
    __asm__ (
        "pushl  %ebx                   \n"
        "pushl  %esi                   \n"
        "pushl  %edi                   \n"
        "movl   16(%esp), %ebx         \n"
        "movl   20(%esp), %esi         \n"
        "movl   24(%esp), %edi         \n"
        "movl   28(%esp), %eax         \n"
        "pushl  %eax                   \n"   /* job */
        "movl   %eax, 0x10(%edi)       \n"
        "pushl  %ebx                   \n"   /* gui */
        "movl   %esi, %eax             \n"
        "call   *_rp_vc_fn_671d00      \n"   /* ret 8 */
        "movl   %edi, %ecx             \n"
        "call   *_rp_vc_fn_77dd00      \n"
        "call   *_rp_vc_fn_77dfb0      \n"   /* EDI = param */
        "popl   %edi                   \n"
        "popl   %esi                   \n"
        "popl   %ebx                   \n"
        "ret                           \n"
    );
}

static void apply_slot(uint8_t *gui, uint32_t slot, int job)
{
    uint8_t *b = game_pbase();
    if (!b) return;
    uint8_t *p = slot_param(b, slot);
    int old = *(int32_t*)(p + P_JOB);
    apply_row(gui, slot, p, job);
    b = game_pbase();
    if (b) *(uint32_t*)(b + PBASE_OFF_REFRESH + slot * 4) = 1;
    if (slot >= 1 && old != job)
        patch_logf("vocation: slot %u: vocation %d -> %d", slot, old, job);
}

__attribute__((used))
static void __cdecl voc_apply(uint8_t *gui)
{
    save_row1(gui);
    int job = *(int32_t*)(gui + G_JOB);
    if (job > 0 && gui[G_CHANGED]) apply_slot(gui, 0, job);
    for (uint32_t s = 1; s <= 3; s++)
        if (g_pend[s].job > 0 && g_pend[s].changed)
            apply_slot(gui, s, g_pend[s].job);
}

__attribute__((naked, used)) static void g_shim(void)
{
    __asm__ (
        "pushl  4(%esp)                \n"
        "call   _voc_apply             \n"
        "addl   $4, %esp               \n"
        "ret    $4                     \n"
    );
}

/* ---- install ---------------------------------------------------------- */

struct site {
    const char    *label;
    uint32_t       va;        /* signature start */
    const uint8_t *sig;
    size_t         sig_n;
    size_t         off;       /* patched instruction */
    size_t         len;       /* its length (>= 5) */
    uint8_t        op;        /* 0xE9 jmp, 0xE8 call */
    const void    *shim;
};

#define S(...) (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ })

/* PUSH ESI; MOV ESI,ECX; CMP [ESI+0x10C],0x12; PUSH EDI; JBE +0B */
#define TAB_CB_SIG S(0x56, 0x8B,0xF1, 0x83,0xBE,0x0C,0x01,0x00,0x00,0x12, 0x57, 0x76,0x0B)

static const struct site k_sites[] = {
    { "vocation A1 (0x006701F8)", 0x006701F8u,
      S(0x8D,0x86,0xC0,0x7E,0x0A,0x00, 0x85,0xC0, 0x74,0x1D, 0xE8,0x69,0xD8,0x10,0x00),
      0, 6, 0xE9, (const void*)a1_shim },
    { "vocation A2 (0x0067020B)", 0x0067020Bu,
      S(0x8B,0x86,0xD0,0x7E,0x0A,0x00, 0x89,0x83,0xA0,0x02,0x00,0x00),
      0, 6, 0xE9, (const void*)a2_shim },
    { "vocation A3 (0x00670527)", 0x00670522u,
      S(0xA1,0x9C,0xB4,0x8D,0x01, 0x80,0xB8,0xC4,0x7E,0x0A,0x00,0x00, 0x74,0x3F,
        0x80,0xB8,0x14,0x82,0x0A,0x00,0x00, 0x75,0x36, 0x8B,0x80,0xC8,0x7E,0x0A,0x00,
        0x3B,0xC7),
      5, 7, 0xE9, (const void*)a3_shim },
    { "vocation A4 (0x006707A6)", 0x006707A6u,
      S(0x8D,0x96,0xC0,0x7E,0x0A,0x00, 0x85,0xD2, 0x75,0x07),
      0, 6, 0xE9, (const void*)a4_shim },
    { "vocation B (0x0067220C)", 0x006721FCu,
      S(0xA1,0x9C,0xB4,0x8D,0x01, 0x85,0xC9, 0x75,0x07, 0x05,0xD0,0x76,0x0A,0x00,
        0xEB,0x05, 0x05,0xC0,0x7E,0x0A,0x00, 0x8B,0x88,0x44,0x03,0x00,0x00),
      16, 5, 0xE9, (const void*)b_shim },
    { "vocation C1 (0x006734EC)", 0x006734ECu,
      S(0x69,0xC0,0x60,0x16,0x00,0x00, 0x8D,0x84,0x08,0x60,0x68,0x0A,0x00),
      0, 6, 0xE9, (const void*)c1_shim },
    { "vocation C2 (0x006736F1)", 0x006736F1u,
      S(0x69,0xC0,0x60,0x16,0x00,0x00, 0x8D,0x94,0x08,0x60,0x68,0x0A,0x00),
      0, 6, 0xE9, (const void*)c2_shim },
    { "vocation C3 (0x00673D62)", 0x00673D62u,
      S(0x69,0xC0,0x60,0x16,0x00,0x00, 0x8D,0x84,0x30,0x60,0x68,0x0A,0x00),
      0, 6, 0xE9, (const void*)c3_shim },
    { "vocation C4 (0x006740D6)", 0x006740D6u,
      S(0x69,0xC0,0x60,0x16,0x00,0x00, 0x8D,0x94,0x08,0x60,0x68,0x0A,0x00),
      0, 6, 0xE9, (const void*)c4_shim },
    { "vocation C5 (0x00674430)", 0x00674430u,
      S(0x69,0xD2,0x60,0x16,0x00,0x00, 0x8D,0xB4,0x32,0x60,0x68,0x0A,0x00),
      0, 6, 0xE9, (const void*)c5_shim },
    { "vocation D (0x0067179B)", 0x00671791u,
      S(0x8B,0xF8, 0x8B,0xC6, 0x8B,0xCA, 0x89,0x7C,0x24,0x0C, 0xE8,0xD0,0x0D,0xDD,0xFF),
      10, 5, 0xE8, (const void*)d_shim },
    { "vocation E (0x006717E4)", 0x006717D0u,
      S(0x0F,0xB7,0x04,0x45,0x24,0x90,0x4F,0x01, 0x33,0xC9, 0x66,0x3B,0xC8,
        0x7F,0x14, 0x0F,0xBF,0xF8, 0x8B,0xC2, 0xE8,0x97,0xFA,0xD8,0xFF),
      20, 5, 0xE8, (const void*)e_shim },
    { "vocation F (0x006713AF)", 0x006713AFu,
      S(0x83,0xBC,0xB1,0xC0,0xC3,0x0A,0x00,0x00, 0x0F,0x85,0xE4,0x07,0x00,0x00),
      0, 8, 0xE9, (const void*)f_shim },
    { "vocation G (0x00674360)", 0x00674360u,
      S(0x51, 0x8B,0x0D,0x9C,0xB4,0x8D,0x01, 0x53, 0x8B,0x5C,0x24,0x0C, 0x56,0x57,0x33,0xF6),
      0, 7, 0xE9, (const void*)g_shim },
    /* PUSH ECX; PUSH EDX; PUSH EBX; MOV [EAX+0x180],EDI; MOV [ESP+0x24],EDI;
     * MOV [ESP+0x28],ESI; CALL FUN_004e7fc0 */
    { "vocation H (0x00670456)", 0x00670445u,
      S(0x51, 0x52, 0x53, 0x89,0xB8,0x80,0x01,0x00,0x00, 0x89,0x7C,0x24,0x24,
        0x89,0x74,0x24,0x28, 0xE8,0x65,0x7B,0xE7,0xFF),
      17, 5, 0xE8, (const void*)tabs_shim },
    { "vocation I left (0x00673830)", 0x00673830u, TAB_CB_SIG,
      0, 10, 0xE9, (const void*)tab_cb_shim },
    { "vocation I right (0x00673920)", 0x00673920u, TAB_CB_SIG,
      0, 10, 0xE9, (const void*)tab_cb_shim },
    /* XOR ECX,ECX; PUSH 0; PUSH 0x141; CALL FUN_01104280 */
    { "vocation J (0x0067395C)", 0x0067395Au,
      S(0x33,0xC9, 0x6A,0x00, 0x68,0x41,0x01,0x00,0x00, 0xE8,0x18,0x09,0xA9,0x00),
      2, 7, 0xE9, (const void*)j_shim },
    /* MOV byte [ESI+0x12F8],0; XOR EAX,EAX; LEA ECX,[ESI+0x29C] */
    { "vocation K (0x0067331A)", 0x00673313u,
      S(0xC6,0x86,0xF8,0x12,0x00,0x00,0x00, 0x33,0xC0, 0x8D,0x8E,0x9C,0x02,0x00,0x00),
      7, 8, 0xE9, (const void*)k_shim },
    /* MOV EBX,1; CMP [ESP+0xC],EBX; JZ +3D; MOV ECX,[ESI+0x2C0] */
    { "vocation M (0x006747E5)", 0x006747E0u,
      S(0xBB,0x01,0x00,0x00,0x00, 0x39,0x5C,0x24,0x0C, 0x74,0x3D, 0x8B,0x8E,0xC0,0x02,0x00,0x00),
      5, 6, 0xE9, (const void*)m_shim },
};

static int install_site(const struct site *s)
{
    uint8_t code[16];
    uint8_t *at = patch_va(s->va) + s->off;
    code[0] = s->op;
    *(int32_t*)(code + 1) = (int32_t)((const uint8_t*)s->shim - (at + 5));
    for (size_t i = 5; i < s->len; i++) code[i] = 0x90;
    return patch_bytes(s->label, s->va, s->sig, s->sig_n, s->off, code, s->len);
}

int vocation_install(void)
{
    rp_vc_fn_init   = patch_va(VA_INIT);
    rp_vc_fn_442570 = patch_va(0x00442570u);
    rp_vc_fn_401280 = patch_va(0x00401280u);
    rp_vc_fn_671d00 = patch_va(0x00671D00u);
    rp_vc_fn_77dd00 = patch_va(0x0077DD00u);
    rp_vc_fn_77dfb0 = patch_va(0x0077DFB0u);
    rp_vc_fn_4e7fc0 = patch_va(0x004E7FC0u);
    rp_vc_fn_674090 = patch_va(0x00674090u);
    rp_vc_res_a1   = patch_va(0x006701FEu);
    rp_vc_res_a2   = patch_va(0x00670211u);
    rp_vc_res_a3ok = patch_va(0x0067053Fu);
    rp_vc_res_a3no = patch_va(0x0067056Fu);
    rp_vc_res_a4   = patch_va(0x006707ACu);
    rp_vc_res_b    = patch_va(0x00672211u);
    rp_vc_res_c1   = patch_va(0x006734F2u);
    rp_vc_res_c2   = patch_va(0x006736F7u);
    rp_vc_res_c3   = patch_va(0x00673D68u);
    rp_vc_res_c4   = patch_va(0x006740DCu);
    rp_vc_res_c5   = patch_va(0x00674436u);
    rp_vc_res_f    = patch_va(0x006713B7u);
    rp_vc_res_left  = patch_va(0x0067383Au);
    rp_vc_res_right = patch_va(0x0067392Au);
    rp_vc_res_j     = patch_va(0x00673963u);
    rp_vc_res_k_none = patch_va(0x0067333Au);
    rp_vc_res_k_some = patch_va(0x00673348u);
    rp_vc_res_m_go   = patch_va(0x006747EBu);
    rp_vc_res_m_done = patch_va(0x00674828u);

    /* the other functions the shims call, unchanged since analysis */
    static const uint8_t k_442570[] = { 0x83, 0xF8, 0x04, 0x75, 0x03, 0x33, 0xC0, 0xC3 };
    static const uint8_t k_4e7fc0[] = { 0x53, 0x8B, 0x5C, 0x24, 0x08, 0x56, 0x57,
                                        0x68, 0x98, 0x01, 0x00, 0x00 };
    uint32_t vt_rt = (uint32_t)(uintptr_t)patch_va(VA_INIT);  /* vtable holds &init */

    int n = (int)(sizeof k_sites / sizeof k_sites[0]);
    int ok = patch_check("vocation: party param (0x00442570)", 0x00442570u, k_442570, sizeof k_442570) &&
             patch_check("vocation: tab list (0x004E7FC0)", 0x004E7FC0u, k_4e7fc0, sizeof k_4e7fc0) &&
             patch_check("vocation: init vtable (0x0156373C)", VA_VTBL_INIT,
                         (const uint8_t*)&vt_rt, 4);
    for (int i = 0; ok && i < n; i++)
        ok = patch_check(k_sites[i].label, k_sites[i].va, k_sites[i].sig, k_sites[i].sig_n);
    if (!ok) return 0;

    /* code sites first (all no-ops until init picks targets), the init
     * wrapper last */
    for (int i = 0; i < n; i++)
        if (!install_site(&k_sites[i])) return 0;
    uint32_t shim = (uint32_t)(uintptr_t)init_shim;
    return patch_bytes("vocation: init wrapper", VA_VTBL_INIT,
                       (const uint8_t*)&vt_rt, 4, 0, (const uint8_t*)&shim, 4);
}
