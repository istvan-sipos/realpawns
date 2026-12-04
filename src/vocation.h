#ifndef REALPAWNS_VOCATION_H
#define REALPAWNS_VOCATION_H

/* vocation: support pawns change vocation at the game's vocation screen.
 * The right (main pawn) tab steps through every present pawn with
 * Ins / PgUp (LB / RB): main pawn, then support pawns in slot order. */

/* Returns 1 when every patch is in place. */
int vocation_install(void);

#endif
