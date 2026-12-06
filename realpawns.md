# realpawns — research notes

Goal (revised 2026-11-24, see "Design" below): official offline (rift) pawns
keep their progress. While hired they gain Discipline (DP) and vocation ranks,
and the player can change their gear, learn and set skills, and (later)
change their vocation. On save, that progress is stored per pawn and
re-applied whenever the pawn is listed or summoned again. **Pawn level never
changes**: no XP, no level-ups. What the rift search shows must match what
gets hired.

pawnlib-offline is assumed *not* loaded; only official offline pawns
(romNoraPawnData.arc) are handled.

## Design

### Identity: `mRomPawnUniqueID`

Offline pawns are synthesized from template + level (GOG addresses):

- Search listing `FUN_00792510(mgr, out, EAX=level)`: picks the level bracket
  (table `DAT_014eb954`), a random template index inside it, calls the
  synthesizer `FUN_00792c10(mgr, out, template, level)`, then stamps
  `out+0x1478 = ((level + 0x1000) << 16) | index` (`0x10LLIIII`).
- Favorites / re-summon dispatcher `FUN_00792610(mgr, out, key)`: for
  `0x1…` keys it decodes `level = (key>>16)&0xFF` and `index = key&0xFFFF`,
  re-synthesizes, and re-stamps the same key. For `0x2…` keys (authored story
  pawns) it copies a record from a table.
- Recommended-pawns builder `FUN_007927c0` synthesizes the same way into the
  save's record region (see open items).

The key is therefore a deterministic, re-synthesizable identity:
(template, level). Because the level is fixed, the key never changes for a
given pawn.

### Capture (on save)

