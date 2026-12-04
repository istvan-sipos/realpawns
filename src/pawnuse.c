/* pawnuse: use items from any pawn's inventory, on that pawn.
 *
 * Vanilla: the item menu's can-use check FUN_00460cb0 (EAX = item, arg =
 * bag owner: 0 Arisen, 1 main pawn, 2/3 support pawns, 4 storage) starts
 * with `if (owner != 0) return 5`, so Use is greyed out in every pawn's
 * inventory.  Everything after the gate is already generic over the bag
 * owner:
 *
 *   FUN_0066b230 (Use)       picks the owner's actor and calls
 *   FUN_00b747f0             which runs the item effect (actor vtable
 *                            +0x2DC = FUN_00b74e40: HP def+0x70, stamina
 *                            def+0x72, cures and buffs via FUN_00853a50)
 *                            on the actor of item+0x14 (the owner), or
 *                            for held items (def+0x58 bit 13: specialty
 *                            arrows) readies the item on that actor
 *                            (actor+0x3D80, kind actor+0x3CBC), and
 *                            removes one from the owner's bag.
 *
 *   M  0x00460CB0  gate entry: for owners 1..3 answer from pawn_usable()
 *                  instead of 5.  Owners 0 and 4 keep the vanilla path.
 *
 * pawn_usable() is vanilla's check with the Arisen swapped for the bag
 * owner (its state; its weapon for arrows), minus the Arisen-only items
 * (deny list: quest / DLC items that Use routes through special flows).
 * Elixirs go to inclination_usable(), whose effect patch (inclination.c)
 * makes them act on the carrier.
 *
 * See realpawns.md, "Items from any pawn's inventory". */

#include <windows.h>
#include <stdint.h>
#include "pawnuse.h"
#include "inclination.h"
#include "game.h"
#include "patch.h"

#define VA_ACTORS_PTR  0x018DB4CCu
#define VA_GATE        0x00460CB0u
#define VA_CAN_USE     0x00441FA0u   /* EDX = itemNo -> AL               */

#define A_LIVE         0x1D0Cu       /* u32, > 0 while active            */
#define A_HP           0x1D18u       /* -> -> +8 f32 HP                  */
#define P_GONE         0x354u
#define P_WEAPON       0x018u        /* s32 equipped weapon id, -1 none  */

#define D_FLAGS        0x38u         /* item def flags                   */
#define D_FLAGS2       0x58u
#define I_FLAGS        0x20u         /* item instance flags              */

/* FUN_00460cb0 answers */
enum { RC_OK = 0, RC_NO = 1, RC_BUSY = 2, RC_WEAPON = 3, RC_NOW = 4, RC_BAG = 5 };

void *rp_pu_fn_can_use, *rp_pu_res_gate;
static int g_elixirs;

/* ---- game calls ------------------------------------------------------- */

__attribute__((naked, used))
static int __cdecl call_can_use(int item_no)
{
    __asm__ (
        "pushl  %ebx                   \n"
        "pushl  %esi                   \n"
        "pushl  %edi                   \n"
        "pushl  %ebp                   \n"
        "movl   20(%esp), %edx         \n"   /* item_no */
        "call   *_rp_pu_fn_can_use     \n"
        "movzbl %al, %eax              \n"
        "popl   %ebp                   \n"
        "popl   %edi                   \n"
        "popl   %esi                   \n"
        "popl   %ebx                   \n"
        "ret                           \n"
    );
}

/* ---- pawn state ------------------------------------------------------- */

static uint8_t *party_actor(int slot)
{
    uint8_t *act = *(uint8_t**)patch_va(VA_ACTORS_PTR);
    if (!act || slot < 1 || slot > 3) return NULL;
    return *(uint8_t**)(act + 0x9A0 + (uint32_t)(slot - 1) * 4);
}

static uint8_t *slot_param(int slot)
{
    uint8_t *b = game_pbase();
    return b ? b + PARTY_PARAM_BASE + (uint32_t)slot * PARTY_PARAM_STRIDE : NULL;
}

/* Why the pawn in `slot` can't take an item right now, or NULL. */
static const char *pawn_refusal(int slot)
{
    uint8_t *p = slot_param(slot), *a = party_actor(slot);
    if (!p) return "no save loaded";
    if (!p[PARAM_OFF_ALIVE] || p[P_GONE]) return "not in the party";
    if (!a) return "no actor";
    if (*(uint32_t*)(a + A_LIVE) == 0) return "actor not active";
    uint8_t **hp = *(uint8_t***)(a + A_HP);
    if (!hp || !*hp || !(*(float*)(*hp + 8) > 0.0f)) return "down";
    return NULL;
}

/* Items whose Use runs an Arisen-only flow (FUN_0066b230 / FUN_00460cb0
 * special cases): quest and DLC items, and the 0x78000 group that opens a
 * screen for the Arisen. */
static int arisen_only(int no, uint32_t flags)
{
    if (flags & 0x78000u) return 1;
    switch (no) {
    case 0x042: case 0x096: case 0x11D: case 0x6BC:
    case 0x736: case 0x739: case 0x73A: case 0x740: case 0x74A:
        return 1;
    }
    return 0;
}

/* Bow families that take arrows (weapon id >> 24), as vanilla checks for
 * the Arisen. */
