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
 * Wakestone (item 151): never usable in vanilla (no use-kind bits).  In a
 * support pawn's bag it is usable while that pawn isn't a clone yet (any
 * pawn: rift, story, online) and persist is on; Use makes the pawn a
 * clone, which the save hook then keeps (store.c).  In the main pawn's
 * bag it asks for a copy of the main pawn, written as a new clone by the
 * next save; the main pawn itself stays as it is.  The Use path needs no change for it:
 * FUN_00b747f0 runs the effect on the owner's actor and then removes one
 * from the owner's bag (FUN_0045edf0) for any item that isn't held.
 *
 *   W  0x00B74E40  item effect on an actor (thiscall: ECX = actor; item,
 *                  flag; RET 8), detoured: a Wakestone from a party
 *                  pawn's bag converts the pawn (when the actor is the
 *                  owner's) and skips the effect, so nothing else plays.
 *
 * See realpawns.md, "Items from any pawn's inventory". */

#include <windows.h>
#include <stdint.h>
#include "pawnuse.h"
#include "inclination.h"
#include "game.h"
#include "patch.h"
#include "pawnxml.h"
#include "store.h"

#define VA_ACTORS_PTR  0x018DB4CCu
#define VA_GATE        0x00460CB0u
#define VA_CAN_USE     0x00441FA0u   /* EDX = itemNo -> AL               */
#define VA_EFFECT      0x00B74E40u   /* actor vtable +0x2DC              */

#define ITEM_WAKESTONE 151

#define A_LIVE         0x1D0Cu       /* u32, > 0 while active            */
#define A_HP           0x1D18u       /* -> -> +8 f32 HP                  */
#define P_GONE         0x354u
#define P_WEAPON       0x018u        /* s32 equipped weapon id, -1 none  */

#define D_FLAGS        0x38u         /* item def flags                   */
#define D_FLAGS2       0x58u
#define I_FLAGS        0x20u         /* item instance flags              */
#define I_OWNER        0x14u         /* s8 bag owner                     */

/* FUN_00460cb0 answers */
enum { RC_OK = 0, RC_NO = 1, RC_BUSY = 2, RC_WEAPON = 3, RC_NOW = 4, RC_BAG = 5 };

void *rp_pu_fn_can_use, *rp_pu_res_gate, *rp_pu_tr_effect;
static int g_elixirs, g_wakestone;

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

/* ---- wakestone ---------------------------------------------------------- */

static uint32_t *slot_key(int slot)
{
    uint8_t *p = slot_param(slot);
    return p ? (uint32_t*)(p + PARAM_OFF_KEY) : NULL;
}

static int wakestone_check(uint8_t *item, int owner, const char **why)
{
    if (owner < 1 || owner > 3)                        { *why = "not a pawn"; return RC_NO; }
    if ((*(uint32_t*)(item + I_FLAGS) >> 8) & 1)       { *why = "item busy"; return RC_BUSY; }
    if (!g_wakestone)                                  { *why = "persist is off"; return RC_NO; }
    if ((*why = pawn_refusal(owner)) != NULL)          return RC_NOW;
    if (owner == 1)
        return store_main_copy_pending() ? (*why = "copy saved at the next save", RC_NO)
                                         : RC_OK;
    uint32_t key = *slot_key(owner);
    if (rp_key_clone(key))                             { *why = "already kept"; return RC_NO; }
    return RC_OK;
}

/* The pawn in `slot` becomes a clone of its key (any pawn: rift, story,
 * online).  Its file is
 * written by the next save (store_capture_save). */
static void wakestone_convert(int slot)
{
    uint32_t *k = slot_key(slot);
    if (!k) return;
    uint32_t key = *k;
    if (rp_key_clone(key)) return;
    uint32_t nk = store_new_clone(key);
    if (!nk) {
        patch_logf("wakestone: slot %d: %08X: no clone number, not converted",
                   slot, key);
        return;
    }
    *k = nk;
    patch_logf("wakestone: slot %d: %08X is now clone %08X, kept from the "
               "next save on", slot, key, nk);
}

/* Effect of `item` on `actor`: 1 = handled here (skip the game's). */
__attribute__((used))
static int __cdecl wake_effect(uint8_t *item, uint8_t *actor)
{
    if (!item || *(int16_t*)(item + 0x10) != ITEM_WAKESTONE) return 0;
    int owner = *(int8_t*)(item + I_OWNER);
    if (owner < 1 || owner > 3) return 0;
    /* FUN_00b747f0 may share an effect with the rest of the party; only
     * the owner's own call converts */
    if (actor && actor == party_actor(owner)) {
        if (owner == 1) store_request_main_copy();
        else wakestone_convert(owner);
    }
    return 1;
}

/* Entry of FUN_00b74e40, replacing SUB ESP,0x14; PUSH EBX; PUSH EBP. */
__attribute__((naked, used)) static void effect_shim(void)
{
    __asm__ (
        "pushl  %ecx                   \n"   /* keep the actor */
        "pushl  %ecx                   \n"   /* arg: actor */
        "pushl  12(%esp)               \n"   /* arg: item */
        "call   _wake_effect           \n"
        "addl   $8, %esp               \n"
        "popl   %ecx                   \n"
        "testl  %eax, %eax             \n"
        "jnz    1f                     \n"
        "jmp    *_rp_pu_tr_effect      \n"
        "1:                            \n"
        "ret    $8                     \n"
    );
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
    int rc = no == ITEM_WAKESTONE ? wakestone_check(item, owner, &why)
                                  : pawn_check(item, owner, &why);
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

int pawnuse_install(int elixirs, int wakestone)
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

    /* SUB ESP,0x14; PUSH EBX; PUSH EBP | MOV EBP,[ESP+0x20]; MOV EBX,ECX */
    static const uint8_t k_effect[] = {
        0x83, 0xEC, 0x14, 0x53, 0x55, 0x8B, 0x6C, 0x24, 0x20, 0x8B, 0xD9 };
    if (wakestone) {
        /* before the gate, so a usable Wakestone always has its effect */
        rp_pu_tr_effect = patch_detour("pawn items: wakestone (0x00B74E40)",
                                       VA_EFFECT, k_effect, sizeof k_effect, 5,
                                       (const void*)effect_shim);
        g_wakestone = rp_pu_tr_effect != NULL;
    }

    uint8_t m[5] = { 0xE9 };
    *(int32_t*)(m + 1) = (int32_t)((uint8_t*)gate_shim - (patch_va(VA_GATE) + 5));
    return patch_bytes("pawn items: gate (0x00460CB0)", VA_GATE, k_gate, sizeof k_gate,
                       0, m, sizeof m) && (!wakestone || g_wakestone);
}
