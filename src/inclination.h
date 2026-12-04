#ifndef REALPAWNS_INCLINATION_H
#define REALPAWNS_INCLINATION_H

#include <stdint.h>

/* inclination: the nine inclination elixirs (items 1520..1528) and the
 * Neutralizing Elixir (1529) can be used from the main pawn's and the
 * support pawns' inventories, and act on the pawn that carries them. */

#define INCLINATION_ITEM_FIRST 1520
#define INCLINATION_ITEM_LAST  1529

/* Returns 1 when the effect patch is in place.  The menu gate that lets
 * Use through is pawnuse.c's. */
int inclination_install(void);

/* Menu can-use answer (FUN_00460cb0 codes) for an elixir in the bag of
 * party slot `owner` (1..3). */
int inclination_usable(uint8_t *item, int owner);

#endif
