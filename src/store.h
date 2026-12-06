#ifndef REALPAWNS_STORE_H
#define REALPAWNS_STORE_H

#include <stdint.h>
#include "pawnxml.h"

/* store: one file per clone, <dll_dir>realpawns\<KEY>.xml, KEY = 1200nnnn.
 *
 * A clone is made when a hired pawn is given a Wakestone: it gets its own
 * key, so the pawn it was made from stays as it is.  The file is the
 * clone's cSAVE_DATA_CMC block from the last save that had it hired,
 * preceded by a header line naming its origin (the key it was cloned
 * from: 0x10LLIIII for an official rift pawn, whose template it is rebuilt
 * from; anything else, such as a story pawn's 0x2..., is rebuilt from its
 * block alone):
 *
 *     <!-- realpawns clone of 10B302C4 -->
 *
 * The files are cached in memory; store_rescan() resyncs the cache with
 * the folder (new, changed and deleted files) and runs before every rift
 * list is built.  realpawns\next_id.txt holds the next clone number;
 * numbers are never reused. */

struct rp_clone {
    uint32_t       key;       /* 0x1200nnnn */
    uint32_t       origin;    /* key it was made from (any value) */
    struct rp_pawn pawn;
};

/* Create the folder if needed, read the counter and load every clone. */
void store_init(const char *dll_dir);

/* Resync the cache with the folder. */
void store_rescan(void);

/* Cached clone `key`, or NULL.  Valid until the next rescan or capture. */
const struct rp_clone *store_get(uint32_t key);

/* Origin of clone `key`, from its file or from a Wakestone not saved yet.
 * Returns 0 when unknown (file deleted?), else 1 and *origin. */
int store_origin(uint32_t key, uint32_t *origin);

/* Keys of the clones saved at `level`, newest first.  Returns the count. */
int store_by_level(int level, uint32_t *keys, int max);

/* Allocate a clone key for the hired pawn keyed `origin` (made a clone
 * with a Wakestone) and remember the origin until its first capture.
 * Returns 0 when the numbers are used up or the counter can't be
 * written. */
uint32_t store_new_clone(uint32_t origin);


/* Keys of the clones made from key `origin`.  Returns the count. */
int store_clones_of(uint32_t origin, uint32_t *keys, int max);

int store_count(void);

/* A Wakestone was used from the main pawn's bag: the next capture writes a
 * copy of the main pawn as a new clone (the main pawn stays as it is). */
void store_request_main_copy(void);
int store_main_copy_pending(void);

/* Clone `key` left the party (dismissed, or returned to the rift after
 * dying): the next capture writes it from the save's recently used pawns,
 * which hold its state from the moment it left. */
void store_left_party(uint32_t key);

/* Save-write hook entry: `sav` is the raw DDDA.sav buffer (32-byte header
 * + zlib).  Writes the file of each hired clone (other hired pawns are
 * skipped), of each clone that left the party since the last save, and a
 * requested main pawn copy.  Returns the number of files
 * written. */
int store_capture_save(const void *sav, int len);

#endif
