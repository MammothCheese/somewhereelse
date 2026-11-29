/* What the game knows about each generated song, beyond its notes: for playing along and for building songs on the
 * player's phrase. Written by tools/music/midi2song.py from the composer's per-bar record. */
#ifndef SONGMETA_H
#define SONGMETA_H
#include <stdint.h>

typedef struct {
    uint32_t tick;              /* where the bar starts */
    uint16_t mask;              /* the chord's pitch classes, bit 0 = C */
    uint8_t key;                /* the song's key (pitch class of the tonic) */
    uint8_t scale;              /* 0 minor, 1 major, 2 dorian, 3 harmonic minor, 4 lydian */
    uint8_t root;               /* the chord's root (pitch class) */
    uint8_t lead;               /* 1 when the lead plays in this bar */
    uint8_t lift;               /* 1 on the first bar of a chorus or a drop (where the road can land) */
} bar_t;

typedef struct {
    uint8_t lead_trk;           /* the lead's track (muted for a sing-along, replaced by the phrase) */
    uint8_t lo, hi;             /* the lead's range (MIDI notes) */
    uint16_t nbars;             /* 0 = no record: nothing to play along with */
    const bar_t *bars;
    uint8_t keys_trk;           /* a copy of the lead's instrument for the player's keys (0: none, play on the lead) */
} song_meta_t;

extern const song_meta_t SONG_META[];

#endif