Detour the save-write state machine (pawnlib's `pawnhook`; GOG write
`0x004b7830`). From the inflated save XML, read the two hired-pawn
`cSAVE_DATA_CMC` blocks (pawnlib's `pawnsave.read_hired`). For each occupied
slot whose key is `0x1…` or `0x2…`, write the mutable fields to
`<dll_dir>/realpawns/<key as 8 hex>.xml`. Each save overwrites that pawn's
file. The store lives outside the save, so it survives new playthroughs and
is shared across save files.

### Apply (when the pawn is built)

Post-call detours on `FUN_00792510` (search) and `FUN_00792610` (dispatch).
Both stamp the key last and then return. After the original returns, look up
`out+0x1478`. On a hit, overwrite **only the mutable fields** in the 0x14E8
record, using the clone-then-overwrite approach of pawnlib's
`nora_pawn_to_record`. This happens before the list UI reads the record, so
the preview, filtering by skills, the hire cost and the hired pawn all agree.

### Field policy

| Persisted (overlaid) | Never touched (from the game) |
|---|---|
| gear (`mEquipItem`) | name, appearance, voice, gender |
| learned + equipped skills, augments | level, exp, nextExp |
| current vocation, jobLevel / jobExp / jobNext | stats (HP, stamina, str/def/mag/mdef) |
| Discipline (`mJobPoint`) | inclinations |
| bestiary (`mStudyFlag`, `mLocalStudyFlag`, `mStudyData`) | the key `+0x1478` |

Vocation rank doesn't affect stats (stats only grow at level-up), so a
level-20 pawn with rank-9 vocations is still a consistent level-20 pawn.

### In-session progress: Discipline only, no XP

Discipline is a single gain that the game stores in two counters.
`FUN_00780380` computes one amount from the XP and adds it to both:

- `mJobPoint` (+0x344): the spendable pool shared by all vocations. Learning
  skills and unlocking vocations reduce it.
- `mJobExp[voc]` (+0x2F4): rank progress for the current vocation. Spending
  doesn't reduce it; `FUN_00b59890` turns it into `jobLevel` rank-ups.

Both must be persisted. Support pawns currently get no Discipline at all (see
section 1). The patch must grant **the Discipline gain but skip the exp add**
for slots 2/3. Otherwise they would level up mid-session and drop back on the
next load.

### Coexistence with pawnlib-offline

Both mods detour the same rift functions (`0x00792610`, and the save
write `0x004B7830`). With pawnitems-style signature checks, whichever
loads second refuses to patch and logs it. Chaining them
later is possible: realpawns only acts on `0x10`/`0x20` keys, and pawnlib uses
`0x11`.

### Research results (2026-11-24)

#### R1. 0x14E8 rift-record layout: resolved

The record's `mParam` block starts at **record+0x58**. It is the class
registered by `FUN_00782e00` (property names confirmed from its string refs)
and initialized by `FUN_00783bb0` (record init = `FUN_00785430`, which also
memsets the payload). Record offset = 0x58 + p:

| field | p | record | type |
|---|---|---|---|
| mLevel / mJob | +0x04 / +0x05 | 0x05C / 0x05D | u8 / u8 (mJob = current vocation) |
| mJobLevel | +0x06 | 0x05E | u8[10] |
| **mJobExp** | +0x10 | **0x068** | u32[10] |
| **mJobNextExp** | +0x38 | **0x090** | u32[10] |
| **mJobPoint** | +0x60 | **0x0B8** | s32, single pool (getter `0x00779c70`) |
| mWeaponSkill | +0x70 | 0x0C8 | s16[12][6] (equipped skills per weapon) |
| mAbility | +0x100 | 0x158 | s8[6] (equipped augments) |
| mSkillLv1 / mSkillLv2 | +0x108 / +0x140 | 0x160 / 0x198 | u32[14] (learned / upgraded skill bitfields) |
| mAbilityInfo | +0x178 | 0x1D0 | u32[4] (learned augments) |
| stats | +0x188 | 0x1E0 | f32[10] |
| mExp / mNextExp | +0x1B0 / +0x1B4 | 0x208 / 0x20C | u32 |
| mGold | +0x1B8 | 0x210 | s32 |

"Learned skills" are mSkillLv1/mSkillLv2 + mAbilityInfo, which pawnlib
already pins. The save XML writes mJobPoint as `s32[10]` with the same value
in every element (it is a scalar exposed as a 10-element property; checked on
the main pawn: 367276 ×10).

In-memory party param (for comparison): jobExp +0x2F4, jobNext +0x31C,
jobPoint +0x344, mGold +0x348, **OnlinePoint +0x34C** (the 10% of XP that
slots 2/3 bank is the owner's rift-point reward, not DP).

Hired pawns in the current save have mJobExp = mJobPoint = 0, which matches
"support pawns get no Discipline".

#### R2. Record region `pBase+0x16E0`: needs a third apply point

120 records × 0x14E8, in memory only (the save has no such array; its pawn
lists `mFavoritePawn` / `mBorrowPawn` / `mLentPawn` / `mPawnHistory`
(100 each) are `cSAVE_DATA_ONLINE_PAWN` entries holding **only the key** plus
counters such as mWithTime, mEmployCount and mClearQuestCount).

- Slots 0..19: story pawns (`0x2…` dispatch copies from here).
- Slots 20..119: the rift's pool of 100 pawns, built by `FUN_0047d0d0`:
  1. for each key in the in-memory list at `pBase+0x9E3FC` (entry key at
     +0x94) that isn't already in the pool: `FUN_00792610` dispatch into a
     local record, then copy header/param (`FUN_007851e0`, `FUN_00783db0`)
     and the 0x680..0x13D8 payload into the slot. **Covered** by the dispatch
     overlay, since the copy happens after it.
  2. fill the rest with `FUN_007927c0(mgr, 100-n)`, which calls the
     synthesizer `FUN_00792c10` directly and stamps the key inline.
     **Not covered** by the two planned hooks.
- Fix: after `FUN_007927c0` (or `FUN_0047d0d0`) returns, run a post-pass over
  slots 20..119 that overlays every slot whose +0x1478 key is in the store.
  The many readers of this region (rift code `FUN_0047d3b0`/`FUN_0047da00`,
  actor code around 0x00BA8xxx/0x00BBxxxx) then see the overlaid data.

Also noted: `mCloseFriendPawn[4]` and `mLastClearCloseFriendPawnData[4]` in
the save carry **full** cSAVE_DATA_CMC blocks. Their purpose is unknown
(possibly the "pawns you adventured with" / last-clear list). If the game
restores a pawn from them, it would use that snapshot instead of our store.
Low priority; check if it ever matters in-game.

#### R3. Key on hire: confirmed

Tested in-game 2026-11-24: an official pawn (Wynne, level 179, Sorcerer) was
hired and the game saved. Her `mCmc[2].mRomPawnUniqueID = 0x10B302C4`, i.e.
level 0xB3 = 179 (matches her mLevel) and template index 0x2C4 = 708 (so the
bracket banks hold 700+ templates). `mPawnType` = 0 for hired pawns, 1 for the
main pawn.

Earlier indirect evidence:

- The hired slots of the current save hold `0x11000066` / `0x11000065`,
  exactly the keys pawnlib stamps into record+0x1478. So hiring copies the
  record key into `mCmc[s].mRomPawnUniqueID` unchanged.
- `mBorrowPawn` / `mPawnHistory` contain official keys in the expected form,
  e.g. `0x1012002F` (level 18, index 0x2F) and `0x104501B5` (level 69).

#### R4. Rift pawn data files: resolved

There is no `romNoraPawn.arc`. Everything is inside
`nativePC/rom/etc/romNoraPawnData.arc`:

- `etc\editPattern\romNoraPawn00` … `romNoraPawn32`: **33 template banks**.
  This matches the 0x21 (33) level brackets of table `DAT_014eb954`, so
  presumably one bank per bracket, with the key's index selecting a template
  inside it (inferred from the count, not traced to the loader).
- `etc\editPattern\romPawnInfo` (story pawns), `romPawnNameAlphabet`,
  `etc\skill\skill`, `param\pl\level\Lv*` (per-vocation level tables),
  `param\pl\stamina\PlStaminaMax`, `AI\preset_charainfo`, `AI\preset_study`.
- Template class `rRomNoraPawn::cRomNoraPawn` fields: mRomPawnEdit,
  WeightType, Job, AiNo, CharaNo, NameNo, JobLevel, NormalSkill, CustomSkill,
  Ability, EquipItemId. Only identity plus a starting kit; level-dependent
  stats come from the level tables at synthesis time.

#### Updated apply points

1. `FUN_00792510` (search listing), post-call.
2. `FUN_00792610` (favorites / reload / pool fill from lists), post-call.
3. Rift pool post-pass after `FUN_007927c0` (random pool fill).

All VAs are **GOG DDDA.exe** (image base 0x00400000), same build pawnitems
targets (pawnitems' give signature at 0x00461172 matches the Ghidra project).

## Implementation (v0.1.0, 2026-11-24)

Built: persistence plus Discipline for support pawns. Not built yet:
skill-learning tabs for slots 2/3, vocation change.

| file | role |
|---|---|
| `src/realpawns.c` | DllMain, ini (`[features] persist`, `discipline`), log |
| `src/patch.c/.h` | pawnitems' signature-checked patcher + `patch_detour` (trampoline) |
| `src/savehook.c` | save-write detour `0x004B7830` (7-byte MOVZX steal, from pawnhook) |
| `src/pawnxml.c/.h` | strict parse of a `cSAVE_DATA_CMC` block; finds `mCmc[1]`/`mCmc[2]` |
| `src/store.c/.h` | `realpawns\<KEY>.xml` files (verbatim cmc block), loaded at start |
| `src/rift.c/.h` | post-call detours `0x00792510` / `0x00792610` / `0x007927C0` + record overlay |
| `src/discipline.c/.h` | patches A/B/C below |
| `src/game.h` | pBase, party slot, record region constants |

Capture: on each successful DDDA.sav write, inflate, take `mCmc[1]`/`mCmc[2]`
(party slots 2/3), keep slots that are alive in memory (`param+4`) and whose
`mRomPawnUniqueID` is `0x10……` or `0x2…….`, write the block verbatim to
`realpawns\%08X.xml`, update the in-memory copy, re-overlay the pool.

Overlay (`rift.c apply`): only when `rec+0x5C` level equals the stored level.
Writes job, jobLevel, jobExp, jobNext, jobPoint, weaponSkill, ability,
skillLv1/2, abilityInfo, the 3 gameplay members of each equip item, and the
knowledge block. **mStudyData offsets confirmed** from the record property
table `FUN_007855a0`: EncountFrame f32[72] `+0xB8C`, KillCnt u32[72]
`+0xCAC`, UniqueCnt u8[116] `+0xDCC` (mStudyFlag `+0x684`, mLocalStudyFlag
`+0xE40` registered by the same function).

Discipline patches (`discipline.c`):

- A `0x004431FA` (slot 2/3 case of FUN_00442f20, `FMUL [0x014CC42C]`):
  JMP to a shim that parks ST0, calls `FUN_00780380(EDI=param, xp=EBP)`,
  restores ST0, redoes the FMUL and resumes at `0x00443200` (the 10%
  OnlinePoint banking still happens).
- B `0x007803B5`: the `+0x7F4 == 1` JNZ is NOPed.
- C `0x0078040B` (`ADD [EDI+0x2C4],ECX`): skipped when `param+0x008`
  (party slot) >= 2. Support pawns get DP + jobExp, never XP.

Offline checks done: parser against both decoded saves (Wynne `10B302C4`
parsed; pawnlib's `0x11…` pawn rejected); capture → file → reload under wine
with the game-memory check stubbed (`-DRP_TEST_NO_GAME`).

**pawnlib-offline must not be loaded** (the live `dinput8.ini` has
`addons=pawnlib.dll;pawnitems.dll`): it already detours `0x00792610` and
`0x004B7830`, so those two signature checks fail and persistence is only
half installed. The log says which hooks failed.

In-game results (2026-11-24, v0.1.0): gear persisted across release and
re-find. Discipline works: Wynne 0 → 2731 DP and Dominic (`10010156`,
level 1) 0 → 1691 DP with Fighter rank 1 → 3, with XP, level and base stats
unchanged.

### Skill tabs (v0.2.0, `src/skilltabs.c`)

The tab-list setup of `uGUISkillLearn` init `FUN_006f8fd0`
(`0x006F906F..0x006F9095`: values `{0,1}`, count 1/2 via
`FUN_0077da70(EAX=main pawn param)`) is replaced by a JMP to a shim. The
shim fills the 4-int local `[ESP+0x10]` with every present slot (Arisen
first), sets EDI = count, and resumes at `0x006F9095`
(`FUN_004e7fc0(gui, count, values)`). "Present" is `FUN_0077da70`'s test:
`param+4` alive, `param+0x354 == 0`, and an actor in the party table
`*0x018DB4CC + 0x99C` (Arisen) / `+0x9A0 + (slot-1)*4`. The tab callback
`FUN_006ffc70` is generic: `gui+0x270 = value`, redraw, and the label is
taken from the slot value. ini: `[features] skill_tabs`.

Still to check in-game: the tab labels for slots 2/3, learning a skill
(DP spent from the support pawn), setting skills, and that the pawn uses
them after the menu closes (`FUN_00512460` refreshes flagged slots 0..3).

In-game result (v0.2.0): the tabs, learning and setting skills all work for
support pawns. Problem found: Dominic had no Blink Strike, so Burst Strike was
never offered.

### Innate skills (v0.3.0, `src/innate.c`)

Skill table `0x014D4C30`, 0x20 bytes per id (bound 0x1AE): +0x00 vocation
mask (bit 1<<job), +0x04 weapon bits, +0x08 type (1 = innate, 2 = learnable
core), +0x14 cost row index (12-byte rows at `0x01501820`; the
purchase fields are -1 for innate rows). There are 19 innate skills with
vocation mask 0: 30–32 (sword/mace), 90–92 (greatsword/hammer), 140–143
(dagger), 200–202 (staves), 260 (shield), 300 (magick shield), 340/341/390
(bows). The Arisen (all vocations) has all 19. Ada (Fighter + Warrior) has
exactly the sword, greatsword and shield ones. Rift synthesis gives none.

The learn list's innate loop (`FUN_006f7c40`, `0x006F7CE0`) only lists
innate skills learned at grade 1 (`FUN_0077e310(EDI=param+0x72C) == 1`),
as upgrade entries; unlearned ones are skipped, so they can never be bought.

Learned bits, live party param: `param+0x730` grade 1, `+0x768` grade 2
(`FUN_0077e310` tests `[param+0x72C+4/+0x3C/+0x74 + (id>>5)*4]`). Learn action
at `0x006FA5AE..0x006FA618` (`FUN_0077e400` sets the bit, then
`SUB [param+0x344], cost`).

Fix: grant all 19 (vocation ignored, so a later vocation change needs no
revisit) by ORing them into grade-1 bits:

- every official rift record (`rec+0x160`), stored or not, in the same three
  hooks as the overlay;
- live slots 2/3 (`param+0x730`) when the learn screen opens and after each
  save (covers pawns hired before the fix).

ini: `[features] innate_skills`.

**v0.3.0 result: wrong skills.** The 18 innate bits landed (the save
confirmed it), but innate skills are basic moves. Cost-row field +0 is a
message index into the skill-name list in `message/message.pck` ("Onslaught",
"Dire Onslaught", … "Blink Strike" = 7): 30 = Dire Onslaught, 31 =
Takedown, 32 = Controlled Fall; **40 = Blink Strike** (type 2), 41 = Broad
Cut, 45 = Skyward Lash, 46 = Flesh Skewer.

**Vocation starting skills (v0.3.1).** On a vocation change `FUN_00672f60`
walks the per-vocation weapon-key list `0x0185678C[job]` (Fighter = {1 sword,
8 shield}) against the 12-row table `0x01563548` {u32 weapon key, s32 skill,
u8 slot} and, for each skill with `FUN_0077e310 == 0`, calls `FUN_00673020`,
which learns it (`FUN_0077e400`) and equips it. Table: sword 40, greatsword 104,
dagger 152, staff 210+220, archistaff 210+234, shield 272, magick shield
310, bow 350, longbow 402, magick bow 359 (job 4/6 skip 220). Ada has 40, 104 and 272,
and the Arisen has the rest, which confirms this. Rift pawns never pass through it.

**Correction (user):** type 1 is not "innate". Those are DP-bought *core
skills* (e.g. Dire Onslaught, an enhancement of the basic Onslaught combo).
v0.3.0/v0.3.1 wrongly granted all 18 of them; v0.3.2 grants only the
starting skills. Cleanup of the wrongly granted bits: remove the 18 type-1 ids from
mSkillLv1, except the ones a pawn had before (both party copies in the save,
plus the store file).

v0.3.1 granted innate skills plus these 11 starting skills to every official pawn
(the grade-1 bit, only if not known at any grade: record Lv1/Lv2
`+0x160/+0x198`; live `param+0x72C` +0x04/+0x3C/+0x74). It doesn't
auto-equip them like the vanilla path does.

### In-game test plan

1. `make`, then copy `realpawns.dll` and `src/realpawns.ini` next to
   DDDA.exe (`make deploy deploy-ini`). In `dinput8.ini` set
   `addons=pawnitems.dll;realpawns.dll` (pawnlib removed).
2. Start, check `realpawns.log`: `persist: ready`, `discipline: ready`.
3. With Wynne hired, kill a few enemies, check her Discipline goes up and
   her level/XP don't. Rest/save → log shows `capture: slot 3: 'Wynne'
   10B302C4 ... saved`, and `realpawns\10B302C4.xml` exists.
4. Change her gear, save, dismiss her, find her again in the rift (level
   179 search, or favorites/history) → log line `search:`/`dispatch:`/`pool:
   10B302C4 'Wynne' ... restored`, and the preview shows the new gear.
5. Rehire → gear, DP, ranks and bestiary match what she left with.

Watch for: a `record level != stored level` log line (would mean the
key/level assumption is off), and whether skill filters in the search
pick up the restored skills.

## Shared layout

Persistent party data lives at `pBase = *DAT_018db49c`:

    slot 0 Arisen      param = pBase + 0xA76D0
    slot s=1..3 pawns  param = pBase + 0xA6860 + s*0x1660
                       (1 = main pawn 0xA7EC0, 2 = 0xA9520, 3 = 0xAAB80)

`FUN_00442570(base, EAX=slot)` is the canonical slot -> param resolver (and
it is inlined in many places as `slot*0x1660 + 0xA6860`).  The param block is
`cmc + 0x6D0` in pawnlib-offline terms, so dinput8's offsets = param + 0x6D0.

Param block fields (offsets from param):

    +0x004 u8   slot alive
    +0x008 u32  party slot index
    +0x010 u32  current vocation (dinput8 0x6E0)
    +0x2C4 u32  exp          +0x2C8 u32 nextExp
    +0x2CC u32[10] jobLevel  +0x2F4 u32[10] jobExp  +0x31C u32[10] jobNext
    +0x344 u32  mJobPoint (Discipline, cap 999999)
    +0x34C u32  slot 2/3 only: 10% of XP banked for the owner (likely RC reward)
    +0x700 u32  level
    +0x7F4 u32  pawn kind: 1 = main pawn, 2 = support pawn (set to 2 in FUN_0043fca0)

Live actor: `actor+0x3DEC` -> param block; `actor+0x206D` flags
(2 = Arisen, 4 = pawn, 8 = NPC); `actor+0x5854` pawn index.

## 1. XP / DP for support pawns — small job

(Scope note: per the design above, only the Discipline gain (mJobPoint + mJobExp) is wanted.
The level-up machinery described here stays untouched for slots 2/3.)

`FUN_00442f20(mgr, xp, mult, raw)` distributes kill XP over slots 0..3:

- slot 0: `FUN_00780380(xp)` (exp + DP + jobExp) + `FUN_0044b190` (player-only total)
- slot 1: catch-up formula vs. the Arisen's exp, then `FUN_00780380(xp')`
- slot 2/3: **only** `param+0x34C += xp*0.1` (cap 99,999,999). No XP.

`FUN_00780380` (EDI = param, stack arg = xp) has a second gate:

    007803ae  83 BF F4 07 00 00 01   cmp dword [edi+7f4], 1   ; main pawn?
    007803b5  0F 85 D5 01 00 00      jnz 00780590             ; return

(taken only when the param's DTI is the pawn class `DAT_0197413c`).
Only caller is FUN_00442f20, so relaxing it is safe.

Everything downstream is already generic:

- Level-up: `FUN_00b59380(actor,1,0)` is called every frame from the human
  update `FUN_00b5f080` for every non-NPC actor (exp >= nextExp -> level++,
  stats from the per-vocation table at `DAT_018db4cc+0x86C`, new nextExp).
- Vocation rank-up: `FUN_00b59890(actor)` per frame, same pattern on
  jobExp/jobNext/jobLevel.
- DP item multipliers read per-slot equipment (`DAT_018db4b4 + slot*0x11E8`).

Patches: (a) shim in FUN_00442f20 so slots 2/3 also call FUN_00780380 (optionally
keep the 0x34C banking); (b) NOP/relax the jnz at 0x007803b5.

## 2. Vocation / skills for support pawns

### Skills (learn + set) — small/medium

Guild/inn skill screens are `uGUISkillLearn` (DTI 0x01973090, size 0x370,
ctor base `uGUISkillBase` 0x006F75B0), mode `gui+0x2D4` (0/1), created by
`FUN_00512190` / `FUN_00512460`.

- Target character is `gui+0x270` = party slot (0..3, 4 = none); all lookups
  use the generic slot formula (e.g. DP check in `FUN_006fc790`).
- Tab change callback `FUN_006ffc70` copies the tab value into `gui+0x270`.
- On close, `FUN_00512460` already loops slots 0..3 and refreshes actors for
  slots flagged in `gui+0x33C[slot]`.
- **Only limit:** init `FUN_006f8fd0` builds the character tab list with
  count = 1 (+1 if main pawn exists via `FUN_0077da70`), then hides tab widgets
  [count..3] — the layout has 4 tabs.
- `uGUISkill` init `FUN_006f2730` (0x006F2AC0..0x006F2BE5) already builds a
  4-slot tab list (Arisen, main, 0xA9520, 0xAAB80) — copy that pattern.

Open: confirm no further "slot >= 2" / `+0x7F4 == 1` gate inside the learn/set
flow (none found in a first pass; remaining `+0x7F4==1` sites are
FUN_006df310, FUN_006e98a0, FUN_0071f770, FUN_00645b30, FUN_00410b50,
FUN_00416c90, FUN_00b74e40 — the 0x0057Exxx cluster is inclination AI).

### Vocation change — medium/hard

`uGUIJobChange` (DTI 0x019726C4, size 0x1300, vtable 0x01563728, ctor
0x0066FD30, init `FUN_00670130`, state machine `FUN_006711d0`, apply
`FUN_00674360`). Opened by `FUN_00510d80` (town) / `FUN_00512740` (game start).

- Row index == party slot, resolved with the generic formula, and the apply
  path is generic (`param+0x10 = job`, `FUN_00671d00`, `FUN_0077dd00`,
  `FUN_0077dfb0`, flag `pBase+0xAC3C0+slot*4 = 1`, a 4-entry array).
  `FUN_00673d40` already gives non-Arisen slots the 6 pawn vocations.
- **But** it is built for exactly 2 rows: init hardcodes 0xA76D0 / 0xA7EC0,
  loops are `< 2`, and per-row arrays are packed in the 0x1300 object:
  +0x270 short[2][10] unlock cost, +0x29C u32[2] chosen job, +0x2A4 u8[2]
  changed, +0x2F0 2 x 0x7F0 param working copies (ends at +0x12D0, which is
  the next field).
- Option A (recommended): keep 2 rows, remap row 1 -> a chosen pawn slot
  (1/2/3); needs a picker (e.g. cycle on reopen / hotkey) and patching each
  inline slot computation in the class (~10-15 sites).
- Option B: grow to 4 rows — bump allocation size and relocate every row
  array access. Much larger.

## Tooling

Project skills live in `.claude/skills/`:

- `arctool`: inspect/extract `.arc` files (e.g. `romNoraPawnData.arc`).
- `ddsavetool`: decode saves to XML (hired-pawn blocks, `mRomPawnUniqueID`).

The `.exe` binaries are git-ignored and supplied by the user.

### Vocation change via a marker item (1.1.0)

Plan: when the vocation screen opens, take the first present support pawn
(slot 2, then 3) carrying a Neutralizing Elixir, swap its party data into
the main pawn row while the screen is open, swap back on close, and remove
one elixir only if the vocation changed. Implemented in 1.1.0 as a row
redirect (below), not a swap; marker and consumption are configurable.

Save facts (DDDA.sav, Dominic in slot 3 holding one elixir):

- Neutralizing Elixir = item **1529** (a tool, not a consumable).
- Inventories: `<array name="mItem" count="4">` of `cSAVE_DATA_ITEM`, one per
  party slot 0..3 (`mItemCount` + 256 `sItemManager::cITEM_PARAM_DATA`:
  mNum, mItemNo, mFlag, mChgNum, mDay1/2, mMutationPool, mOwnerId, mKey).
  Slot 3's bag: {50 ×1}, {1529 ×1}; mFlag 1, mOwnerId 3, mKey 1.
- Other 1529 hits are in storage (mOwnerId 4, ×2) and elsewhere (mOwnerId 0, ×3).
- Still to find: the live inventory location and the game's item-remove function.

#### Research results (2026-11-24)

**Swapping party data is out.** On apply, `FUN_00671d00(EAX=slot)` calls
`FUN_00458fc0(slot)`, which unequips all 12 gear pieces held in the item
manager (`DAT_018db4b4`, per-owner block `+slot*0x11E8`, equip pointers at
`+0x3D0`), and `FUN_004425a0` recomputes stats for all four slots from
that item manager. Gear, bags and actors are keyed by slot index, not by the
0x1660 param block, so a param swap would unequip the main pawn's gear and
mix up stats.

**Redirect row 1 instead.** The screen's slot-1 accesses all sit in the
uGUIJobChange code (0x0066FD30..0x006744xx). With a global `g_row1` (1 =
vanilla) every patch is a no-op unless an elixir pawn was chosen.

- Hardcoded slot 1 (`pBase+0xA7EC0` = slot-1 param):
  - `FUN_00670130` init: `0x006701F8` (present test, decides whether row 1
    exists at all), `0x0067020B` (current job), `0x00670527`/`0x00670539`
    (alive, +0x354, actor index), `0x006707A6` (name).
  - `FUN_006721b0` (refresh): `0x0067220C` (DP for the unlock-cost check).
- Row-indexed, `IMUL r,0x1660 ; LEA x,[r+pBase+0xA6860]` after `row==4` /
  `row==0` checks:
  - `0x006734F2`, `0x006736F7` (`FUN_00673360`, skill list for the new job)
  - `0x00673D68` (`FUN_00673d40`, vocation list: 3/6/9 entries)
  - `0x006740DC` (`FUN_00674090`, list build + working copy)
  - `0x00674436` (`FUN_006743e0`, "can select" check: DP vs cost)
- `FUN_006711d0` state 0xB (unlock): `0x0067179B` calls `FUN_00442570` for
  the row's param, then `param+0x344 -= cost` (DP; the pawn pays its own).
- `FUN_006711d0` state 3 waits for `pBase+0xAC3C0+row*4` refresh flags of
  rows 0/1 to clear (optional to redirect).
- Apply `FUN_00674360` (called from states 0xC/0xD): small, replace it.
  Per row: `param+0x10 = job`, `FUN_00671d00(EAX=slot; push obj, job)`
  (unequip, starter-gear gifts only in game-start mode `+0x298`, stats for
  all slots, `FUN_00672f60` starting skills), `FUN_0077dd00(ECX=param)`,
  `FUN_0077dfb0`, `pBase+0xAC3C0+slot*4 = 1`.
- Present test `FUN_0077da70(EAX=param)`: `+4 != 0`, `+0x354 == 0`, actor via
  `param+8` (0 → `*0x018DB4CC+0x99C`, n → `+0x9A0+(n-1)*4`) != 0. Vanilla
  hides row 1 when the main pawn isn't present (e.g. dead).
- No save call anywhere in the state machine.

**Items.**
- Per-owner bag container = `itemMgr + owner*0x11E8 + 0x178` (+8 count,
  +0x14 item pointer array, +0x24C carried weight). Owners 0..3 = party
  slots, 4 = storage. Item object: +0x10 s16 itemNo, +0x12 s16 num,
  +0x14 owner, +0x20 flags.
- Find: `FUN_0045f500` thiscall(ECX=itemMgr, EAX=owner; push itemNo, push
  kind=0) → item or 0 (0 also when the owner slot's +4 is 0). Takes the lock.
- Remove: `FUN_00458230(EAX=item, ESI=container; push count)`, under the
  item-manager lock (`itemMgr+4`, taken when `itemMgr+0x1C` or
  `byte 0x018B1B90`). The game's own use: `FUN_004615f0` (dismissed support
  pawn's bag → storage) does `item+0x20 &= ~0x80` then `FUN_00458230`.

#### Implementation (1.1.0, `src/vocation.c`)

`rp_vc_row1` (party slot shown in row 1, 1 = vanilla) and `rp_vc_off`
(its param offset) are read by every shim:

- init: vtable[1] `0x0156373C` (= `0x00670130`) points at a wrapper.
  Before: pick slot 2/3 (present per `FUN_0077da70` rules and carrying the
  marker; logs each slot's alive/gone/actor/marker count). After: rewrite
  row-1 unlock costs `gui+0x284` (s16[10]): flag id `0x014F9024[10+j] < 0`
  → 0, else locked → `0x014F904C[j]`, else 0. Locked = `jobLevel[j] == 1 &&
  jobNext[j] == 0` (user's rule; never true for game-made rift records,
  which reset to rank 1 / next 1 in `FUN_00783bb0` and then get the normal
  thresholds, so in practice support pawns never pay to unlock).
- A1 `0x006701F8`, A2 `0x0067020B`, A3 `0x00670527` (alive/gone/actor index
  block, resumes `0x0067053F` / `0x0067056F`), A4 `0x006707A6`, B
  `0x0067220C`: `pBase+0xA7EC0` → `pBase+rp_vc_off`.
- C: `IMUL r,r,0x1660` at `0x006734EC`, `0x006736F1`, `0x00673D62`,
  `0x006740D6`, `0x00674430`: r = 1 → `rp_vc_row1` first.
- D `0x0067179B`: CALL `FUN_00442570` via a shim mapping EAX (row) the same way.
- E `0x006717E4`: CALL `FUN_00401280` (set shared unlock flag) skipped when
  ESI = 1 and redirected.
- F `0x006713AF`: the close wait reads the redirected slot's refresh flag.
- G `0x00674360`: replaced by `voc_apply` (same per-row calls with EBX = gui,
  ESI = slot, EDI = param; refresh flag per slot; marker removal if
  `consume_marker` and the vocation actually changed).

Item calls: `FUN_0045f500` (find, ret 8) and `FUN_00458230` (remove, ret 4)
under the item-manager lock (recursive critical section at `itemMgr+4`).

### Vocation change via the character tabs (2026-11-27)

Replaces the marker item. The screen keeps its two rows and two tabs
(left = Arisen, right = pawn); the right tab now steps through every
present pawn (slot 1, 2, 3) with the same keys (Ins / PgUp, LCtrl / LAlt,
LB / RB). Row 1 is multiplexed: the redirect patches A-E of 1.1.0 read
`rp_vc_row1`, which now changes while the screen is open.

Research:

- Character tab list `gui+0x2C0` is a generic list (vtable `0x0154C2A0`,
  base `0x01560080`): cursor `+0x9C`, values `+0xA4` (copied by
  `FUN_005ffc70`, count*4 bytes), count `+0xA8`. Input `FUN_006744d0`:
  codes 0x47 / 0x48 call vtable `+0x5C` (prev, `0x00603410`) / `+0x58`
  (next, `0x00603350`). Next: count <= 1 or (cursor == count-1 and no wrap
  flag `+0x86`/`+0x87`) plays the error sound, else cursor++ and posts
  event 0x15, whose callback is field `+0x58` (`FUN_00673920`, right).
  Prev mirrors it with event 0x16 / field `+0x5C` (`FUN_00673830`, left).
  The callbacks are also called directly by the mouse handler
  `FUN_00674710` (left tab: cursor 0, right tab: cursor 1).
- Every screen function reads the tab *value* as the row, so values
  `{0,1,1,1}` keep them all on rows 0/1; a private table maps the cursor
  to the party slot.
- Layout anims (`FUN_01104280(ECX = gui+0x118 entry, seq, force)`):
  entry 0x12 left arrow (0x8C on, 0x140 off, 0x144 off at open), entry
  0x13 right arrow (0x8E on, 0x141 off, 0x145 off at open), entry 0x24 tab
  highlight (0 left, 1 right, 2 Arisen only).
- Tab names: text objects `[[[gui+0x104]+4]+0xE8]` + 0x24 (Arisen) /
  + 0x2C (pawn), vtable `+0x54`(name, c, c, len), written once in init.
  Name: `param+0x708 ? *(+0x708)+8 : param+0x70C`, or message
  `*(pBase+0xBE348)` id `param+0x704` when `pBase+0x16D8` and
  (`pBase+0x30 < 1000` or the id is in `0x0153EA38[5]`).
- Per-row state: chosen job `+0x29C[2]`, changed `+0x2A4[2]`, unlock costs
  `+0x270[2][10]` (set to 0 once paid), working copy `+0x2F0 + row*0x7F0`
  and 5 models per row (`FUN_00674090(gui, row, job)`, stdcall, keys
  `row*1000+job`, rebuilt from the row's param each call). DP and unlock
  are paid at selection (state 0xB); the vocation itself is applied on
  close (state 0xD, `FUN_00674360`).
- Two more 2-row assumptions: the exit check `FUN_00673300` (list
  `+0x2B0` field `+0x24`) loops rows 0/1 for a pending change, and the
  close wait (F) checks rows 0/1.

Implementation (`src/vocation.c`):

- init wrapper: targets = present slots 1..3 in order; row 1 = the first
  one (so init's own present / name / anim logic covers a dead main pawn
  too); per-slot pending state (job from the param, costs).
- H `0x00670456`: CALL `FUN_004e7fc0` via a shim that passes count =
  1 + pawns and values `{0,1,1,1}` (only when init found row 1 present).
- I `0x00673830` / `0x00673920` entries: shim maps the cursor to a slot;
  slot 0 runs the left body, any pawn runs the right body. A different
  pawn first swaps row-1 state out / in (`g_pend`), rebuilds the row-1
  models and rewrites the right tab's name.
- J `0x0067395C`: the right body's right-arrow anim is 0x8E (on) while
  a next pawn exists, else 0x141 as vanilla.
- K `0x0067331A`: exit asks for confirmation if any target has a
  pending change.
- F: row 1 waits for the refresh flags of slots 1..3.
- G: applies row 0 and every pawn with a pending change.
- M `0x006747E5`: clicking the right tab while on a pawn calls the
  list's next (vtable `+0x58`), like the key.
- Marker item, item find/remove and the `[vocation]` ini section are
  gone; pawn progression no longer needs the give patch
  (`give = pawn_gear || inclination_elixirs`).

### Inclination elixirs on any pawn (research, 2026-11-25)

Goal: allow Use on the nine inclination elixirs and the Neutralizing Elixir
from the main pawn's or a support pawn's inventory, applying the effect to
that pawn.

**Data.**
- Save: `mInfo[ INFO_TYPE_* ]` inside each cSAVE_DATA_CMC, 9 × {u32
  mInfoType, f32 mValue, u32 mStatus}. Order: 0 BELLIGERENT (Scather),
  1 PRUDENT (Medicant), 2 POOR_AIM (Mitigator), 3 STRATEGY (Challenger),
  4 TACTICS (Utilitarian), 5 PROTECTION (Guardian), 6 SAME_SUPPORT (Nexus),
  7 CURIOSITY (Pioneer), 8 GATHER (Acquisitor). mStatus: 2 = dominant,
  1 = active, 0 = inactive. Also `mInfoEx[TALK, SKILL_USE]` (type + value).
- Party param (0x1660 block): mInfo at **+0x14BC**, stride 0xC (serializer
  `FUN_00780d30`). Rift record (0x14E8): mInfo at **+0x1348** (property
  table `FUN_007855a0`).
- Save facts: main pawn BELLIGERENT 995 (2) + TACTICS 877 (1); Dominic
  (10010156) TACTICS 660 (1) + SAME_SUPPORT 700 (1), the rest 0.
- realpawns does **not** persist or overlay mInfo yet, so an elixir effect
  on a support pawn would survive only while hired.

**Items.** 1520..1528 = the nine elixirs in the order above
(`itemNo - 0x5F0` = index); 1529 = Neutralizing Elixir.

**Inclination controller.** `ctrl = *(actor+0x2E64) + 0x88`; `ctrl+4` = the
AI object X (`X+4` = actor). Bound by `FUN_0057e360` (ESI=ctrl, EAX=X):
`ctrl+0x10 + i*8` points at `param+0x14BC + i*0xC` (param from
`actor+0x3DEC` when `actor+0x206D & 4`, else `actor+0x5870`), then
`FUN_0057f370(1)`.
- `FUN_0057f370(EAX=ctrl, push refresh)`: no gate. Sorts the 9 values,
  rewrites every mStatus (top ≥ `DAT_017d51ec` → 2, ≥ 600 → 1, max two
  active) and rebuilds the active lists `ctrl+0x68/0x74`, `+0x7C/0x88`,
  `+0x90..0xA0`, `+0xBC..`. This is what the AI reads.
- Shared gate in every mutator (`FUN_0057ef30`, `FUN_0057e770`,
  `FUN_0057e520`, `FUN_0057eec0`) and the check `FUN_0057f160`:
  `ctrl+8 == 0`, `X+0x2AC != 0`, `*(DAT_018db49c+0x30) < 9000`, and
  **`param+0x7F4 == 1`** (main pawn only). This gate is why support pawns
  never drift.
- Apply: `FUN_0057ef30(EAX=ctrl; push itemNo)`. Elixir: `FUN_0057e770`
  (chosen value → 650, others above 500 lowered via
  `FUN_0057def0/deb0`), or the "already active" path (`FUN_0057ecb0`,
  `FUN_0057e520`). Neutralizing (`FUN_0057eec0`): every value →
  `DAT_018db594` (minimum), `ctrl+0x7C = ctrl+0xBC = 0`. Each ends in
  `FUN_0057f370`.

**Use flow.**
- Item submenu draw `FUN_0066a4c0` and confirm `FUN_0066acb0` both call
  `FUN_00460cb0(EAX=item; push owner)`, with owner =
  `gui[0x2B0 + gui[0x2A8]*4]` (the inventory tab's party slot). **Any owner
  ≠ 0 returns 5**: Use is disabled for every item in a pawn's inventory.
  Return codes: 0 usable, 1 not usable, 2 busy, 3 equip clash, 4 elixir not
  applicable (message 0x110), 5 not your inventory (message 0xF8).
- For elixirs, `FUN_00460cb0` → `FUN_00441fa0` → `FUN_00441a00(itemNo)`:
  main pawn actor (`*0x018DB4CC+0x9A0`), HP > 0, `actor+0x2E64` set, then
  `FUN_0057f160(EAX=ctrl)`.
- Use = `FUN_0066b230(this=gui, EAX=item; push owner)`. This is already
  owner-generic: actor = Arisen (0) or `0x9A0+(owner-1)*4`, then
  `FUN_00b747f0(actor, item, 1, 0, 0, 0)`. That calls the item effect on
  the **owner's** actor (vtable +0x2DC = `FUN_00b74e40` for the human
  classes) and removes one item from the owner's bag
  (`FUN_0045edf0(EAX=mgr, EDI=owner; itemNo, 1, 0)`).
- `FUN_00b74e40` (this = actor, item): at `0x00B7504F..0x00B75086`, if
  itemNo ≥ 0x5F0 and `FUN_00441a00(itemNo)`, it calls
  `FUN_0057ef30(main pawn ctrl, itemNo)`. **It always targets the main
  pawn**, whoever is `this`.

**What an implementation needs.**
1. Menu gate: hook `FUN_00460cb0` entry. If owner is 1..3 and item is
   1520..1529, return 0 or 4 from our own check on that pawn (present,
   HP > 0, ctrl bound, quest < 9000). Leave every other case untouched (5).
2. Effect redirect at `0x00B7504F`: target = `this` when `this` is the
   actor of party slot 2/3 (and equals the item's owner); otherwise the
   vanilla main pawn. This handles the item being used from the Arisen's
   bag (vanilla), from the main pawn's bag (same), and from a support bag.
   It is also safe if elixirs turn out to be party-wide items applied to
   every actor.
3. Gate bypass for support pawns: around the `FUN_0057ef30` call, set
   `param+0x7F4 = 1` (and clear `ctrl+8` if set), then restore. Outside the
   call, support pawns stay frozen as in vanilla.
4. Persistence: add mInfo (and maybe mInfoEx) to `rp_pawn` / pawnxml, and
   overlay into rift record `+0x1348` so the new inclination survives
   release and re-hire.
5. Marker conflict: 1529 is also the vocation-change marker. Using it would
   neutralize the pawn and consume the marker.

**Still to verify in-game.** For slot 2/3 actors: `param+0x7F4`, `ctrl+8`,
`X+0x2AC` (log them). Elixir item flags (`*(item+4)+0x38` bits 12..14:
party-wide = 4; `+0x58` bit 13: held-item/animation path). Whether hiring
copies record `+0x1348` into param `+0x14BC`.

#### Implementation (1.2.0, `src/inclination.c`)

- M `0x00460CB0` (entry, `CMP [ESP+4],0` → JMP): owner 1..3 and item
  1520..1529 → `inc_usable` returns 0/1/2/4/5 (held item → 1, no Arisen
  → 5, item busy → 2, owner 1 → `FUN_00441a00`, owner 2/3 →
  `support_refusal`). Everything else runs the original code. Each answer
  is logged once per bag owner and item, with the item flags
  (`def+0x38`, `def+0x58`).
- E `0x00B7504F` (10 bytes → JMP, resume `0x00B75086`): `inc_effect(EBX
  actor, EBP item)`. Owner 2/3: only when `actor` is that slot's actor →
  `apply_support`. Owner 1: only when `actor` is the main pawn. Otherwise
  (owner 0) vanilla: `FUN_00441a00` → `FUN_0057ef30(main ctrl)`. Before and
  after values are logged.
- `support_refusal`: param alive/not gone, actor, `actor+0x1D0C` > 0,
  HP > 0, X = `actor+0x2E64`, `ctrl+4 == X`, `X+4 == actor`,
  `X+0x2AC`, `actor+0x3DEC` == the slot param, `ctrl+0x10` ==
  `param+0x14BC`, progress < 9000, actor vtable +0x2DC == `FUN_00b74e40`.
- `apply_support`: `param+0x7F4 = 1`, `ctrl+8 = 0`, `FUN_0057ef30(ctrl,
  itemNo)`, restore both.
- Persistence: `rp_pawn.incl_*` (optional, `has_incl`) parsed from
  `mInfo[ INFO_TYPE_* ]`; rift overlay writes record `+0x1348`. Capture log
  lists the active inclinations. The existing store files already hold
  mInfo (parser checked natively against all three).
- Since pawn items (2026-12-04) the M patch lives in `src/pawnuse.c` (see the next
  section); `inc_usable` is now `inclination_usable()`.

### Items from any pawn's inventory (2026-12-04)

Goal: Use enabled for items in a pawn's bag, acting on that pawn
(curatives, cures and buffs, specialty arrows). Dynamic: whatever the
Arisen may use, minus the Arisen-only items.

Research (owner 0 = Arisen, 1 = main pawn, 2/3 support, 4 storage):

- Gate `FUN_00460cb0(EAX=item; push owner)`: `owner != 0` → 5. Then:
  `def+0x38 & 0x3E0 == 0x60` → 1; `item+0x20` bit 8 → 2;
  `def+0x38 & 0x7000 == 0` → 1; no Arisen actor → 5;
  `FUN_00441fa0(EDX=itemNo)` false → 4 (true for everything outside the
  elixir range and the 0x5FA..0x628 list in `FUN_00460360`); held item (`def+0x58` bit 13)
  → weapon `FUN_00442570(EAX=0)+0x18` (Arisen's; for owner n it is
  `pBase+0xA6860+n*0x1660`, the slot param) must have family
  (`id>>24`) 10 or 11, else 3; item specials 0x11D, 0x736/0x739/0x740/
  0x74A, 0x73A → 2 in some states; else 0.
- Use `FUN_0066b230(this=gui, EAX=item; push owner)`: actor = owner's;
  0x42 / 0x6BC and 0x96 run Arisen-only flows for any owner, owner 0
  with `def+0x38 & 0x78000` opens a screen; everything else calls
  `FUN_00b747f0(actor, item, 1, 0, 0, 0)`.
- `FUN_00b747f0`: effect via actor vtable +0x2DC on the actor of
  `item+0x14` (use-kind 4 = every party actor); held items set
  `actor+0x3D80` = item, `item+0x20 |= 2` (readied; same item again
  unreadies), `FUN_00b74ce0` maps 0x83..0x8C / 0x111 to arrow kind
  `actor+0x3CBC`; removes one from the owner's bag (`FUN_0045edf0`). The
  pawn AI's item actions (`FUN_00add680`, `FUN_00ade7c0`, `FUN_00b04320`,
  `FUN_00b10220`) call it too, with effect 0.
- Effect `FUN_00b74e40` (this = actor): HP `def+0x70`, stamina
  `def+0x72`, `FUN_00853a50` cures and buffs (`def+0x68..0x6E`, debuff
  levels), all on `this`.
- Readied arrow writers: only `FUN_00b747f0`, the actor reset in
  `FUN_00b54b30`, the per-frame clear in `FUN_00b5f080` (weapon family
  not 10/11) and `FUN_00b80c70` (restore from the bag item with bit 1,
  skipped for actors with `0x206D & 8` / `0x206E & 0x18`).

Implementation (`src/pawnuse.c`, ini `[features] pawn_items`, which
replaces `inclination_elixirs`):

- M `0x00460CB0` (entry `CMP [ESP+4],0` → JMP): owners 1..3 →
  `pawn_usable`; others run the original code.
- Elixirs 1520..1529 → `inclination_usable` (5 if its E patch is not
  in place). Others: vanilla's order with the owner swapped in: 1 / 2 /
  1 / no Arisen 5 / Arisen-only 5 (`def+0x38 & 0x78000`, 0x42, 0x96,
  0x11D, 0x6BC, 0x736, 0x739, 0x73A, 0x740, 0x74A: quest / DLC items,
  confirmed by the user) / pawn not present, inactive or down 4 /
  `FUN_00441fa0` false 4 / held item without a bow in the owner's slot
  param 3 / 0. Logged once per bag owner and item, with the def flags.
- No patch on the Use or effect path.
- Open: the pawn AI may re-pick arrows on its own (deferred by the user).

## Pawn leveling via clones (design + research, 2026-11-25)

### Design (agreed with the user)

- Hiring an official rift pawn (`0x10LLIIII`) creates a **clone** with its own
  key `0x1200nnnn` (running id from a persisted counter, never reused). The
  vanilla pawn stays pristine and can coexist with any number of clones of it.
- Each clone has one store file holding the full captured block plus its
  origin (vanilla key → bank + template index). Clones level up; level, exp,
  nextExp and base stats are persisted.
- Search by level L: the store folder is scanned on **every** search; clones
  whose saved level is L are listed first, the rest is filled with vanilla
  pawns. Clones in the party stay listed (the game marks them itself).
- Missing file → the clone just isn't listed; favorites can't resolve it.
- Story pawns (`0x20…`) are **not** persisted any more (vanilla, Discipline
  only). Existing `0x10…`/`0x20…` store files are deleted by the user.
- Support-pawn XP follows the main pawn's formula.

### Research results

**Template identity.** `FUN_00792510` (search, EAX = level): bank =
bracket index of the level in `DAT_014eb954` (33 banks at `mgr+0x0C+bank*4`),
index = `rand % bank->count (+0x64)`, template = `bank->list(+0x70)[index]`,
then `FUN_00792c10(mgr, out, template, level)` and the key stamp. So
(bank, index) is the person; any template can be synthesized at any level by
calling `FUN_00792c10` directly. Clone origin = its vanilla key at hire (bank
from LL via the bracket table).

**Search builder** `FUN_0047a260(builder, list, items)`, called from the rift
UI `FUN_00739800`. Mode `builder+0x154C` (1 = search by level, 9/0xD,
10/0xE, 0xB/0xF = key lists dispatched through `FUN_00792610`). Mode 1: 100
listings, each `FUN_00792510(builder+0x1574, rec; EAX = [builder+0x1528])`
→ **query level = builder+0x1528**. Duplicate keys (vs. items already listed)
are re-rolled up to 100 times. Each record is converted to a 0x1660 param by
`FUN_00446e90` (record+0x13E4 block → param+0x1550, so **param key =
+0x15E4**). Item flags: 0x1000 when param level (`+0x700`) == 0 (and such
items are dropped in modes 0xD/0xE/0xF), 0x800 when `FUN_00739780` finds the
key in another list.
→ Injection: arm on `FUN_0047a260` entry when mode == 1 (scan the folder,
queue clones with level == `[builder+0x1528]`), serve the queue from the
`FUN_00792510` wrapper (synthesize origin template at L, overlay, stamp clone
key), disarm on return. `FUN_0047baf0` (other builder in `FUN_0047b7d0`,
also calls `FUN_00792510`) skips keys already in the party.

**In-party check** `FUN_00447800` (ESI = pBase, EAX = rec+0x13E4): compares
key `+0x94` (= rec+0x1478) with slot 2/3 param `+0x15E4`
(`pBase+0xAAB04` / `+0xAC164`), alive flags `+0xA9524` / `+0xAAB84`.
Key-based → clones in the party match their listed copy.

**Dispatch of an unknown `0x12…` key** (`FUN_00792610`): top nibble 1 →
level = `(key>>16)&0xFF` (>200 → 0), bank by bracket, index clamped to 0 if
out of range, synthesize. With `0x1200nnnn` the result is a harmless
**level-0** record (synthesis loop skipped for level ≤ 1), which the list
flags 0x1000 and drops from the offline key lists. So the id must keep bits
16..23 zero (or > 200): 65,535 ids. pawnlib's `0x11…` keys rely on the same.

**Hire.** `FUN_0043e0c0(mgr, idx, ?, rec, flag)` (callers: `FUN_0043fca0`,
rift UI `FUN_0073a1d0`, `FUN_00b99e00`): if party slot `idx` (0 = main pawn,
1/2 = slots 2/3, param = `pBase+0xA7EC0+idx*0x1660`) is free, calls
`FUN_00446d40(rec → slot)` (copies record+0x13E4 → param+0x1550 incl. the
key), bumps a hire counter (`FUN_0044aec0`, `pBase+0xB8878`) and marks the
slot alive. Reverse copy slot → record: `FUN_004474b0` (used on dismissal
by `FUN_00447f70`, which files the pawn into the 0x9E470 record list).
→ Clone hook: pre-call on `FUN_0043e0c0` (flag == 0, idx 1/2, rec key
`0x10…`): stamp the new clone key into rec+0x1478 so everything after the
copy already sees it; commit the counter only when the call returns 1.

**Synthesized stats** (record, f32): `0x1E0` mHp, `0x1E4` mHpMax, `0x1E8`
mHpMaxWhite, `0x1EC` mStamina, `0x1F0` mStaminaBase, `0x1F4` mStaminaLv,
`0x1F8` mBasicAttack, `0x1FC` mBasicDefend, `0x200` mBasicMgcAttack, `0x204`
mBasicMgcDefend; `0x208` mExp, `0x20C` mNextExp (synthesis leaves both 0;
the hired Wynne had exp 0 / nextExp 416700). Party param: `+0x2A0` HP max
(cap 9999), `+0x2B0` stamina, `+0x2B4..+0x2C0` atk/def/matk/mdef, `+0x2C4`
exp (within the level), `+0x2C8` nextExp, `+0x700` level.

**XP.** Exp is per level: total = `FUN_00b597b0(level)` + `exp`. In
`FUN_00442f20`, slot 0 computes the Arisen's total; slot 1 (main pawn) gets
`xp + (ArisenTotal − PawnTotal) × f × 0.01`, clamped ≥ 0, where `f` =
`(*(pBase+0xB8754))->vtbl[0x3C](0)`. A pawn ahead of the Arisen gets less,
down to 0. Slots 2/3 only bank 10% into `+0x34C`. Discipline patch A already
calls `FUN_00780380` for 2/3 and patch C skips the exp add; for clones, use
the slot-1 formula and let the exp add through.

**Level-up** `FUN_00b59380(actor, fx, force)`: generic (stats from the
vocation table, nextExp = `FUN_00b596e0(level)`, cap 200). Skipped for
pawn actors (`+0x206D & 4`) while `actor+0x273C & 0x8000` — looks like a
transient state flag (the main pawn levels through the same check). Verify
in-game that slots 2/3 level.

#### Implementation (1.3.0)

- `pawnxml`: `rp_key_vanilla` / `rp_key_story` / `rp_key_clone`
  (`0x1200nnnn`, n = 1..65535); the parse also requires mExp, mNextExp and
  the ten stats (record `+0x1E0` order: mHp, mHpMax, mHpMaxWhite, mStamina,
  mStaminaBase, mStaminaLv, mBasicAttack, mBasicDefend, mBasicMgcAttack,
  mBasicMgcDefend).
- `store`: files `realpawns\1200nnnn.xml` = header line
  `<!-- realpawns clone of 10LLIIII -->` + the CMC block. The cache resyncs
  with the folder (mtime + size) in `store_rescan`; deleted files drop
  out, other key families are ignored. `next_id.txt` = next number, never
  below the highest file + 1. Hires not yet saved keep their origin in a
  small pending table. Capture: clone → write; vanilla key in the party
  (hired before 1.3.0) → new clone number, live param `+0x15E4` rekeyed,
  block text rekeyed, written; anything else skipped.
- `rift`: detours on `FUN_0047a260` (rescan; mode 1 queues the clones at
  `[builder+0x1528]`, clamped 1..200, newest first), `FUN_00792510` (post:
  next queued clone), `FUN_00792610` (post: clone key → build; a missing
  file leaves the game's level-0 record), `FUN_007927c0` (post: overlay
  clones in the region without rebuilding, innate grant), and
  `FUN_0043e0c0` (pre: flag 0, idx 1/2, free slot, vanilla rec key → stamp
  a new clone key into rec+0x1478; post: restore on failure). Build =
  `FUN_00792c10(mgr, rec, template(origin), level)` + overlay (level,
  stats, exp, nextExp, everything from 1.2) + key. Signature checks also
  on the synthesizer prologue and the bracket table.
- `discipline`: patch A's shim calls `support_xp(param, xp, [ESP+0x18])`,
  which for clones (and `leveling = 1`) returns the slot-1 catch-up
  amount; patch C lets the exp add through for clone keys.
- ini `[features] leveling` (default 1; forced off without `discipline`).
- Since 1.4.0, `persist` only gates writing: `store_init`, the rift hooks
  and the save hook are always installed (so clones, leveling and the
  innate grants in the rift hooks and on save work either way), and
  `on_save_written` skips `store_capture_save` when `persist = 0`. Clone
  files already in `realpawns\` are still read (search, dispatch, pool)
  but never rewritten. Log: `clones: ready` + `persist: on/off`.

## Configuration cleanup (1.4.0)

The ini switches grew one per experiment; they are folded into four
`[features]` keys (no compatibility with the old keys, by decision):

| key | covers (old keys) |
|---|---|
| `persist` | unchanged: `store_capture_save` on save |
| `pawn_progression` | `discipline`, `leveling`, `skill_tabs`, `vocation_change` |
| `inclination_elixirs` | unchanged |
| `pawn_gear` | `[gear] keep_items`, `skip_prompt`, `allow_equip`, `upgrade_pages` |

- `innate_skills` is gone: always on (only `innate_init`'s table check can
  turn it off).
- `allow_give` (give + withdraw patches) is derived: on when any of
  `pawn_progression`, `inclination_elixirs`, `pawn_gear` is on, because
  the marker (1529) and the elixirs (1520-1529) are restricted items.
- `[vocation] marker_item` / `consume_marker` stay as tuning values.
- Log: `pawn progression: ready (marker item N, kept|used up)`,
  `pawn gear: ready`, or `pawn gear: disabled ..., giving restricted
  items on`.
- Offline checks: parser against the five 1.2 files (stats, exp, nextExp
  read); store round trip under wine (load with origin, legacy file
  ignored, counter recovered from files, capture of a crafted save with a
  clone key, external edit reloaded, deleted file dropped).

## Gear for support pawns (1.4.0)

pawnitems 1.0.0 (`~/repos/pawnitems`, f1eae1c) folded in: `src/unequip.c`
and `src/restrict.c` are its files with the log callback dropped (realpawns
sets it once) and labels renamed `gear/...`.  Same GOG addresses, same
signatures; details are in the source comments and in pawnitems.md.

- `gear/send_away` `0x00647B1C`, `gear/prompt` `0x00646FFC` (uGUIEquipment
  close / action: support-pawn branches skipped).
- `gear/equip` `0x006455C5` (resume `0x006454A6`), `gear/give`
  `0x00461172` (JZ to JMP), `gear/withdraw` `0x0071F66E` (+37, JNC NOPed).
- `gear/upgrade pages` `0x006EA4B7` (+10, JNZ to JMP): new in realpawns,
  not in pawnitems. `uGUIShopUpgrade` (DTI `0x01972FA8`, size 0x890, ctor
  `FUN_006e9980(mode)`, init `FUN_006e9fa0`) serves both the smiths (mode 0)
  and Barroch (mode 1, `gui+0x608`). Its page list `FUN_006ea420` adds one
  page per present slot 0..3 and then storage (4), with count `gui+0x640`,
  page slots `gui+0x644[]` and page data `gui+0x2A0 + slot*0xAC`, but skips
  slots 2/3 when mode == 1. The other mode-1 checks (`0x006EABC5`,
  `0x006EBA15`, `0x006ED183`, `0x006F05xx..0x006F1220`) cover messages,
  costs and level caps and don't involve the slot.
- ini `[gear] keep_items, skip_prompt, allow_equip, allow_give` (pawnitems'
  `[unequip]`/`[restrict]` keys, one section), plus `upgrade_pages`.
- Why: the Neutralizing Elixir / inclination elixirs are restricted items
  (def +0x58 bit 19); without `allow_give` they can't be handed to a
  support pawn (checked by the user in game), so vocation change and the
  1.2.0 elixirs depended on pawnitems.
- Not compatible with pawnitems.dll loaded too, by decision: no module
  check; the second loader's signature checks fail and it logs that.

## Wakestone: keep a pawn on request (2026-12-06)

### Design (agreed with the user)

- Hiring no longer makes a clone. Every hired pawn (slots 2/3, any key)
  earns XP with the main-pawn formula and levels up. The game's save
  holds the full `cSAVE_DATA_CMC` of party slots, so the progress lasts
  while the pawn stays in the party. Once it leaves, only its key
  remains (history/favorites), and the rift rebuilds a `0x10LLIIII` key
  from its template at level LL: the original state.
- Using a Wakestone from a support pawn's bag makes an official rift
  pawn (`0x10…`) a clone (`0x1200nnnn`), consuming the Wakestone. From
  then on every save writes its file, as for 1.3/1.4 clones. A clone
  hired again stays a clone.
- Greyed out for clones ("already kept"), non-official keys (online,
  story, pawnlib), the main pawn, and with `persist = 0` (without the
  file the origin is lost after a restart, and the clone could never be
  saved).
- Future (user's wish): full support for online/story pawns. That needs
  the store to rebuild the whole record (appearance, name, voice, ...),
  not template + progress; pawnlib's `nora_pawn_to_record` does that.
- The game saves before the rift opens, and pawns don't change inside
  it, so the rift only ever sees saved state.

### Research

- Item number: the game's own number is **151** (`0x97`), read from
  `item+0x10` of the Wakestone in a pawn's bag. The user knows it as
  152; the mismatch is to be checked later (`ITEM_WAKESTONE` in
  `pawnuse.c`).
- Def flags `0x00030483` / `0x00000000`: use kind (`+0x38` bits 12..14)
  is 0, so the gate answers 1 ("not usable") for everyone. Bits
  `0x30000` (in `0x78000`) would make `FUN_0066b230` open a screen, but
  only for the Arisen's bag (`0x0066B399` tests owner first).
- No Wakestone case in the gate `FUN_00460cb0`, the Use action
  `FUN_0066b230`, the dispatcher `FUN_00b747f0` or the effect
  `FUN_00b74e40`. Respawn and the dead-NPC option run elsewhere.
- `FUN_00b747f0` with use kind 0: effect on the owner's actor (vtable
  `+0x2DC` = `FUN_00b74e40(item, flag)`, thiscall, `RET 8`), optionally
  the same effect on the others (`actor+0x3EF8 & 4`, skipping the
  owner), then for any non-held item except `0x6BC`:
  `FUN_0045edf0(EDI = owner; itemNo, 1, 0)` at `0x00B74CB4` removes one
  from the owner's bag. So consumption needs no code.
- Live rekey: writing a party slot's `param+0x15E4` was proven by the
  1.3.0 save-time conversion (now removed). Doing it at Use time means
  the next save already carries the clone key. Quitting without saving
  undoes it; only the clone number is burned.

### Implementation

- `pawnuse.c`:
  - gate: item 151 goes to `wakestone_check` (owner 2/3, not busy,
    persist, `pawn_refusal`, key vanilla) instead of `pawn_check`.
  - W `0x00B74E40` detour (5 bytes, sig
    `83 EC 14 53 55 8B 6C 24 20 8B D9`): a Wakestone whose bag owner
    (`item+0x14`) is 1..3 skips the effect (`RET 8`), and when the actor
    is the owner's own, `store_new_clone(key)` + `param+0x15E4 = clone`.
    Installed only with `persist` (`pawnuse_install(elixirs, persist)`).
- `rift.c`: the hire detour only logs (key, "clone, kept" / "a
  Wakestone keeps it").
- `store.c`: capture skips `0x10…` keys (log: "rift pawn, not kept");
  the rekey of the saved block is gone. `store_forget` is internal.
- `discipline.c`: patch C and `support_xp` no longer check for a clone
  key; every slot 2/3 pawn levels (with `pawn_progression`).
- Log: `wakestone: slot N: 10LLIIII is now clone 1200nnnn, kept from
  the next save on`, then `capture: slot N: ... saved`.

## Full clones: any hired pawn (2026-12-06)

### Decisions (user)

- A Wakestone keeps any hired pawn, not only official rift pawns. Story
  pawns are not excluded (only Rook ever joins). The GOG build has no
  online pawns; Steam support is planned.
- Online pawns are copied as **offline** pawns: no online info (creator
  name, online id), so nothing is ever sent back to the creator.
- Planned: a Wakestone from the main pawn's bag saves a *copy* of the
  main pawn (main pawn untouched; file written from the next save under
  a new clone number). It never carries `mPawnType` (record `+0x13DC`,
  hired into `param+0x7F4`, the "own main pawn" flag).

### Research: the rift record is a whole saved pawn

pawnlib-offline (`~/repos/pawnlib-offline`, `pawnconv*.{c,h}`) serves
archived main pawns, which have no template: it synthesizes a record
from any template (the game's own call) and overwrites pinned fields
parsed from the `cSAVE_DATA_CMC` block, offsets verified in game. Its
set adds to ours: name `+0x08` (25), nickname `+0x28` (u32), gender
`+0x2C`, voice `+0x2D`, appearance `+0x2E` (39 u8, `mPersonality` ..
`mBeardNo` in document order), `mInfoEx[2]` `+0x13B4` ({u32 type, f32
value}). It doesn't write mJobExp/mJobNextExp/mJobPoint (we do).

The hire copy `FUN_00446d40(EAX = slot idx, ECX = pBase; rec, ?)`
shows that the 0x14E8 record is an in-memory `cSAVE_DATA_CMC`, in the
save's order, and that everything a hired pawn has comes from it:

| record | what | goes to |
|---|---|---|
| `+0x04..0x57` | `mEdit` | `FUN_007851e0(ESI = rec+4, ECX = pBase+0xAC234+idx*0x54)`: per-slot edit block |
| `+0x58..0x67F` | `mParam` | `FUN_00446a70(rec+0x58, param, idx+1, ?)` + `FUN_004464a0(EDI = rec+0x58, ESI = param)` |
| `+0x680` | dword | `param+0x7F0` |
| `+0x684..0x13DB` | study, mInfo, mInfoEx, ... | `param+0x7F8` (0x356 dwords) |
| `+0x13DC` | `mPawnType` | `param+0x7F4` (1 = own main pawn) |
| `+0x13E0` | `mEmployGamePlayTime` | `param+0x1650` |
| `+0x13E4..0x14E7` | `mOnlinePawnInfo` (key `+0x1478`) | `FUN_00778b00` → `param+0x1550` |

So writing every lasting field over a valid record gives the whole
pawn; the template only supplies the base. Left as the template's:
`mOnlinePawnInfo` (except the key), `mPawnType`, transient status
(mCStatus*, mCstmSkill*, mUseSceneTalk, quest-leave flags, mStatus),
mGold / OnlinePoint, mPresentItem.

### Implementation

- `pawnxml`: optional `has_edit` (name bytes, nickname, gender, voice,
  39 appearance bytes) and `has_incl_ex` (mInfoEx). Checked offline
  against all 25 existing clone files (all parse with both).
- `rift.c`: `overlay()` writes mEdit and mInfoEx. `clone_template()`:
  origin `0x10LLIIII` → its own template (as before); any other origin
  → template 0 of the saved level's bank, and only if the file had
  mEdit. Log: `... (of 2xxxxxxx, own looks) ...`.
- `store.c`: the header origin may be any key; `store_origin(key,
  &origin)` returns found/not found (origin 0 is valid now).
- `pawnuse.c`: the Wakestone is usable for any non-clone in slot 2/3.

## Main pawn copy (2026-12-06)

- A Wakestone from the main pawn's bag (owner 1) asks for a copy:
  `wakestone_check` → usable unless a copy is already pending;
  `wake_effect` → `store_request_main_copy()`. The main pawn's key is
  not touched (it is `0xFFFFFFFF`, `mPawnType` 1 in the user's save).
- The next save capture reads `mCmc[0]` too (`rp_find_party_blocks`
  now returns all three blocks) and, if a copy is pending,
  `copy_main()`: allocate a clone number (kept across retries until the
  file is written), set `mRomPawnUniqueID` = the clone key and
  `mPawnType` = 0 in the block text (`set_scalar`), re-parse it, and
  write the file with origin = the main pawn's key. Not a `0x10…` key,
  so it is rebuilt template-free with its own looks.
- `mPawnType` is not written into records anyway (`+0x13DC` stays the
  template's), but the file carries 0 so nothing can ever read the
  copy as the player's own pawn.
- Quitting without saving drops the request (and the save still has
  the Wakestone). No number is used until the save writes the copy.
- Checked under wine against the user's save: the copy of 'Nana' (lv
  131) is written as `12000001.xml` with key `0x12000001`, `mPawnType`
  0, origin `FFFFFFFF`; a second capture without a request writes
  nothing.

## Clones that leave the party (2026-12-06)

Problem: capture read only the party blocks `mCmc[1..2]` of slots still in
the party, so a clone that died (Death, drowning) or was dismissed between
two saves kept its previous save: progress since then lost, and gear taken
from it came back on the next hire (duplication).

Findings (user's saves before/after a drowning and a Death kill):

- Leaving the party is `FUN_0043e770(pBase, idx, died, ?)` (stdcall, `ret
  0x10`; idx 0 main pawn, 1/2 = slots 2/3). Callers: `FUN_0043e3c0`
  (dismissal, died = 0) and `FUN_0043e4c0` (return to the rift after dying,
  died = 1, which bumps `mDieCnt`). For a support pawn it runs
  `FUN_00448810` (online counters `param+0x15D0..`: mWithTime, mEmployCnt,
  mDieCnt, ...) → `FUN_00447f70`, which copies the slot (`FUN_004474b0`)
  into the 4-entry recently used list `pBase+0x9E470` (count `+0x9E468`),
  saved as `mCloseFriendPawn`. An entry with the same key is replaced;
  when the list is full a pawn whose mWithTime is below the last entry's is
  not filed. Then the slot is stripped (all 12 equip entries emptied, death
  status) and its alive flag cleared.
- The stripped block stays in the save's `mCmc[slot]` with `mCmcBeFlag`
  false (`mCmcIsDead` stays false). Capturing it would store a naked pawn:
  the in-party check must stay.
- The `mCloseFriendPawn` entry equals the living pawn except HP 0, the
  status and the online counters. A dead main pawn is not stripped
  (gear kept, HP 0, and it kept the Death encounter count it gained).

Fix: pre-call detour on `FUN_0043e770` (sig `55 8B EC 83 E4 F0 81 EC 04 02
00 00 53 56 8B 75 08`, 6 stolen bytes) marks a clone key leaving slot 2/3
(`store_left_party`). The next capture writes each marked key's block from
`mCloseFriendPawn` (`rp_find_block_by_key`) unless that key is back in the
party (captured from its slot), logs a key not found in the list, and
clears the marks. The rebuild sets mHp = mHpMaxWhite = mHpMax and mStamina
= mStaminaBase + mStaminaLv, since a block stored after dying has 0 HP.
Verified offline against the post-Death save: 12000019's file equals its
`mCloseFriendPawn` block, full gear.