static int holds_bow(int slot)
{
    int32_t w = *(int32_t*)(slot_param(slot) + P_WEAPON);
    if (w == -1) return 0;
    uint32_t fam = ((uint32_t)w >> 24) & 0xFF;
    return fam == 10 || fam == 11;
}

/* ---- M: can-use check ------------------------------------------------- */

static int pawn_check(uint8_t *item, int owner, const char **why)
{
    const uint8_t *def = *(uint8_t* const*)(item + 4);
    int no = *(int16_t*)(item + 0x10);
    uint32_t flags = *(const uint32_t*)(def + D_FLAGS);

    if ((flags & 0x3E0) == 0x60)                       { *why = "not usable"; return RC_NO; }
    if ((*(uint32_t*)(item + I_FLAGS) >> 8) & 1)       { *why = "item busy"; return RC_BUSY; }
    if ((flags & 0x7000) == 0)                         { *why = "not usable"; return RC_NO; }
    if (!*(uint8_t**)patch_va(VA_ACTORS_PTR) ||
        !*(void**)(*(uint8_t**)patch_va(VA_ACTORS_PTR) + 0x99C))
                                                       { *why = "no Arisen"; return RC_BAG; }
    if (arisen_only(no, flags))                        { *why = "Arisen only"; return RC_BAG; }
    if ((*why = pawn_refusal(owner)) != NULL)          return RC_NOW;
    if (!call_can_use(no))                             { *why = "can't be used now"; return RC_NOW; }
    if (((*(const uint32_t*)(def + D_FLAGS2) >> 13) & 1) && !holds_bow(owner))
                                                       { *why = "needs a bow"; return RC_WEAPON; }
    return RC_OK;
}

/* Last answer logged per bag owner, so the menu redraw doesn't spam. */
static int g_last_item[4], g_last_rc[4] = { -1, -1, -1, -1 };

__attribute__((used))
static int __cdecl pawn_usable(uint8_t *item, int owner)
{
    int no = *(int16_t*)(item + 0x10);
    if (no >= INCLINATION_ITEM_FIRST && no <= INCLINATION_ITEM_LAST)
        return g_elixirs ? inclination_usable(item, owner) : RC_BAG;
    if (!*(uint8_t**)(item + 4)) return RC_NO;

    const char *why = NULL;
    int rc = pawn_check(item, owner, &why);
    if (g_last_item[owner] != no || g_last_rc[owner] != rc) {
        const uint8_t *def = *(uint8_t* const*)(item + 4);
        patch_logf("pawn items: slot %d: item %d %s%s%s (flags %08X/%08X)",
                   owner, no, rc ? "not usable" : "usable",
                   why ? ": " : "", why ? why : "",
                   *(const uint32_t*)(def + D_FLAGS),
                   *(const uint32_t*)(def + D_FLAGS2));
        g_last_item[owner] = no;
        g_last_rc[owner] = rc;
    }
    return rc;
}

/* Entry of FUN_00460cb0, replacing CMP dword [ESP+4],0 (5 bytes). */
__attribute__((naked, used)) static void gate_shim(void)
{
    __asm__ (
        "movl   4(%esp), %ecx          \n"   /* bag owner */
        "decl   %ecx                   \n"
        "cmpl   $2, %ecx               \n"   /* owner 1..3 */
        "ja     1f                     \n"
        "incl   %ecx                   \n"
        "pushl  %ecx                   \n"
        "pushl  %eax                   \n"   /* item */
        "call   _pawn_usable           \n"
        "addl   $8, %esp               \n"
        "ret    $4                     \n"
        "1:                            \n"
        "cmpl   $0, 4(%esp)            \n"   /* the replaced instruction */
        "jmp    *_rp_pu_res_gate       \n"
    );
}

/* ---- install ---------------------------------------------------------- */

int pawnuse_install(int elixirs)
{
    g_elixirs = elixirs;
    rp_pu_fn_can_use = patch_va(VA_CAN_USE);
    rp_pu_res_gate   = patch_va(VA_GATE + 5);

    /* CMP EDX,0x5F0; JZ; MOV EAX,EDX; CALL FUN_00460360 */
    static const uint8_t k_can_use[] = {
        0x81, 0xFA, 0xF0, 0x05, 0x00, 0x00, 0x74, 0x16, 0x8B, 0xC2, 0xE8 };
    /* CMP [ESP+4],0; PUSH ESI; MOV ESI,EAX; JZ +9; MOV EAX,5; POP ESI; RET 4 */
    static const uint8_t k_gate[] = {
        0x83, 0x7C, 0x24, 0x04, 0x00, 0x56, 0x8B, 0xF0, 0x74, 0x09,
        0xB8, 0x05, 0x00, 0x00, 0x00, 0x5E, 0xC2, 0x04, 0x00 };

    if (!patch_check("pawn items: can-use (0x00441FA0)", VA_CAN_USE,
                     k_can_use, sizeof k_can_use) ||
        !patch_check("pawn items: gate (0x00460CB0)", VA_GATE, k_gate, sizeof k_gate))
        return 0;

    uint8_t m[5] = { 0xE9 };
    *(int32_t*)(m + 1) = (int32_t)((uint8_t*)gate_shim - (patch_va(VA_GATE) + 5));
    return patch_bytes("pawn items: gate (0x00460CB0)", VA_GATE, k_gate, sizeof k_gate,
                       0, m, sizeof m);
}
