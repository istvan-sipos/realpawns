#ifndef REALPAWNS_PAWNUSE_H
#define REALPAWNS_PAWNUSE_H

/* pawnuse: Use is enabled for items in the main pawn's and the support
 * pawns' inventories and acts on that pawn: curatives, cures and buffs on
 * the pawn, specialty arrows readied by the pawn (if it holds a bow).
 * Arisen-only quest / DLC items stay greyed out.  With `elixirs` set the
 * inclination elixirs are answered by inclination.c (its effect patch
 * must be in place); otherwise they stay greyed out too.  With `wakestone`
 * set (persist on) a Wakestone in a support pawn's bag makes that pawn a
 * clone, kept from the next save on; in the main pawn's bag it saves a copy
 * of the main pawn as a new clone at the next save. */

/* Returns 1 when the menu gate patch (and with `wakestone`, its effect
 * hook) is in place. */
int pawnuse_install(int elixirs, int wakestone);

#endif
