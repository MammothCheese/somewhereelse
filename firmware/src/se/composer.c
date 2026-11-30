/* The radio composer on the FM-1: the five stations of tools/music/radio.py, ported rule for rule. Each call writes
 * one new song (about 2 to 4 minutes) into RAM: the engine's events, sorted, and the per-bar record the game plays
 * along with (key, scale, chord, where the lead plays). A new seed every song: the radio never repeats.
 *
 * Integers only. Times are in ticks (480 a beat), as in the converted MIDI. */
#include <stdint.h>

#define CM_PPQ 480
#define CM_MAXEV 8000u
#define CM_MAXBAR 112u
static ev_t cm_ev[CM_MAXEV] ENG_POOL;
static uint32_t cm_nev;
static uint32_t cm_cap = CM_MAXEV;              /* (how far a song may fill cm_ev: FOUR TRACK keeps its tape at the end) */
static bar_t cm_bars[CM_MAXBAR];
static uint32_t cm_nbar;
static song_def_t cm_song;
static song_meta_t cm_meta;
static uint32_t cm_x = 1;                       /* the song's random numbers */

static uint32_t cm_rand(void) { cm_x ^= cm_x << 13; cm_x ^= cm_x >> 17; cm_x ^= cm_x << 5; return cm_x; }
static uint32_t cm_rnd(uint32_t n) { return (cm_rand() >> 8) % n; }

/* ---------------------------------------------------------------------------------------- harmony */
enum { QM, Qm, Q7, Qm7, Qmaj7, Qm9, Qmaj9, Q9, Q13, Qadd9, Qm11, Qmaj9s11, Qsus2, Qsus4, Q7sus4 };
static const int8_t CM_Q[15][7] = {{0, 4, 7, -1}, {0, 3, 7, -1}, {0, 4, 7, 10, -1}, {0, 3, 7, 10, -1}, {0, 4, 7, 11, -1},
                                   {0, 3, 7, 10, 14, -1}, {0, 4, 7, 11, 14, -1}, {0, 4, 7, 10, 14, -1}, {0, 4, 10, 14, 21, -1},
                                   {0, 4, 7, 14, -1}, {0, 3, 7, 10, 14, 17, -1}, {0, 4, 7, 11, 14, 18, -1},
                                   {0, 2, 7, -1}, {0, 5, 7, -1}, {0, 5, 7, 10, -1}};
typedef struct { int8_t off, q, bs; } ch_t;   /* bs: the bass note's offset + 1 (0: the chord's root) */
/* The mood: 0 the stations as they've been; 1 bittersweet - major sevenths, suspended chords, descending basslines,
 * melodies left unresolved at the ends of phrases (and, in the engine, slightly imperfect tuning) */
static uint32_t cm_mood;
#ifndef OBS_LEAD
#define OBS_LEAD "soft_lead"                    /* OBSERVATORY's lead (a plain held tone: was the glass, too like PARALLAX's vibes), its level */
#define OBS_LV 64
#endif
#ifndef PAR_LEAD
#define PAR_LEAD "vibes"                        /* PARALLAX's lead, and its level */
#define PAR_LV 127
#endif
static const char *cm_lead_try;                 /* (the bench: another instrument on the lead, to compare) */

static uint32_t q_len(uint32_t q) { uint32_t n = 0; while (n < 7u && CM_Q[q][n] >= 0) n++; return n; }
static int32_t pc12(int32_t v) { return ((v % 12) + 12) % 12; }
static int32_t ch_bass(uint32_t key, ch_t ch) { return pc12((int32_t)key + (ch.bs ? ch.bs - 1 : ch.off)); }   /* the bass note's pitch class */
static uint32_t chord_pcs(uint32_t key, ch_t ch, int32_t *out)   /* -> count; out[0] is the root */
{
    uint32_t i, n = q_len((uint32_t)ch.q);
    for (i = 0; i < n; i++) out[i] = pc12((int32_t)key + ch.off + CM_Q[(uint32_t)ch.q][i]);
    return n;
}
static uint16_t chord_mask(uint32_t key, ch_t ch)
{
    int32_t p[6];
    uint32_t i, n = chord_pcs(key, ch, p), m = 0;
    for (i = 0; i < n; i++) m |= 1u << p[i];
    return (uint16_t)m;
}
static void isort(int32_t *a, uint32_t n)
{
    uint32_t i, j;
    for (i = 1; i < n; i++) { int32_t v = a[i]; j = i; while (j > 0 && a[j - 1] > v) { a[j] = a[j - 1]; j--; } a[j] = v; }
}
static int32_t iabs(int32_t v) { return v < 0 ? -v : v; }
static int32_t fdiv_cm(int32_t a, int32_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }   /* floor */

/* close voicing near `center`: the inversion that moves least from the previous chord (as radio.py's voice()) */
static uint32_t cm_voice(uint32_t key, ch_t ch, const int32_t *prev, uint32_t nprev, int32_t center, uint32_t nmax, int32_t *out)
{
    int32_t base[6], best[6], cand[6], cost = 1 << 30;
    uint32_t len = q_len((uint32_t)ch.q), i, L, s0;
    int32_t shift;
    const int8_t *iv = CM_Q[(uint32_t)ch.q];
    uint32_t from = len > nmax ? 1u : 0u;
    L = len > nmax ? nmax : len;
    for (i = 0; i < L; i++) base[i] = pc12((int32_t)key + ch.off + iv[from + i] - center + 6) + center - 6;
    isort(base, L);
    for (i = 0; i < L; i++) best[i] = base[i];
    for (shift = -(int32_t)L; shift <= (int32_t)L; shift++) {
        int32_t c = 0, mx = -999, mn = 999, sum = 0;
        s0 = (uint32_t)(((shift % (int32_t)L) + (int32_t)L) % (int32_t)L);
        for (i = 0; i < L; i++) cand[i] = i + s0 < L ? base[i + s0] : base[i + s0 - L] + 12;
        isort(cand, L);
        if (fdiv_cm(shift, (int32_t)L) < 0) for (i = 0; i < L; i++) cand[i] -= 12;
        for (i = 0; i < L; i++) { sum += cand[i]; if (cand[i] > mx) mx = cand[i]; if (cand[i] < mn) mn = cand[i]; }
        if (nprev) {
            int32_t sp[6];
            uint32_t m = L < nprev ? L : nprev;
            for (i = 0; i < nprev; i++) sp[i] = prev[i];
            isort(sp, nprev);
            for (i = 0; i < m; i++) c += iabs(cand[i] - sp[i]);
            c += iabs((int32_t)L - (int32_t)nprev) * 3;
        } else c = iabs(sum - center * (int32_t)L) / (int32_t)L;
        if (mx > center + 14 || mn < center - 12) c += 50;
        if (c < cost) { cost = c; for (i = 0; i < L; i++) best[i] = cand[i]; }
    }
    for (i = 0; i < L; i++) out[i] = best[i];
    return L;
}

/* ----------------------------------------------------------------------------------------- output */
static void cm_put(uint32_t t, uint32_t type, uint32_t trk, uint32_t a, uint32_t b)
{
    if (cm_nev >= cm_cap) return;
    cm_ev[cm_nev].tick = t; cm_ev[cm_nev].type = (uint8_t)type; cm_ev[cm_nev].trk = (uint8_t)trk;
    cm_ev[cm_nev].a = (uint8_t)a; cm_ev[cm_nev].b = (uint8_t)b;
    cm_nev++;
}
static uint8_t cm_hum_t[8], cm_hum_v[8];        /* per track: humanising, in ticks and velocity */
static void cm_note(uint32_t trk, int32_t t0, int32_t dur, int32_t p, int32_t vel)
{
    int32_t t1;
    if (cm_hum_t[trk]) t0 += (int32_t)cm_rnd(2u * cm_hum_t[trk] + 1u) - cm_hum_t[trk];
    if (cm_hum_v[trk]) vel += (int32_t)cm_rnd(2u * cm_hum_v[trk] + 1u) - cm_hum_v[trk];
    if (t0 < 0) t0 = 0;
    if (vel < 1) vel = 1;
    if (vel > 127) vel = 127;
    if (p < 0 || p > 127) return;
    if (cm_nev + 2u > cm_cap) return;           /* (full: a note whole or not at all, never one left hanging) */
    t1 = t0 + dur - 1;
    if (t1 < t0 + 1) t1 = t0 + 1;
    cm_put((uint32_t)t0, 0, trk, (uint32_t)p, (uint32_t)vel);
    cm_put((uint32_t)t1, 1, trk, (uint32_t)p, 0);
}
static void cm_cc(uint32_t trk, int32_t t, uint32_t num, uint32_t val) { cm_put((uint32_t)t, 2, trk, num, val); }
static void cm_bend(uint32_t trk, int32_t t, int32_t val)
{
    int32_t v = val + 8192;
    if (v < 0) v = 0;
    if (v > 16383) v = 16383;
    cm_put((uint32_t)t, 3, trk, (uint32_t)(v & 127), (uint32_t)(v >> 7));
}
static const uint8_t CM_VEL[4] = {118, 98, 55, 38};   /* X x o g */
/* The drummer's own touch, over each station's patterns: a groove of its own for every song (cm_dvar: bit 0 a soft
 * kick pushing into the next bar, bit 1 ghost notes on the snare, bit 2 the last hat opened), and a one-beat fill on
 * the last bar of every section that leads into another (cm_dfill, set by each station; cm_dfs the fill's shape) */
static uint32_t cm_dvar, cm_dfill, cm_dfs;
static void cm_pattern(uint32_t trk, int32_t b, const char *pat, uint32_t vel_pct, int32_t dur, int32_t note)
{
    static const char *const FILLS[4] = {"oxxX", "x.xX", "..xX", "xxxX"};
    char pb[33];
    uint32_t i, n = 0, hat = trk == 0 && (note == 42 || note == 44), snare = trk == 0 && note >= 38 && note <= 40;
    while (pat[n] && n < 32u) { pb[n] = pat[n]; n++; }
    pb[n] = 0;
    if (n == 16u && trk == 0) {
        int back = pb[4] != '.' || pb[12] != '.';
        if (note == 36 && (cm_dvar & 1u) && !cm_dfill && pb[13] == '.' && pb[14] == '.' && pb[15] == '.') pb[14] = 'o';
        if (snare && (cm_dvar & 2u) && back && note != 39) { if (pb[7] == '.') pb[7] = 'g'; if (pb[15] == '.' && !cm_dfill) pb[15] = 'g'; }
        if (snare && cm_dfill) for (i = 0; i < 4u; i++) pb[12u + i] = FILLS[cm_dfs & 3u][i];
        if (hat && cm_dfill) for (i = 12; i < 16u; i++) pb[i] = '.';   /* (the hats give way to the fill) */
    }
    for (i = 0; pb[i]; i++) {
        int v = pb[i] == 'X' ? 0 : pb[i] == 'x' ? 1 : pb[i] == 'o' ? 2 : pb[i] == 'g' ? 3 : -1;
        int32_t nt = note;
        if (hat && note == 42 && (cm_dvar & 4u) && n == 16u && i == 14u && !cm_dfill) nt = 46;
        if (v >= 0) cm_note(trk, b + (int32_t)i * 120, dur, nt, (int32_t)(CM_VEL[v] * vel_pct / 100u));
    }
}
static uint32_t cm_lift;                       /* set while writing the first bar of a chorus or drop */
static void cm_bar_meta(int32_t b, uint32_t key, uint32_t scale, ch_t ch, uint32_t lead)
{
    if (cm_nbar >= CM_MAXBAR) return;
    cm_bars[cm_nbar].tick = (uint32_t)b; cm_bars[cm_nbar].key = (uint8_t)key; cm_bars[cm_nbar].scale = (uint8_t)scale;
    cm_bars[cm_nbar].root = (uint8_t)pc12((int32_t)key + ch.off); cm_bars[cm_nbar].mask = chord_mask(key, ch);
    cm_bars[cm_nbar].lead = (uint8_t)lead;
    cm_bars[cm_nbar].lift = (uint8_t)cm_lift;
    cm_nbar++;
}
static uint32_t ev_key(const ev_t *e)           /* by tick; at one tick: off, cc, bend, on */
{
    static const uint8_t ORD[4] = {3, 0, 1, 2};
    return e->tick << 2 | ORD[e->type & 3u];
}
static void cm_sort(void)                       /* heapsort: no extra memory */
{
    uint32_t n = cm_nev, i, start, end;
    if (n < 2u) return;
    for (start = n / 2u; start-- > 0;) {
        uint32_t r = start;
        while (2u * r + 1u < n) {
            uint32_t c = 2u * r + 1u;
            if (c + 1u < n && ev_key(&cm_ev[c]) < ev_key(&cm_ev[c + 1u])) c++;
            if (ev_key(&cm_ev[r]) >= ev_key(&cm_ev[c])) break;
            { ev_t t = cm_ev[r]; cm_ev[r] = cm_ev[c]; cm_ev[c] = t; }
            r = c;
        }
    }
    for (end = n - 1u; end > 0; end--) {
        uint32_t r = 0;
        { ev_t t = cm_ev[0]; cm_ev[0] = cm_ev[end]; cm_ev[end] = t; }
        while (2u * r + 1u < end) {
            uint32_t c = 2u * r + 1u;
            if (c + 1u < end && ev_key(&cm_ev[c]) < ev_key(&cm_ev[c + 1u])) c++;
            if (ev_key(&cm_ev[r]) >= ev_key(&cm_ev[c])) break;
            { ev_t t = cm_ev[r]; cm_ev[r] = cm_ev[c]; cm_ev[c] = t; }
            r = c;
        }
    }
    (void)i;
}

/* ------------------------------------------------------------------------------------------ melody */
typedef struct { uint8_t on, len; } rh_t;       /* in 16ths */
static const rh_t RH_POP[5][8] = {{{0, 6}, {6, 2}, {8, 4}, {12, 4}, {16, 6}, {22, 2}, {24, 8}},
                                  {{0, 4}, {4, 4}, {8, 6}, {14, 2}, {16, 4}, {20, 4}, {24, 8}},
                                  {{2, 2}, {4, 2}, {6, 6}, {12, 2}, {14, 2}, {16, 8}, {24, 4}, {28, 4}},
                                  {{0, 8}, {8, 4}, {12, 4}, {16, 12}, {28, 4}},
                                  {{0, 2}, {2, 2}, {4, 4}, {8, 2}, {10, 6}, {16, 4}, {20, 4}, {24, 8}}};
static const uint8_t RH_POP_N[5] = {7, 7, 8, 5, 8};
static const rh_t RH_SPARSE[4][3] = {{{0, 12}, {12, 4}, {16, 16}}, {{0, 8}, {8, 8}, {16, 16}}, {{4, 12}, {16, 8}, {24, 8}}, {{0, 16}, {16, 12}}};
static const uint8_t RH_SPARSE_N[4] = {3, 3, 3, 2};
static const int8_t CM_SCALE[5][7] = {{0, 2, 3, 5, 7, 8, 10}, {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 9, 10},
                                      {0, 2, 3, 5, 7, 8, 11}, {0, 2, 4, 6, 7, 9, 11}};
enum { SC_MINOR, SC_MAJOR, SC_DORIAN, SC_HARMONIC, SC_LYDIAN };
/* The journey's harmony (a story run): track 1..8 each takes its key (from a home key, drawn when the run starts),
 * its mode and its progression from here; the station still decides the instruments and the groove. Track 8 comes
 * home. (cm_arc 0: a station as it is.) */
typedef struct { int8_t koff; uint8_t sc, sparse; ch_t pr[4]; } arc_t;
static const arc_t ARC[8] = {   /* plain chords, familiar shapes: home and its brighter neighbour, the relative minor, then home */
    {0, SC_MAJOR, 1, {{0, QM}, {5, QM}, {0, QM}, {7, QM}}},                       /* 1 departure: I IV I V - the V left hanging */
    {0, SC_MAJOR, 0, {{0, QM}, {7, QM}, {9, Qm}, {5, QM}}},                       /* 2 anticipation: I V vi IV */
    {7, SC_MAJOR, 0, {{0, QM}, {5, QM}, {7, QM}, {5, QM}}},                       /* 3 freedom: I IV V IV, a key brighter */
    {7, SC_MAJOR, 0, {{0, QM}, {2, QM}, {5, QM}, {0, QM}}},                       /* 4 exhilaration: I II IV I - the major II, a lift */
    {9, SC_MINOR, 0, {{0, Qm}, {10, QM}, {8, QM}, {10, QM}}},                     /* 5 excess: i VII VI VII, the relative minor */
    {9, SC_MINOR, 0, {{0, Qm}, {8, QM}, {3, QM}, {7, QM}}},                       /* 6 dislocation: i VI III V, left unresolved */
    {9, SC_MINOR, 1, {{0, Qm, 1}, {8, QM, 1}, {0, Qm, 1}, {10, QM, 1}}},          /* 7 introspection: i VI i VII over the low note, sparse */
    {0, SC_MAJOR, 0, {{0, QM}, {5, QM}, {5, Qm}, {0, QM}}},                       /* 8 somewhere else: I IV iv I - home */
};
static uint32_t cm_arc, cm_home;
static int cm_has(const char *s, const char *w)   /* (no C library on the device: a word in a name) */
{
    uint32_t i;
    for (; *s; s++) { for (i = 0; w[i] && s[i] == w[i]; i++) {} if (!w[i]) return 1; }
    return 0;
}
static const ch_t *arc_take(const ch_t *prog, uint32_t *key, uint32_t *sc)
{
    const arc_t *A;
    if (!cm_arc) return prog;
    A = &ARC[(cm_arc - 1u) % 8u];
    *key = (cm_home + (uint32_t)A->koff) % 12u; *sc = A->sc;
    return A->pr;
}
typedef struct {
    uint8_t p[40]; int32_t np, idx;
    const rh_t *A, *B; uint32_t nA, nB;
    int8_t cA[8], cB[8];
} mel_t;
static mel_t mel;
static void mel_init(uint32_t key, uint32_t scale, int32_t lo, int32_t hi, int sparse)
{
    static const int8_t CA[8] = {-2, -1, -1, 1, 1, 2, 3, -3}, CB[6] = {-2, -1, 1, 2, 2, -1};
    int32_t p, j;
    uint32_t i, k;
    if (cm_arc && ARC[(cm_arc - 1u) % 8u].sparse) sparse = 1;   /* (the journey's quiet tracks: room between the phrases) */
    mel.np = 0;
    for (p = lo; p <= hi; p++)
        for (j = 0; j < 7; j++) if (pc12(p - (int32_t)key) == CM_SCALE[scale][j]) { if (mel.np < 40) mel.p[mel.np++] = (uint8_t)p; break; }
    if (sparse) { k = cm_rnd(4); mel.A = RH_SPARSE[k]; mel.nA = RH_SPARSE_N[k]; k = cm_rnd(4); mel.B = RH_SPARSE[k]; mel.nB = RH_SPARSE_N[k]; }
    else { k = cm_rnd(5); mel.A = RH_POP[k]; mel.nA = RH_POP_N[k]; k = cm_rnd(5); mel.B = RH_POP[k]; mel.nB = RH_POP_N[k]; }
    for (i = 0; i < mel.nA; i++) mel.cA[i] = CA[cm_rnd(8)];
    for (i = 0; i < mel.nB; i++) mel.cB[i] = CB[cm_rnd(6)];
    mel.idx = mel.np / 2;
}
typedef struct { uint8_t on, len, p; } mnote_t;
/* the notes of 2-bar unit k of an 8-bar phrase (A, A', B, A cadence); chords: the bar's and the next's */
static uint32_t mel_unit(uint32_t k, uint32_t key, ch_t c0, ch_t c1, int end_phrase, mnote_t *out)
{
    static const int8_t DM[4] = {-2, 0, 0, 2};
    const rh_t *rh = (k % 4u == 2u) ? mel.B : mel.A;
    const int8_t *ct = (k % 4u == 2u) ? mel.cB : mel.cA;
    uint32_t n = (k % 4u == 2u) ? mel.nB : mel.nA, j;
    if (k % 4u == 0u) mel.idx = mel.np / 2 + DM[cm_rnd(4)];
    for (j = 0; j < n; j++) {
        int32_t p, pcs[6], last = j + 1u == n;
        uint32_t npc;
        if (j) mel.idx += ct[j];
        if (k % 4u == 1u && last) mel.idx += cm_rnd(2) ? 1 : -1;
        if (mel.idx < 0) mel.idx = 0;
        if (mel.idx > mel.np - 1) mel.idx = mel.np - 1;
        p = mel.p[mel.idx];
        npc = chord_pcs(key, rh[j].on >= 16 ? c1 : c0, pcs);
        if ((rh[j].on & 3u) == 0 || last) {      /* strong beat: the nearest chord tone */
            int32_t bi = -1, bd = 999, q;
            uint32_t want = (last && end_phrase && k % 4u == 3u && !cm_mood) ? 1u : npc, w, w0 = (last && end_phrase && k % 4u == 3u && cm_mood) ? 1u : 0u;
            for (q = 0; q < mel.np; q++) {
                for (w = w0; w < want; w++) if (pc12(mel.p[q]) == pcs[w]) break;
                if (w < want && iabs(mel.p[q] - p) < bd) { bd = iabs(mel.p[q] - p); bi = q; }
            }
            if (bi >= 0) { p = mel.p[bi]; mel.idx = bi; }
        }
        if (mel.idx < 2 || mel.idx > mel.np - 3) mel.idx += mel.idx < 2 ? 2 : -2;
        out[j].on = rh[j].on; out[j].len = rh[j].len; out[j].p = (uint8_t)p;
    }
    return n;
}

/* ---------------------------------------------------------------------------------------- stations */
typedef struct { uint8_t sec, len; uint16_t parts; } plan_t;
enum { P_PAD = 1, P_ARP = 2, P_LITE = 4, P_DRUMS = 8, P_BASS = 16, P_LEAD = 32, P_HI = 64, P_FILL = 128, P_TOMS = 256,
       P_KICK = 512, P_COMP = 1024, P_SWEEP = 2048, P_HATS = 4096, P_DIP = 8192, P_BELL = 16384, P_ROLLS = 32768 };
enum { S_INTRO, S_VERSE, S_CHORUS, S_BREAK, S_OUTRO, S_BUILD, S_DROP };
#define P_FP P_ARP                              /* americana: fingerpicking */
#define P_STEEL P_LEAD
#define P_RG P_PAD                              /* surf: rhythm guitar */
#define P_OG P_HI                               /* surf: organ */
#define P_RIDE P_FILL

typedef struct { const char *preset; uint8_t vol, pan, rev, cho, dly, ht, hv; } trk_t;
typedef struct {
    const char *style; uint32_t spt, spb;
    uint32_t ntr; trk_t tr[6]; uint32_t lead, lo, hi;
    const plan_t *plan; uint32_t nplan;
} station_t;

static const plan_t PL_SYNTH[] = {{S_INTRO, 4, P_PAD | P_ARP | P_LITE}, {S_VERSE, 8, P_PAD | P_ARP | P_DRUMS | P_BASS | P_LEAD},
                                  {S_CHORUS, 8, P_PAD | P_ARP | P_DRUMS | P_BASS | P_LEAD | P_HI | P_FILL | P_TOMS}, {S_BREAK, 4, P_PAD | P_LEAD},
                                  {S_CHORUS, 8, P_PAD | P_ARP | P_DRUMS | P_BASS | P_LEAD | P_HI | P_FILL | P_TOMS}, {S_OUTRO, 4, P_PAD | P_ARP | P_LITE}};
static const plan_t PL_HOUSE[] = {{S_INTRO, 8, P_KICK | P_COMP | P_SWEEP}, {S_BUILD, 8, P_DRUMS | P_BASS | P_COMP},
                                  {S_DROP, 8, P_DRUMS | P_BASS | P_COMP | P_PAD | P_LEAD | P_HATS}, {S_BREAK, 4, P_PAD | P_COMP | P_DIP},
                                  {S_DROP, 8, P_DRUMS | P_BASS | P_COMP | P_PAD | P_LEAD | P_HATS}, {S_OUTRO, 4, P_KICK | P_COMP}};
static const plan_t PL_TRAP[] = {{S_INTRO, 4, P_PAD | P_BELL}, {S_VERSE, 8, P_PAD | P_BELL | P_DRUMS | P_BASS},
                                 {S_CHORUS, 8, P_PAD | P_BELL | P_DRUMS | P_BASS | P_ROLLS}, {S_VERSE, 8, P_PAD | P_BELL | P_DRUMS | P_BASS},
                                 {S_CHORUS, 8, P_PAD | P_BELL | P_DRUMS | P_BASS | P_ROLLS}, {S_OUTRO, 2, P_PAD | P_BELL}};
static const plan_t PL_AMER[] = {{S_INTRO, 4, P_FP}, {S_VERSE, 8, P_FP | P_BASS | P_DRUMS}, {S_CHORUS, 8, P_FP | P_BASS | P_DRUMS | P_STEEL | P_PAD},
                                 {S_VERSE, 8, P_FP | P_BASS | P_DRUMS}, {S_CHORUS, 8, P_FP | P_BASS | P_DRUMS | P_STEEL | P_PAD}, {S_OUTRO, 2, P_FP}};
static const plan_t PL_SURF[] = {{S_INTRO, 4, P_RG | P_DRUMS | P_BASS}, {S_VERSE, 8, P_RG | P_DRUMS | P_BASS | P_LEAD},
                                 {S_CHORUS, 8, P_RG | P_DRUMS | P_BASS | P_LEAD | P_OG | P_RIDE}, {S_VERSE, 8, P_RG | P_DRUMS | P_BASS | P_LEAD},
                                 {S_CHORUS, 8, P_RG | P_DRUMS | P_BASS | P_LEAD | P_OG | P_RIDE}, {S_OUTRO, 2, P_RG}};

static const plan_t PL_NIGHT[] = {{S_VERSE, 16, P_LEAD}};
/* the new stations' plans: bedroom pop, trip-hop, minimal wave, Berlin school */
static const plan_t PL_DREAM[] = {{S_INTRO, 4, P_COMP | P_BASS}, {S_VERSE, 8, P_COMP | P_DRUMS | P_BASS | P_LEAD},
                                  {S_CHORUS, 8, P_PAD | P_COMP | P_DRUMS | P_BASS | P_LEAD | P_HATS}, {S_BREAK, 4, P_COMP | P_LEAD},
                                  {S_CHORUS, 8, P_PAD | P_COMP | P_DRUMS | P_BASS | P_LEAD | P_HATS}, {S_OUTRO, 4, P_COMP | P_LEAD}};   /* (lo-fi: the piano leads; the rest stays under it) */
static const plan_t PL_LOW[] = {{S_INTRO, 4, P_COMP | P_BASS}, {S_VERSE, 8, P_COMP | P_DRUMS | P_BASS},
                                {S_CHORUS, 8, P_COMP | P_DRUMS | P_BASS | P_LEAD | P_PAD}, {S_BREAK, 4, P_COMP | P_LEAD},
                                {S_CHORUS, 8, P_COMP | P_DRUMS | P_BASS | P_LEAD | P_PAD}, {S_OUTRO, 4, P_COMP}};
static const plan_t PL_FREQ[] = {{S_INTRO, 4, P_DRUMS | P_BASS}, {S_VERSE, 8, P_DRUMS | P_BASS | P_LEAD},
                                 {S_CHORUS, 8, P_DRUMS | P_BASS | P_LEAD | P_ARP | P_PAD}, {S_BREAK, 4, P_BASS | P_ARP},
                                 {S_CHORUS, 8, P_DRUMS | P_BASS | P_LEAD | P_ARP | P_PAD}, {S_OUTRO, 4, P_DRUMS | P_BASS}};
static const plan_t PL_OBS[] = {{S_INTRO, 8, P_ARP | P_PAD}, {S_BUILD, 8, P_ARP | P_PAD | P_BASS | P_COMP | P_LEAD},
                                {S_VERSE, 16, P_ARP | P_PAD | P_BASS | P_COMP | P_LEAD}, {S_BREAK, 8, P_PAD | P_COMP | P_LEAD},   /* (the lead from the build on, and over the break) */
                                {S_VERSE, 16, P_ARP | P_PAD | P_BASS | P_COMP | P_LEAD}, {S_OUTRO, 8, P_ARP | P_PAD}};
static const plan_t PL_LOUNGE[] = {{S_VERSE, 16, P_LEAD}};
/* (candidates) DUB: P_PAD the guitar's chop, P_DIP the dub-out (echo throws, things dropping away) */
static const plan_t PL_DUB[] = {{S_INTRO, 4, P_DRUMS | P_BASS | P_COMP}, {S_VERSE, 8, P_DRUMS | P_BASS | P_COMP | P_PAD | P_LEAD},
                                {S_BREAK, 8, P_DRUMS | P_BASS | P_DIP}, {S_VERSE, 8, P_DRUMS | P_BASS | P_COMP | P_PAD | P_LEAD},
                                {S_OUTRO, 4, P_BASS | P_COMP | P_DIP}};
/* MOTORIK: one beat all the way; the layers come and go */
static const plan_t PL_MOTO[] = {{S_INTRO, 4, P_DRUMS}, {S_VERSE, 8, P_DRUMS | P_BASS}, {S_VERSE, 8, P_DRUMS | P_BASS | P_PAD | P_COMP},
                                 {S_CHORUS, 16, P_DRUMS | P_BASS | P_PAD | P_COMP | P_LEAD}, {S_BREAK, 4, P_BASS | P_PAD},
                                 {S_CHORUS, 16, P_DRUMS | P_BASS | P_PAD | P_COMP | P_LEAD | P_HATS}, {S_OUTRO, 8, P_DRUMS | P_BASS | P_COMP}};
/* MINIMALISM: P_ARP the first marimba, P_COMP the second (phasing against it), P_PAD the organ, P_BASS the low piano */
static const plan_t PL_MINI[] = {{S_INTRO, 8, P_ARP}, {S_VERSE, 8, P_ARP | P_COMP}, {S_VERSE, 16, P_ARP | P_COMP | P_PAD | P_BASS},
                                 {S_CHORUS, 16, P_ARP | P_COMP | P_PAD | P_BASS | P_LEAD}, {S_OUTRO, 8, P_ARP | P_PAD}};
/* DESERT BLUES: P_COMP the drone guitar, P_ARP the hand drum, P_DRUMS claps and shaker */
static const plan_t PL_DES[] = {{S_INTRO, 4, P_COMP}, {S_VERSE, 8, P_COMP | P_BASS | P_DRUMS | P_ARP},
                                {S_CHORUS, 8, P_COMP | P_BASS | P_DRUMS | P_ARP | P_LEAD}, {S_BREAK, 4, P_COMP | P_ARP | P_LEAD},
                                {S_CHORUS, 8, P_COMP | P_BASS | P_DRUMS | P_ARP | P_LEAD}, {S_OUTRO, 4, P_COMP | P_ARP}};
static const plan_t PL_ITALO[] = {{S_INTRO, 4, P_PAD | P_ARP | P_KICK}, {S_VERSE, 8, P_PAD | P_ARP | P_DRUMS | P_BASS},
                                  {S_CHORUS, 8, P_PAD | P_ARP | P_DRUMS | P_BASS | P_LEAD | P_HI | P_HATS}, {S_BREAK, 4, P_PAD | P_LEAD},
                                  {S_CHORUS, 8, P_PAD | P_ARP | P_DRUMS | P_BASS | P_LEAD | P_HI | P_HATS}, {S_OUTRO, 4, P_PAD | P_ARP | P_KICK}};
static const station_t STATIONS[17] = {
    {"synthwave", 3345067u, 24500u, 6, {{"linn", 104, 64, 35, 0, 0, 0, 0}, {"simmons", 92, 64, 80, 0, 0, 0, 0}, {"saw_bass", 96, 64, 0, 0, 0, 0, 0},
        {"saw_pad", 72, 64, 75, 60, 0, 0, 0}, {"arp_pluck", 54, 82, 35, 0, 70, 0, 0}, {"fat_saw_lead", 78, 58, 60, 55, 60, 0, 0}}, 5, 64, 84, PL_SYNTH, 6},
    {"frenchhouse", 2913445u, 21339u, 5, {{"909", 112, 64, 15, 0, 0, 0, 0}, {"house_bass", 98, 64, 0, 0, 0, 0, 0}, {"rhodes", 88, 56, 30, 0, 0, 0, 0},
        {"string_pad", 58, 70, 50, 50, 0, 0, 0}, {"brass", 111, 40, 40, 0, 60, 0, 0}}, 4, 67, 86, PL_HOUSE, 6},   /* (the brass up: the lead) */
    {"trap", 2580480u, 18900u, 4, {{"kit808", 106, 64, 15, 0, 0, 0, 0}, {"808", 100, 64, 0, 0, 0, 0, 0}, {"deep_lead", 109, 64, 40, 0, 40, 0, 0},   /* (the lead deep: a bass lead, two octaves under the old bell) */
        {"air", 48, 72, 90, 60, 0, 0, 0}}, 2, 55, 74, PL_TRAP, 6},
    {"americana", 4300800u, 31500u, 5, {{"brush", 80, 64, 50, 0, 0, 0, 0}, {"country_bass", 96, 64, 0, 0, 0, 0, 0}, {"fingerpick", 100, 46, 55, 0, 0, 5, 6},
        {"steel_swell", 63, 84, 90, 0, 50, 0, 0}, {"air", 40, 64, 90, 40, 0, 0, 0}}, 3, 66, 82, PL_AMER, 6},
    {"surf", 2315815u, 16962u, 5, {{"surfkit", 104, 64, 40, 0, 0, 0, 0}, {"pick_bass", 98, 64, 0, 0, 0, 0, 0}, {"surf_rhythm", 82, 30, 90, 0, 0, 0, 0},
        {"surf_gtr", 67, 72, 100, 0, 30, 0, 0}, {"farfisa", 56, 96, 60, 0, 0, 0, 0}}, 3, 59, 79, PL_SURF, 6},
    /* not a radio station: the slow ambient piece for nights (radio.py's ambient), the musical memory's "at night" */
    {"ambient", 6021120u, 44100u, 5, {{"warm_pad", 80, 64, 110, 80, 0, 0, 0}, {"air", 55, 80, 120, 90, 0, 0, 0}, {"drone", 70, 64, 60, 0, 0, 0, 0},
        {"glass", 58, 44, 110, 0, 90, 0, 0}, {"dream_lead", 50, 70, 120, 0, 60, 0, 0}}, 3, 64, 88, PL_NIGHT, 1},
    /* not a radio station either: the diner's quiet Rhodes chords, late */
    {"ambient", 4753497u, 34816u, 3, {{"rhodes", 84, 56, 70, 40, 0, 4, 6}, {"soft_bass", 76, 64, 20, 0, 0, 0, 0},
        {"air", 30, 70, 90, 50, 0, 0, 0}}, 0, 58, 84, PL_LOUNGE, 1},
    /* italo disco: 118 BPM, the octave bass in sixteenths, four on the floor, arpeggios and a square lead */
    {"italo", 3061562u, 22424u, 5, {{"linn", 104, 64, 30, 0, 0, 0, 0}, {"saw_bass", 96, 64, 0, 0, 0, 0, 0}, {"saw_pad", 66, 64, 70, 60, 0, 0, 0},
        {"arp_pluck", 56, 84, 40, 0, 60, 0, 0}, {"square_lead", 88, 52, 60, 50, 60, 0, 0}}, 4, 65, 86, PL_ITALO, 6},
    /* ambient: the night piece's instruments as a station, longer: pads, a drone, glass, now and then a far lead */
    {"ambient", 6021120u, 44100u, 5, {{"warm_pad", 80, 64, 110, 80, 0, 0, 0}, {"air", 55, 80, 120, 90, 0, 0, 0}, {"drone", 70, 64, 60, 0, 0, 0, 0},
        {"glass", 64, 44, 110, 0, 90, 0, 0}, {"dream_lead", 70, 70, 120, 0, 60, 0, 0}}, 3, 64, 88, PL_NIGHT, 1},
    /* DAYDREAM (lo-fi, without the crackle), 92 BPM: a soft, lazy drum machine, a round bass, low mellow Rhodes chords, a faint pad in the
     * choruses, and the piano carrying the tune */
    {"bedroom", 3926835u, 28761u, 6, {{"linn", 64, 64, 40, 0, 0, 4, 8}, {"soft_bass", 84, 64, 10, 0, 0, 0, 0}, {"rhodes_still", 46, 54, 80, 30, 20, 4, 6},
        {"warm_pad", 20, 70, 120, 30, 0, 0, 0}, {"glass", 0, 88, 100, 20, 80, 0, 0}, {"piano_fm", 62, 62, 70, 0, 30, 3, 6}}, 5, 55, 76, PL_DREAM, 6},
    /* LOWLIGHT (trip-hop), 86 BPM: dusty breakbeats, deep bass, dark Rhodes, sparse vibes */
    {"lofi", 4200718u, 30767u, 5, {{"dusty", 110, 64, 30, 0, 0, 5, 10}, {"dub_bass", 104, 64, 0, 0, 0, 0, 0}, {"rhodes", 84, 54, 80, 40, 30, 3, 6},
        {"air", 40, 72, 100, 60, 0, 0, 0}, {"vibes", 76, 76, 90, 0, 70, 0, 0}}, 4, 62, 82, PL_LOW, 6},
    /* FREQUENCY (minimal wave), 118 BPM: a primitive drum machine, a repetitive bass, a plain pad, a two-note ostinato, a cold lead */
    {"darkwave", 3061562u, 22424u, 5, {{"cr78", 100, 64, 30, 0, 0, 0, 0}, {"post_bass", 98, 64, 10, 0, 0, 0, 0}, {"saw_pad", 46, 64, 60, 50, 0, 0, 0},
        {"cold_lead", 88, 58, 70, 40, 50, 0, 0}, {"square_lead", 44, 84, 50, 0, 60, 0, 0}}, 3, 62, 82, PL_FREQ, 6},
    /* OBSERVATORY (Berlin school), 112 BPM: interlocking sequencers, a pulsing bass, cosmic strings, long melodies over slow harmony */
    {"berlin", 3225600u, 23625u, 5, {{"arp_pluck", 62, 40, 60, 0, 90, 0, 0}, {"marimba", 56, 92, 70, 0, 80, 0, 0}, {"saw_bass", 84, 64, 10, 0, 20, 0, 0},
        {"string_pad", 60, 64, 120, 80, 0, 0, 0}, {OBS_LEAD, OBS_LV, 62, 80, 20, 60, 0, 0}}, 4, 62, 86, PL_OBS, 6},   /* (the lead up front) */
    /* (candidate) DUB, 75 BPM: the one drop, a deep bass, the organ's bubble, a guitar chop into the echo, a melodica */
    {"dub", 4816896u, 35280u, 5, {{"dubkit", 100, 64, 40, 0, 20, 3, 6}, {"dub_bass", 108, 64, 0, 0, 0, 0, 0},
        {"skank_organ", 66, 44, 50, 0, 20, 0, 0}, {"clean_gtr", 70, 86, 60, 0, 90, 0, 0}, {"melodica", 88, 60, 70, 0, 70, 0, 0}}, 4, 62, 81, PL_DUB, 5},
    /* (candidate) MOTORIK, 132 BPM: the straight beat, one bass note in eighths, a held chord, a chugging guitar, a plain lead */
    {"motorik", 2736873u, 20045u, 5, {{"studio", 104, 64, 30, 0, 0, 2, 4}, {"post_bass", 100, 64, 0, 0, 0, 0, 0},
        {"saw_pad", 60, 64, 80, 60, 0, 0, 0}, {"clean_gtr", 72, 40, 40, 30, 30, 0, 0}, {"cold_lead", 90, 70, 70, 30, 60, 0, 0}}, 4, 64, 84, PL_MOTO, 7},
    /* (candidate) MINIMALISM, 120 BPM, no drums: two marimbas on one figure, the second slipping a step at a time; organ, low piano, vibes */
    {"minimal", 3010560u, 22050u, 5, {{"marimba", 124, 34, 70, 0, 0, 0, 0}, {"marimba", 120, 94, 70, 0, 0, 0, 0},
        {"soft_organ", 66, 64, 90, 40, 0, 0, 0}, {"piano", 110, 64, 60, 0, 0, 0, 0}, {PAR_LEAD, PAR_LV, 64, 90, 0, 30, 0, 0}}, 4, 67, 88, PL_MINI, 5},
    /* (candidate) DESERT BLUES, 100 BPM: a drone guitar riff, a second guitar answering it, one-note bass, a hand drum, claps */
    {"desert", 3612672u, 26460u, 5, {{"roomkit", 84, 64, 40, 0, 0, 4, 8}, {"pick_bass", 96, 64, 0, 0, 0, 0, 0},
        {"desert_gtr", 84, 38, 50, 0, 40, 3, 8}, {"skin", 90, 84, 40, 0, 0, 4, 10}, {"desert_gtr", 92, 80, 70, 0, 60, 0, 0}}, 4, 64, 84, PL_DES, 6},
};
#define NCM 17u                                  /* composer pieces: the five stations, the night piece, the lounge, italo disco, ambient */
#define CM_NIGHT 5u
#define CM_LOUNGE 6u
static const char *cm_tracks[7];               /* (the last: the keys' copy of the lead) */

#define B4 (4 * CM_PPQ)
#define BT(x16) ((int32_t)(x16) * 120)          /* 16ths -> ticks */

static const ch_t PR_SYNTH[5][4] = {{{0, Qm}, {8, QM}, {3, QM}, {10, QM}}, {{0, Qm}, {8, QM}, {5, Qm}, {7, Qm}},
                                    {{0, Qm}, {5, Qm}, {8, QM}, {7, QM}}, {{8, QM}, {10, QM}, {0, Qm}, {0, Qm}},
                                    {{0, Qm}, {10, QM}, {8, QM}, {10, QM}}};
static const ch_t PR_HOUSE[4][4] = {{{2, Qm9}, {7, Q13}}, {{0, Qmaj7}, {9, Qm9}}, {{9, Qm7}, {2, Q9}}, {{0, Qm7}, {8, Qmaj7}, {10, QM}, {7, Qm7}}};
static const uint8_t PR_HOUSE_N[4] = {2, 2, 2, 4};
static const ch_t PR_TRAP[4][4] = {{{0, Qm}, {8, QM}, {5, Qm}, {7, QM}}, {{0, Qm}, {3, QM}, {8, QM}, {7, QM}},
                                   {{0, Qm}, {0, Qm}, {8, QM}, {10, QM}}, {{0, Qm}, {5, Qm}, {3, QM}, {7, Q7}}};
static const ch_t PR_AMER[4][4] = {{{0, QM}, {9, Qm}, {5, Qadd9}, {7, QM}}, {{0, QM}, {5, QM}, {0, QM}, {7, QM}},
                                   {{0, QM}, {7, QM}, {9, Qm}, {5, QM}}, {{9, Qm}, {5, QM}, {0, QM}, {7, QM}}};
static const ch_t PR_SURF[3][4] = {{{0, Qm}, {0, Qm}, {5, Qm}, {7, Q7}}, {{8, QM}, {7, Q7}, {0, Qm}, {0, Qm}}, {{0, Qm}, {10, QM}, {8, QM}, {7, Q7}}};

/* {root offset, quality, bass offset + 1}: e.g. Cmaj7 - G/B - Am7 - Fmaj7/G, the bass walking down */
static const ch_t MD_SYNTH[3][4] = {{{3, Qmaj7}, {10, QM, 3}, {0, Qm7}, {8, Qmaj7, 11}},     /* (minor key: I = +3) Imaj7 V/7 vi7 IVmaj7/V */
                                    {{3, Qmaj7}, {8, Qmaj7}, {8, Qm7}, {3, Qsus2}},          /* Imaj7 IVmaj7 iv7 Isus2: the bittersweet turn */
                                    {{0, Qm7}, {8, Qmaj7}, {3, Qmaj7}, {10, Q7sus4}}};       /* vi7 IVmaj7 Imaj7 V7sus4 */
static const ch_t MD_HOUSE[3][4] = {{{0, Qmaj9}, {4, Qm7, 12}, {9, Qm9}, {5, Qmaj7, 8}},     /* (major) Imaj9 iii7/7 vi9 IVmaj7/5 */
                                    {{5, Qmaj9}, {5, Qm9}, {0, Qmaj7}, {7, Q7sus4}},
                                    {{9, Qm9}, {7, Qsus4}, {5, Qmaj7}, {0, Qmaj7, 5}}};
static const ch_t MD_TRAP[3][4] = {{{0, Qm7}, {0, Qm7, 11}, {8, Qmaj7}, {7, Q7sus4}},        /* (minor, kept dark) i7 i7/b7 VImaj7 V7sus4 */
                                   {{0, Qm7}, {8, Qmaj7}, {5, Qm7}, {10, Qsus2}},
                                   {{8, Qmaj7}, {7, Qsus4}, {0, Qm7}, {3, Qmaj7, 11}}};
static const ch_t MD_AMER[3][4] = {{{0, Qmaj7}, {7, QM, 12}, {9, Qm7}, {5, Qmaj7, 8}},       /* (major) Imaj7 V/7 vi7 IVmaj7/5 */
                                   {{5, Qmaj7}, {5, Qm}, {0, Qadd9}, {7, Qsus4}},
                                   {{0, Qsus2}, {9, Qm7}, {5, Qmaj7}, {7, Q7sus4}}};
static const ch_t MD_SURF[3][4] = {{{0, Qm7}, {10, QM}, {8, Qmaj7}, {7, Q7sus4}},            /* (minor) */
                                   {{8, Qmaj7}, {7, Qsus4}, {0, Qm7}, {0, Qm7, 11}},
                                   {{0, Qm7}, {0, Qm7, 11}, {8, Qmaj7}, {7, Q7sus4}}};
static const ch_t MD_NIGHT[3][4] = {{{0, Qmaj9}, {4, Qm7, 12}, {9, Qm9}, {5, Qmaj9s11, 8}},
                                    {{5, Qmaj9}, {5, Qm9}, {0, Qmaj9}, {7, Q7sus4}},
                                    {{9, Qm11}, {7, Qsus2, 6}, {5, Qmaj9}, {0, Qsus2, 8}}};
static const ch_t MD_LOUNGE[4] = {{0, Qmaj7}, {4, Qm7, 12}, {9, Qm9}, {5, Qmaj7, 8}};

static int32_t vprev[6];
static uint32_t nvprev;

static void lead_unit(uint32_t trk, int32_t b, uint32_t i, uint32_t n, uint32_t key, const ch_t *prog, uint32_t plen,
                      int end_phrase, int32_t hi_add, int surf, uint32_t vel, uint32_t pct)
{
    mnote_t u[8];
    uint32_t k, m = mel_unit(i / 2u, key, prog[i % plen], prog[(i + 1u) % plen], end_phrase, u);
    (void)n;
    for (k = 0; k < m; k++) {
        int32_t p = u[k].p + ((hi_add && u[k].p < 72) ? 12 : 0), d = BT(u[k].len);
        if (!surf) cm_note(trk, b + BT(u[k].on), d * (int32_t)pct / 100, p, (int32_t)vel);
        else if (u[k].len >= 6 && u[k].on + u[k].len >= 32) cm_note(trk, b + BT(u[k].on), d - 48, p, 104);
        else { uint32_t r; for (r = 0; r < u[k].len; r++) cm_note(trk, b + BT(u[k].on + r), 106, p, r % 2u ? 82 : 96); }
    }
}

static void song_synthwave(void)
{
    static const uint8_t KEYS[5] = {9, 4, 2, 7, 0};
    uint32_t key = KEYS[cm_rnd(5)], s, i, b0 = 0, toms;
    const ch_t *prog = PR_SYNTH[cm_rnd(5)];
    if (cm_mood) prog = MD_SYNTH[key % 3u];
    uint32_t sc = SC_MINOR;
    prog = arc_take(prog, &key, &sc);
    toms = cm_rnd(100) < 60u;
    mel_init(key, sc, 64, 84, 0);
    nvprev = 0;
    static const uint8_t SEQ[] = {0, 1, 2, 3, 1, 2, 4, 5};   /* (the sections, the middle again: about two minutes at 55 mph) */
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_SYNTH[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            cm_lift = i == 0 && (pl->sec == S_CHORUS || pl->sec == S_DROP);
            int32_t b = (int32_t)b0 * B4, vc[6], tones[5], root, k;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[i % 4u];
            root = ch_bass(key, ch) + 24 + (ch_bass(key, ch) < 4 ? 12 : 0);
            nv = cm_voice(key, ch, vprev, nvprev, 62, 3, vc);
            for (k = 0; k < (int32_t)nv; k++) vprev[k] = vc[k];
            nvprev = nv;
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if (P & P_PAD) for (k = 0; k < (int32_t)nv; k++) cm_note(3, b, B4, vc[k], 70);
            if (P & P_ARP) {
                for (k = 0; k < (int32_t)nv; k++) tones[k] = vc[k];
                isort(tones, nv); tones[nv] = tones[0] + 12;
                for (k = 0; k < 16; k++) cm_note(4, b + k * 120, 96, tones[k % (int32_t)(nv + 1u)] + 12, k % 4 == 0 ? 70 : 52);
            }
            if (P & P_LITE) { cm_note(0, b, 120, 36, 100); cm_note(0, b + 2 * CM_PPQ, 120, 36, 100); }
            if (P & P_FILL) cm_dfill = 0;       /* (its own tom fill) */
            if (P & P_DRUMS) {
                cm_pattern(0, b, "X...x...X...x...", 100, 72, 36);
                cm_pattern(0, b, "....X.......X...", 100, 72, 38);
                if (!((P & P_TOMS) && toms)) cm_pattern(0, b, "x.o.x.o.x.o.x.o.", 100, 48, 42);
                else {
                    cm_pattern(1, b, cm_rnd(2) ? "..x.x...x.x..x.x" : "..x...x.x...x.xx", 100, 72, 45);
                    cm_pattern(0, b, "..o...o...o...o.", 100, 48, 42);
                }
                if ((P & P_FILL) && i + 1u == pl->len) {
                    static const uint8_t F[8] = {50, 50, 48, 48, 47, 47, 45, 45};
                    for (k = 0; k < 8; k++) cm_note(1, b + 2 * CM_PPQ + k * 120, 96, F[k], 92 + k * 3);
                }
                if (i == 0 && (P & P_HI)) cm_note(0, b, CM_PPQ, 49, 100);
            }
            if (P & P_BASS) for (k = 0; k < 8; k++) cm_note(2, b + k * 240, 202, root + (k % 2 ? 12 : 0), k % 2 ? 88 : 104);
            if ((P & P_LEAD) && i % 2u == 0) lead_unit(5, b, i, pl->len, key, prog, 4, i + 2u >= pl->len, (P & P_HI) != 0, 0, 100, 95);
        }
    }
}

static void song_frenchhouse(void)
{
    static const uint8_t KEYS[5] = {5, 0, 7, 2, 9};
    static const uint8_t STAB[2][6] = {{0, 3, 6, 10, 13, 255}, {0, 3, 6, 9, 12, 14}};   /* in 16ths */
    static const int8_t BASS[8] = {0, 12, 0, 12, 0, 12, 10, 12};
    uint32_t key = KEYS[cm_rnd(5)], pi = cm_rnd(4), s, i, b0 = 0, plen = PR_HOUSE_N[pi], scale;
    const ch_t *prog = PR_HOUSE[pi];
    if (cm_mood) { prog = MD_HOUSE[key % 3u]; plen = 4; }
    const uint8_t *stab;
    (void)cm_rnd(2);                            /* (radio.py picks an organ riff here; the French house station has none) */
    stab = STAB[cm_rnd(2)];
    scale = (prog[0].off == 0 && prog[0].q == Qm7) ? SC_MINOR : SC_MAJOR;
    if (cm_mood) scale = SC_MAJOR;
    if (cm_arc) { prog = arc_take(prog, &key, &scale); plen = 4; }
    nvprev = 0;
    static const uint8_t SEQ[] = {0, 1, 2, 3, 1, 2, 4, 5};   /* (the sections, the middle again: about two minutes at 55 mph) */
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_HOUSE[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            cm_lift = i == 0 && (pl->sec == S_CHORUS || pl->sec == S_DROP);
            int32_t b = (int32_t)b0 * B4, vc[6], r, k, q;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[i % plen];
            cm_bar_meta(b, key, scale, ch, (P & P_LEAD) != 0);
            r = ch_bass(key, ch) + 36 - (ch_bass(key, ch) > 6 ? 12 : 0);
            nv = cm_voice(key, ch, vprev, nvprev, 60, 4, vc);
            for (k = 0; k < (int32_t)nv; k++) vprev[k] = vc[k];
            nvprev = nv;
            if (P & P_SWEEP) for (q = 0; q < 16; q++) cm_cc(2, b + q * 120, 74, (uint32_t)(36 + ((int32_t)i * 16 + q) * 80 / ((int32_t)pl->len * 16)));
            else if (P & P_DIP) for (q = 0; q < 16; q++) cm_cc(2, b + q * 120, 74, (uint32_t)(70 + 57 * ((int32_t)i * 16 + q) / ((int32_t)pl->len * 16)));
            else if (i == 0) cm_cc(2, b, 74, 127);
            if (P & P_COMP)
                for (q = 0; q < 6 && stab[q] != 255; q++)
                    for (k = 0; k < (int32_t)nv; k++) cm_note(2, b + BT(stab[q]), 144, vc[k], stab[q] % 4 == 0 ? 104 : 86);
            if (pl->sec == S_BUILD) cm_dfill = 0;   /* (its own snare roll) */
            if (P & (P_KICK | P_DRUMS)) cm_pattern(0, b, "X...X...X...X...", 100, 72, 36);
            if (P & P_DRUMS) { cm_pattern(0, b, "....x.......x...", 100, 72, 39); cm_pattern(0, b, "..x...x...x...x.", 85, 72, 46); }
            if (P & P_HATS) cm_pattern(0, b, "xoxoxoxoxoxoxoxo", 70, 38, 42);
            if (i + 1u == pl->len && pl->sec == S_BUILD) for (k = 0; k < 16; k++) cm_note(0, b + k * 120, 48, 38, 50 + k * 4);
            if (i == 0 && pl->sec == S_DROP) cm_note(0, b, CM_PPQ, 49, 100);
            if (P & P_BASS) for (k = 0; k < 8; k++) cm_note(1, b + k * 240, 202, r + BASS[k], k % 2 ? 94 : 106);
            if (P & P_PAD) for (k = 0; k < (int32_t)nv; k++) cm_note(3, b, B4, vc[k] + 12, 66);
            if ((P & P_LEAD) && i % 2u == 1) for (k = 1; k < (int32_t)nv; k++) cm_note(4, b + BT(14), 192, vc[k] + 12, 110);
        }
    }
}

static void glide_bass(int32_t b, int32_t r, int32_t nr)
{
    int32_t iv = nr - r, k;
    cm_note(1, b, 720, r, 110); cm_note(1, b + 840, 240, r, 96); cm_note(1, b + 1200, 624, r, 104);
    if (iv > 6) iv -= 12;
    if (iv < -6) iv += 12;
    if (iv) {
        int32_t v1 = iv * 8191 / 12, t0 = b + 1728, t1 = b + 1896;
        for (k = 0; k <= 8; k++) cm_bend(1, t0 + (t1 - t0) * k / 8, v1 * k / 8);
        cm_bend(1, b + B4 - 5, 0);
    }
}
static void song_trap(void)
{
    static const uint8_t KEYS[5] = {0, 1, 5, 7, 10};
    static const char *const KICKS[3] = {"X......x..x.....", "X.....x...x..x..", "X..x......x....."};
    static const int8_t CELLS[3][8] = {{2, 1, 0, 1, 2, -1, 3, 1}, {3, 1, 0, 1, 3, -1, 2, 1}, {0, 1, 2, 1, 3, 2, -1, 1}};
    uint32_t key = KEYS[cm_rnd(5)], s, i, b0 = 0;
    const ch_t *prog = PR_TRAP[cm_rnd(4)];
    if (cm_mood) prog = MD_TRAP[key % 3u];
    uint32_t sc = SC_MINOR;
    prog = arc_take(prog, &key, &sc);
    const char *kick = KICKS[cm_rnd(3)];
    const int8_t *cells[2];
    cells[0] = CELLS[cm_rnd(3)]; cells[1] = CELLS[cm_rnd(3)];
    nvprev = 0;
    static const uint8_t SEQ[] = {0, 1, 2, 3, 4, 1, 2, 3, 4, 5};   /* (the sections, the middle again: about two minutes at 55 mph) */
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_TRAP[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            cm_lift = i == 0 && (pl->sec == S_CHORUS || pl->sec == S_DROP);
            int32_t b = (int32_t)b0 * B4, vc[6], t[5], r, nr, k;
            uint32_t P = pl->parts, nv, ci = (i / 2u) % 4u;
            ch_t ch = prog[ci], nx = prog[((i + 1u) / 2u) % 4u];
            cm_bar_meta(b, key, sc, ch, (P & P_BELL) != 0);
            r = ch_bass(key, ch) + 24 + (ch_bass(key, ch) < 5 ? 12 : 0);
            nr = ch_bass(key, nx) + 24 + (ch_bass(key, nx) < 5 ? 12 : 0);
            nv = cm_voice(key, ch, vprev, nvprev, 62, 3, vc);
            for (k = 0; k < (int32_t)nv; k++) vprev[k] = vc[k];
            nvprev = nv;
            if (P & P_PAD) for (k = 0; k < (int32_t)nv; k++) cm_note(3, b, B4, vc[k], 60);
            if (P & P_BELL) {
                for (k = 0; k < (int32_t)nv; k++) t[k] = vc[k];
                isort(t, nv); t[nv] = t[0] + 12;
                for (k = 0; k < 8; k++) {
                    int32_t ix = cells[i % 2u][k];
                    if (ix >= 0 && ix <= (int32_t)nv) cm_note(2, b + k * 240, 216, t[ix] - 12, k % 2 ? 70 : 88);   /* (deep: an octave under the chords) */
                }
            }
            if (P & P_BASS) glide_bass(b, r, i % 2u ? nr : r);
            if (P & P_DRUMS) {
                uint32_t v = cm_rnd(100);
                cm_pattern(0, b, kick, 100, 72, 36);
                cm_pattern(0, b, "........X.......", 100, 72, 39); cm_pattern(0, b, "........o.......", 100, 72, 38);
                if ((P & P_ROLLS) && v < 35u) cm_pattern(0, b, "x.x.x.x.xoxoxoxo", 100, 24, 42);
                else if ((P & P_ROLLS) && v < 60u) {
                    cm_pattern(0, b, "x.x.x.x.x.x.", 100, 24, 42);
                    for (k = 0; k < 6; k++) cm_note(0, b + 3 * CM_PPQ + k * 80, 19, 42, 64 + k * 7);
                } else cm_pattern(0, b, "x.x.x.x.x.x.x.x.", 100, 24, 42);
                if (i % 4u == 2u) cm_note(0, b + BT(14), 192, 46, 64);
            }
        }
    }
}

static void song_americana(void)
{
    static const uint8_t KEYS[4] = {7, 2, 0, 9};
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0;
    const ch_t *prog = PR_AMER[cm_rnd(4)];
    if (cm_mood) prog = MD_AMER[key % 3u];
    uint32_t sc = SC_MAJOR;
    prog = arc_take(prog, &key, &sc);
    mel_init(key, sc, 66, 82, 1);
    static const uint8_t SEQ[] = {0, 1, 2, 3, 4, 5};   /* (the sections, the middle again: about two minutes at 55 mph) */
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_AMER[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            cm_lift = i == 0 && (pl->sec == S_CHORUS || pl->sec == S_DROP);
            int32_t b = (int32_t)b0 * B4, sh[7], v[6], t[6], k, lo, bass, alt;
            uint32_t P = pl->parts, nv, nt;
            ch_t ch = prog[i % 4u];
            cm_bar_meta(b, key, sc, ch, (P & P_STEEL) != 0);
            lo = 40 + pc12(pc12((int32_t)key + ch.off) - 4);
            nv = cm_voice(key, ch, 0, 0, lo + 14, 4, v);
            sh[0] = lo;
            for (k = 0; k < (int32_t)nv; k++) sh[k + 1] = v[k];
            for (k = 0; k < (int32_t)nv; k++) t[k] = sh[k + 1];
            isort(t, nv);
            nt = nv > 3u ? 3u : nv;
            {   int32_t *tt = t + (nv - nt);         /* the top three */
                int32_t pick[8];
                bass = sh[0]; alt = sh[1];
                pick[0] = bass; pick[1] = tt[nt > 1 ? 1 : 0]; pick[2] = alt; pick[3] = tt[nt - 1]; pick[4] = bass;
                pick[5] = tt[0]; pick[6] = alt; pick[7] = tt[nt - 1];
                for (k = 0; k < 8; k++) cm_note(2, b + k * 240, k % 2 ? 528 : 768, pick[k], k % 2 ? 62 : 84);
                if (P & P_PAD) for (k = 0; k < (int32_t)nt; k++) cm_note(4, b, B4, tt[k] + 12, 50);
            }
            if (P & P_BASS) { cm_note(1, b, 912, sh[0] - 12, 88); cm_note(1, b + 2 * CM_PPQ, 912, sh[0] - 5, 76); }
            if (P & P_DRUMS) { cm_note(0, b, 144, 36, 70); cm_note(0, b + CM_PPQ, 192, 38, 72); cm_note(0, b + 3 * CM_PPQ, 192, 38, 76); }
            if ((P & P_STEEL) && i % 2u == 0) lead_unit(3, b, i, pl->len, key, prog, 4, 1, 0, 0, 88, 95);
        }
    }
}

static void song_surf(void)
{
    static const uint8_t KEYS[4] = {4, 9, 2, 7};
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0;
    const ch_t *prog = PR_SURF[cm_rnd(3)];
    if (cm_mood) prog = MD_SURF[key % 3u];
    uint32_t sc = SC_HARMONIC;
    prog = arc_take(prog, &key, &sc);
    mel_init(key, sc, 59, 79, 0);
    static const uint8_t SEQ[] = {0, 1, 2, 3, 4, 1, 2, 3, 4, 5};   /* (the sections, the middle again: about two minutes at 55 mph) */
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_SURF[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            cm_lift = i == 0 && (pl->sec == S_CHORUS || pl->sec == S_DROP);
            static const int32_t STRUM[3] = {0, 720, 1200};
            int32_t b = (int32_t)b0 * B4, sh[7], v[6], k, j, lo, n;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[i % 4u];
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            lo = 40 + pc12(pc12((int32_t)key + ch.off) - 4);
            nv = cm_voice(key, ch, 0, 0, lo + 14, 2, v);   /* (three strings: the low root and two above - with the drums, bass, organ and lead, inside the ten voices) */
            sh[0] = lo;
            for (k = 0; k < (int32_t)nv; k++) sh[k + 1] = v[k];
            n = (int32_t)nv + 1;
            for (k = 0; k < 3; k++) for (j = 0; j < n; j++)   /* (each strum let go just before the next) */
                cm_note(2, b + STRUM[k] + j * 6, k == 0 ? 660 : k == 1 ? 420 : 640, sh[j], k ? 74 : 88);
            if (P & P_BASS) {
                const int8_t *q = CM_Q[(uint32_t)ch.q];
                int32_t iv[4];
                iv[0] = 0; iv[1] = q[1]; iv[2] = q[2]; iv[3] = q[1];
                for (k = 0; k < 4; k++) cm_note(1, b + k * CM_PPQ, 432, lo - 12 + iv[k], 100);
            }
            if (P & P_DRUMS) {
                cm_pattern(0, b, "X.......x.......", 100, 72, 36); cm_pattern(0, b, "....X.......X...", 100, 72, 38);
                cm_pattern(0, b, "x.o.x.o.x.o.x.o.", 100, 48, (P & P_RIDE) ? 51 : 42);
                cm_pattern(0, b, "..o...o...o...o.", 100, 72, 41);
                if (i == 0 && pl->sec != S_INTRO) cm_note(0, b, CM_PPQ, 49, 104);
            }
            if (P & P_OG) cm_note(4, b, B4 - 40, sh[n - 1] + 12, 76);   /* (the organ: the top note, held) */
            if ((P & P_LEAD) && i % 2u == 0) lead_unit(3, b, i, pl->len, key, prog, 4, 1, 0, 1, 104, 100);
        }
    }
}

static const ch_t PR_NIGHT[3][4] = {{{0, Qmaj9}, {2, Qadd9}, {9, Qm11}, {7, Qmaj9s11}}, {{0, Qmaj9s11}, {7, Qadd9}, {4, Qm11}, {5, Qmaj9}},
                                    {{9, Qm11}, {5, Qmaj9}, {0, Qadd9}, {7, Qadd9}}};
static void song_night_n(uint32_t nbars);
static void song_night(void) { song_night_n(16u); }
static void song_night_n(uint32_t nbars)
{
    static const uint8_t KEYS[4] = {2, 7, 9, 4}, STEP[5] = {2, 3, 4, 5, 6};   /* glass gaps, in half beats */
    uint32_t key = KEYS[cm_rnd(4)], k;
    const ch_t *prog = PR_NIGHT[cm_rnd(3)];
    if (cm_mood) prog = MD_NIGHT[key % 3u];
    uint32_t sc = SC_MAJOR;
    prog = arc_take(prog, &key, &sc);
    int32_t pent[12], np = 0, p;
    for (p = 74; p < 92; p++) { int32_t d = pc12(p - (int32_t)key); if (d == 0 || d == 2 || d == 4 || d == 7 || d == 9 || d == 11) pent[np++] = p; }
    nvprev = 0;
    for (k = 0; k < nbars; k++) {
        int32_t b = (int32_t)k * B4, t, vc[6], i;
        cm_lift = 0;
        ch_t ch = prog[(k / 2u) % 4u];
        cm_bar_meta(b, key, sc, ch, 1);
        if (k % 2u == 0) {
            int32_t r = ch_bass(key, ch) + 36 - (ch_bass(key, ch) > 5 ? 12 : 0);
            uint32_t nv = cm_voice(key, ch, vprev, nvprev, 60, 4, vc);
            for (i = 0; i < (int32_t)nv; i++) vprev[i] = vc[i];
            nvprev = nv;
            cm_note(2, b, 4128, r, 90);
            for (i = 0; i < (int32_t)nv; i++) { cm_note(0, b, 4128, vc[i], 70); if (k >= 4u) cm_note(1, b + CM_PPQ, 3648, vc[i] + 12, 55); }
        }
        t = b + (int32_t)cm_rnd(4) * 240;
        while (t < b + B4) { cm_note(3, t, 960, pent[cm_rnd((uint32_t)np)], 50 + (int32_t)cm_rnd(33)); t += STEP[cm_rnd(5)] * 240; }
        if ((k % 16u == 4u || k % 16u == 7u || k % 16u == 10u || k % 16u == 13u) && cm_rnd(100) < 80u)
            cm_note(4, b + (int32_t)cm_rnd(2) * CM_PPQ, (5 + (int32_t)cm_rnd(3)) * CM_PPQ, pent[cm_rnd((uint32_t)np)] - 12, 78);
    }
}

/* each station's tracks by part, for the mixer: 0 drums, 1 bass, 2 pads, 3 rhythm (arp, keys, guitar), 4 lead */
static const uint8_t CM_ROLE[NCM][6] = {{0, 0, 1, 2, 3, 4}, {0, 1, 3, 2, 4, 9}, {0, 1, 4, 2, 9, 9}, {0, 1, 3, 4, 2, 9},
                                      {0, 1, 3, 4, 2, 9}, {2, 2, 1, 4, 4, 9}, {3, 1, 2, 9, 9, 9},
                                      {0, 1, 2, 3, 4, 9}, {2, 2, 1, 4, 4, 9},
                                      {0, 1, 3, 2, 3, 4},    /* 9 DAYDREAM: drums, bass, the Rhodes, the pad, (glass), the piano - the lead */
                                      {0, 1, 3, 2, 4, 9},    /* 10 LOWLIGHT: drums, bass, the Rhodes, air, the vibes - the lead */
                                      {0, 1, 2, 4, 3, 9},    /* 11 FREQUENCY: drums, bass, the pad, the cold lead, the ostinato */
                                      {3, 3, 1, 2, 4, 9},    /* 12 OBSERVATORY: the two sequencers, bass, strings, the glass - the lead */
                                      {0, 1, 2, 3, 4, 9},    /* 13 DUB: drums, bass, the organ, the guitar chop, the melodica - the lead */
                                      {0, 1, 2, 3, 4, 9},    /* 14 MOTORIK: drums, bass, the chord, the guitar, the lead */
                                      {3, 3, 2, 1, 4, 9},    /* 15 MINIMALISM: the two marimbas, the organ, the piano (bass), the vibes - the lead */
                                      {0, 1, 3, 0, 4, 9}};   /* 16 DESERT BLUES: kit, bass, the drone guitar, the hand drum, the answering guitar - the lead */
/* (every piece has its row: a piece without one read past the table, and its mutes - the lead's too - hit the wrong tracks) */

/* italo disco: minor, the sixteenth-note octave bass, four on the floor */
static void song_italo(void)
{
    static const uint8_t KEYS[5] = {9, 2, 4, 7, 0};
    uint32_t key = KEYS[cm_rnd(5)], s, i, b0 = 0;
    const ch_t *prog = PR_SYNTH[cm_rnd(5)];
    if (cm_mood) prog = MD_SYNTH[(key + 1u) % 3u];
    uint32_t sc = SC_MINOR;
    prog = arc_take(prog, &key, &sc);
    mel_init(key, sc, 65, 86, 0);
    nvprev = 0;
    static const uint8_t SEQ[] = {0, 1, 2, 3, 1, 2, 4, 5};   /* (the sections, the middle again: about two minutes at 55 mph) */
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_ITALO[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], tones[6], k, root;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[i % 4u];
            cm_lift = i == 0 && pl->sec == S_CHORUS;
            root = ch_bass(key, ch) + 28 + (ch_bass(key, ch) < 4 ? 12 : 0);
            nv = cm_voice(key, ch, vprev, nvprev, 62, 3, vc);
            for (k = 0; k < (int32_t)nv; k++) vprev[k] = vc[k];
            nvprev = nv;
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if (P & P_PAD) for (k = 0; k < (int32_t)nv; k++) cm_note(2, b, B4, vc[k], 64);
            if (P & P_ARP) {
                for (k = 0; k < (int32_t)nv; k++) tones[k] = vc[k];
                isort(tones, nv); tones[nv] = tones[0] + 12;
                for (k = 0; k < 16; k++) cm_note(3, b + k * 120, 90, tones[(k * 2 + (k / 4)) % (int32_t)(nv + 1u)] + 12, k % 4 == 0 ? 72 : 54);
            }
            if (pl->sec == S_VERSE) cm_dfill = 0;   /* (its own tom pickup) */
            if (P & (P_KICK | P_DRUMS)) cm_pattern(0, b, "X...X...X...X...", 100, 72, 36);
            if (P & P_DRUMS) {
                cm_pattern(0, b, "....X.......X...", 96, 72, 39);
                cm_pattern(0, b, "..x...x...x...x.", 80, 110, 46);
                if (P & P_HATS) cm_pattern(0, b, "x.o.x.o.x.o.x.o.", 70, 36, 42);
                if (i == 0 && (P & P_HI)) cm_note(0, b, CM_PPQ, 49, 100);
                if (i + 1u == pl->len && pl->sec == S_VERSE) for (k = 0; k < 4; k++) cm_note(0, b + 3 * CM_PPQ + k * 120, 100, 45 + (k & 1), 90);
            }
            if (P & P_BASS) for (k = 0; k < 16; k++) cm_note(1, b + k * 120, 100, root + (k % 2 ? 12 : 0), k % 2 ? 80 : 104);
            if ((P & P_LEAD) && i % 2u == 0) lead_unit(4, b, i, pl->len, key, prog, 4, i + 2u >= pl->len, (P & P_HI) != 0, 0, 100, 92);
        }
    }
}

static void song_lounge(void)
{
    static const uint8_t KEYS[4] = {5, 0, 7, 2};
    static const ch_t PR[4] = {{0, Qmaj7}, {9, Qm7}, {2, Qm9}, {7, Q9}};
    uint32_t key = KEYS[cm_rnd(4)], k;
    nvprev = 0;
    for (k = 0; k < 16u; k++) {
        int32_t b = (int32_t)k * B4, vc[6], i, r;
        ch_t ch = cm_mood ? MD_LOUNGE[k % 4u] : PR[k % 4u];
        uint32_t nv = cm_voice(key, ch, vprev, nvprev, 62, 4, vc);
        cm_lift = 0;
        cm_bar_meta(b, key, SC_MAJOR, ch, 1);
        for (i = 0; i < (int32_t)nv; i++) vprev[i] = vc[i];
        nvprev = nv;
        for (i = 0; i < (int32_t)nv; i++) { cm_note(0, b, 720, vc[i], 70); cm_note(0, b + 1200, 480, vc[i], 56); }
        r = ch_bass(key, ch) + 36 - (ch_bass(key, ch) > 6 ? 12 : 0);
        cm_note(1, b, 860, r, 78); cm_note(1, b + 2 * CM_PPQ, 860, r + 7, 66);
        if (k % 2u == 0) for (i = 0; i < (int32_t)nv; i++) cm_note(2, b, 2 * B4 - 60, vc[i] + 12, 40);
    }
}

/* Compose a new song for station st (0..4, and 7..8 for italo disco and ambient; CM_NIGHT for the night piece,
 * CM_LOUNGE the diner) with this seed; -> the song to play, its record in *meta */

/* ---- the new stations ------------------------------------------------------------------------------------------ */
static void voice_bar(uint32_t key, ch_t ch, int32_t center, uint32_t nmax, int32_t *vc, uint32_t *nv)
{
    uint32_t k;
    *nv = cm_voice(key, ch, vprev, nvprev, center, nmax, vc);
    for (k = 0; k < *nv; k++) vprev[k] = vc[k];
    nvprev = *nv;
}
/* DAYDREAM: bedroom pop. Yearning major sevenths; the bass sings between the chords; the Rhodes pushes off the beat */
static const ch_t PR_DREAM[3][4] = {{{0, Qmaj7}, {4, Qm7}, {9, Qm9}, {5, Qmaj9}}, {{5, Qmaj7}, {7, Qsus4}, {4, Qm7}, {9, Qm7}},
                                    {{0, Qmaj9}, {9, Qm7}, {2, Qm9}, {5, Qmaj7, 8}}};
static void song_dream(void)
{
    static const uint8_t KEYS[4] = {2, 7, 9, 4};
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0;
    const ch_t *prog = PR_DREAM[cm_rnd(3)];
    uint32_t sc = SC_MAJOR;
    static const uint8_t SEQ[] = {0, 1, 2, 3, 1, 2, 4, 5};
    prog = arc_take(prog, &key, &sc);
    mel_init(key, sc, 55, 76, 0);         /* (the piano: a plain, singable line, low and warm) */
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_DREAM[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], k, root, nroot;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[i % 4u], nx = prog[(i + 1u) % 4u];
            cm_lift = i == 0 && pl->sec == S_CHORUS;
            root = ch_bass(key, ch) + 36; if (root > 45) root -= 12;
            nroot = ch_bass(key, nx) + 36; if (nroot > 45) nroot -= 12;
            voice_bar(key, ch, 53, 4, vc, &nv);   /* (the chords low: under the piano's line, never in its way) */
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if ((P & P_PAD) && i % 2u == 0) for (k = 1; k < 3 && k < (int32_t)nv; k++) cm_note(3, b, 2 * B4 - 60, vc[k], 38);   /* (a faint bed, two notes) */
            if (P & P_COMP) for (k = 1; k < (int32_t)nv; k++) {   /* the Rhodes (its upper three): one soft chord a bar, rolled a little, a quieter touch late in it */
                cm_note(2, b + k * 14, 900 - k * 14, vc[k], 58);
                if (i % 2u == 1u) cm_note(2, b + 1200 + k * 10, 420, vc[k], 42);
            }
            if (P & P_DRUMS) {                   /* lazy and quiet: the kick a little late in the bar, a soft snare, brushed hats */
                cm_pattern(0, b, "X.........X.....", 70, 60, 36);
                cm_pattern(0, b, "....X.......X...", 54, 50, 38);
                cm_pattern(0, b, (P & P_HATS) ? "x.x.x.x.x.x.x.x." : "x...x...x...x...", 38, 26, 42);
            }
            if (P & P_BASS) {                    /* round and simple: the root held, a soft step into the next chord */
                cm_note(1, b, 1300, root, 88);
                cm_note(1, b + 1440, 400, nroot + (nroot > root ? -1 : 2), 66);
            }
            if ((P & P_LEAD) && i % 2u == 0) lead_unit(5, b, i, pl->len, key, prog, 4, i + 2u >= pl->len, 0, 0, 100, 96);
        }
    }
}

/* LOWLIGHT: trip-hop. Half-time breaks, dark minor ninths held two bars, a deep bass, the vibes now and then */
static const ch_t PR_LOW[3][4] = {{{0, Qm9}, {8, Qmaj7}, {5, Qm7}, {7, Q7sus4}}, {{0, Qm7}, {3, Qmaj7}, {8, Qmaj7}, {7, Qm7}},
                                  {{0, Qm9}, {10, Q9}, {8, Qmaj7}, {5, Qm9}}};
static void song_low(void)
{
    static const uint8_t KEYS[4] = {9, 4, 2, 7};
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0;
    const ch_t *pr = PR_LOW[cm_rnd(3)];
    uint32_t sc = SC_MINOR;
    pr = arc_take(pr, &key, &sc);
    ch_t prog[8];
    static const uint8_t SEQ[] = {0, 1, 2, 3, 1, 2, 4, 5};
    for (i = 0; i < 8u; i++) prog[i] = pr[i / 2u];   /* (a chord every two bars) */
    mel_init(key, sc, 62, 82, 1);
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_LOW[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], k, root;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[i % 8u];
            cm_lift = i == 0 && pl->sec == S_CHORUS;
            root = ch_bass(key, ch) + 28; if (root > 38) root -= 12;
            voice_bar(key, ch, 60, 4, vc, &nv);
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if ((P & P_COMP) && i % 2u == 0) for (k = 0; k < (int32_t)nv; k++) cm_note(2, b, 2 * B4 - 120, vc[k], 70);
            if ((P & P_COMP) && i % 2u == 1 && cm_rnd(2)) for (k = 1; k < (int32_t)nv; k++) cm_note(2, b + 1680, 240, vc[k], 52);   /* (a push into the next) */
            if (P & P_PAD) for (k = (int32_t)nv - 2; k < (int32_t)nv; k++) cm_note(3, b, B4, vc[k] + 12, 46);
            if (P & P_DRUMS) {
                cm_pattern(0, b, i % 2u ? "X......xX..x...." : "X......xX.x.....", 100, 80, 36);
                cm_pattern(0, b, "....X.......X..o", 96, 80, 38);
                cm_pattern(0, b, "x.xxx.x.x.xxx.x.", 64, 50, 42);
            }
            if (P & P_BASS) { cm_note(1, b, 1320, root, 108); cm_note(1, b + 1440, 420, i % 2u ? root + 7 : root, 90); }
            if ((P & P_LEAD) && i % 4u == 0) lead_unit(4, b, i, pl->len, key, prog, 8, i + 4u >= pl->len, 0, 0, 84, 120);
        }
    }
}

/* FREQUENCY: minimal wave. Two chords, a mode that won't say if it's happy, the bass the same eighths over and over */
static const ch_t PR_FREQ[3][4] = {{{0, Qm}, {5, QM}, {0, Qm}, {10, QM}}, {{0, Qsus2}, {10, QM}, {8, QM}, {10, QM}},
                                   {{0, Qm}, {3, QM}, {5, QM}, {0, Qm}}};
static void song_freq(void)
{
    static const uint8_t KEYS[4] = {4, 9, 2, 7};
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0;
    const ch_t *pr = PR_FREQ[cm_rnd(3)];
    uint32_t sc = SC_DORIAN;
    pr = arc_take(pr, &key, &sc);
    ch_t prog[8];
    static const uint8_t SEQ[] = {0, 1, 2, 3, 1, 2, 4, 5};
    static const int8_t BL[8] = {0, 0, 0, 0, 0, 0, 7, 12};   /* the bassline, every bar */
    for (i = 0; i < 8u; i++) prog[i] = pr[i / 2u];
    mel_init(key, sc, 62, 82, 0);
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_FREQ[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], k, root;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[i % 8u];
            cm_lift = i == 0 && pl->sec == S_CHORUS;
            root = ch_bass(key, ch) + 36; if (root > 45) root -= 12;
            voice_bar(key, ch, 60, 3, vc, &nv);
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if ((P & P_PAD) && i % 2u == 0) for (k = 0; k < (int32_t)nv; k++) cm_note(2, b, 2 * B4 - 60, vc[k], 54);
            if (P & P_ARP) for (k = 0; k < 8; k++) cm_note(4, b + k * 240, 180, k % 2 ? vc[nv - 1u] + 12 : vc[0] + 12, k % 4 == 0 ? 66 : 52);   /* two notes, back and forth */
            if (P & P_DRUMS) {
                cm_pattern(0, b, "X...X...X...X...", 100, 72, 36);
                cm_pattern(0, b, "....X.......X...", 90, 72, 38);
                cm_pattern(0, b, "x.x.x.x.x.x.x.x.", 70, 36, 42);
            }
            if (P & P_BASS) for (k = 0; k < 8; k++) cm_note(1, b + k * 240, 200, root + BL[k], k == 0 ? 108 : 90);
            if ((P & P_LEAD) && i % 2u == 0) lead_unit(3, b, i, pl->len, key, prog, 8, i + 2u >= pl->len, 0, 0, 94, 96);
        }
    }
}

/* OBSERVATORY: Berlin school. Two sequencers interlocking (sixteenths, and threes across the bar), a pulsing bass,
 * strings that change every four bars, a lead that takes its time */
static const ch_t PR_OBS[3][4] = {{{0, Qm9}, {8, Qmaj7}, {3, Qmaj9}, {10, Qadd9}}, {{0, Qm}, {5, Qm7}, {10, Qsus2}, {3, Qmaj7}},
                                  {{0, Qm9}, {10, Qadd9}, {8, Qmaj9}, {7, Qsus4}}};
static void song_obs(void)
{
    static const uint8_t KEYS[4] = {9, 4, 2, 0};
    static const uint8_t SQ[16] = {0, 2, 1, 3, 2, 0, 3, 1, 0, 2, 1, 3, 2, 3, 1, 2};   /* the first sequencer's figure */
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0;
    const ch_t *pr = PR_OBS[cm_rnd(3)];
    uint32_t sc = SC_MINOR;
    pr = arc_take(pr, &key, &sc);
    ch_t prog[16];
    static const uint8_t SEQ[] = {0, 1, 2, 3, 4, 5};
    for (i = 0; i < 16u; i++) prog[i] = pr[i / 4u];   /* (a chord every four bars) */
    mel_init(key, sc, 62, 86, 1);
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_OBS[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], t[6], k, root;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[b0 % 16u];
            cm_lift = i == 0 && pl->sec == S_VERSE;
            root = ch_bass(key, ch) + 36; if (root > 45) root -= 12;
            voice_bar(key, ch, 60, 4, vc, &nv);
            for (k = 0; k < (int32_t)nv; k++) t[k] = vc[k];
            isort(t, nv);
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if ((P & P_PAD) && b0 % 4u == 0) for (k = 0; k < (int32_t)nv; k++) cm_note(3, b, 4 * B4 - 60, vc[k], 60);
            if (P & P_ARP) for (k = 0; k < 16; k++)   /* sequencer one: sixteenths, the accent every four */
                cm_note(0, b + k * 120, 100, t[SQ[k] % nv] + 12, k % 4 == 0 ? 80 : 58 + (int32_t)(k % 3) * 4);
            if (P & P_COMP) for (k = 0; k < 6; k++)   /* sequencer two: every third sixteenth, a figure of its own */
                cm_note(1, b + k * 360, 300, t[(k + b0) % nv] + 24, 60);
            if (P & P_BASS) for (k = 0; k < 8; k++) cm_note(2, b + k * 240, 190, root + (k % 4 == 3 ? 12 : 0), k % 2 ? 78 : 96);
            if ((P & P_LEAD) && i % 2u == 0) lead_unit(4, b, b0, pl->len, key, prog, 16, i + 2u >= pl->len, 0, 0, 104, 130);   /* (louder, plainer) */
        }
    }
}
/* DUB: a minor vamp, a chord every two bars; the drop on three; the dub-out strips it back and throws hits into the echo */
static const ch_t PR_DUB[3][4] = {{{0, Qm}, {5, Qm}, {0, Qm}, {5, Qm}}, {{0, Qm}, {10, QM}, {0, Qm}, {10, QM}}, {{0, Qm7}, {8, QM}, {10, QM}, {0, Qm7}}};
static const int8_t DUB_RIFF[3][8][3] = {   /* {16th, length, semitones from the root}, -99 the end */
    {{0, 3, 0}, {4, 2, 0}, {6, 2, 3}, {8, 3, 7}, {12, 2, 5}, {14, 2, 3}, {-99}},
    {{0, 4, 0}, {6, 2, 10}, {8, 2, 12}, {10, 2, 10}, {12, 4, 7}, {-99}},
    {{2, 2, 0}, {4, 4, 0}, {10, 2, 7}, {12, 2, 5}, {14, 2, 3}, {-99}}};
static void song_dub(void)
{
    static const uint8_t KEYS[4] = {7, 9, 2, 4};
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0, sc = SC_MINOR, ri = cm_rnd(3);
    const ch_t *pr = PR_DUB[cm_rnd(3)];
    ch_t prog[8];
    static const uint8_t SEQ[] = {0, 1, 2, 3, 2, 4};
    pr = arc_take(pr, &key, &sc);
    for (i = 0; i < 8u; i++) prog[i] = pr[i / 2u];
    mel_init(key, sc, 62, 81, 1);
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_DUB[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], k, root;
            uint32_t P = pl->parts, nv, out = (P & P_DIP) && (i % 4u == 3u);   /* (dub-out: every fourth bar, the drums fall away) */
            ch_t ch = prog[i % 8u];
            cm_lift = i == 0 && pl->sec == S_VERSE;
            voice_bar(key, ch, 62, 3, vc, &nv);
            root = ch_bass(key, ch) + 28; if (root > 38) root -= 12;
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if ((P & P_DRUMS) && !out) {         /* the one drop: kick and rim together on three, hats on the off-beats */
                cm_note(0, b + 2 * CM_PPQ, 200, 36, 104); cm_note(0, b + 2 * CM_PPQ, 120, 37, 96);
                cm_pattern(0, b, "..x...x...x...x.", 70, 40, 42);
                if (i % 2u == 1u) cm_note(0, b + BT(14), 160, 46, 60);
                if ((P & P_DIP) && i % 2u == 1u) {   /* the throw: the snare into the echo, then the send shut */
                    cm_cc(0, b + BT(12) - 2, 94, 127); cm_note(0, b + BT(12), 120, 38, 100); cm_cc(0, b + BT(13), 94, 20);
                }
            }
            if (P & P_BASS) {
                const int8_t (*r)[3] = DUB_RIFF[(ri + (i % 8u == 7u)) % 3u];   /* (a turnaround at the end of eight) */
                for (k = 0; r[k][0] != -99; k++) cm_note(1, b + BT(r[k][0]), BT(r[k][1]) - 20, root + r[k][2], k == 0 ? 112 : 96);
            }
            if ((P & P_COMP) && !((P & P_DIP) && i % 2u)) for (k = 0; k < 4; k++) {   /* the organ's bubble: the off-beat eighths, short */
                int32_t j;
                for (j = 0; j < (int32_t)nv; j++) cm_note(2, b + BT(2 + k * 4), 100, vc[j], k % 2 ? 70 : 82);
            }
            if (P & P_PAD) for (k = 0; k < 2; k++) {   /* the guitar's chop on two and four, high, into the echo */
                int32_t j;
                for (j = 0; j < (int32_t)nv; j++) cm_note(3, b + BT(4 + k * 8) + j * 4, 90, vc[j] + 12, 84);
            }
            if ((P & P_LEAD) && i % 4u == 0) lead_unit(4, b, i, pl->len, key, prog, 8, i + 4u >= pl->len, 0, 0, 92, 110);
            if ((P & P_DIP) && i % 4u == 1u) {   /* a melodica note left hanging in the echo */
                cm_cc(4, b - 2, 94, 127); cm_note(4, b + CM_PPQ, 360, mel.p[mel.np / 2 + (int32_t)cm_rnd(4)], 90); cm_cc(4, b + 2 * CM_PPQ, 94, 70);
            }
        }
    }
}

/* MOTORIK: two chords, eight bars each; nothing changes but what's playing */
static const ch_t PR_MOTO[3][2] = {{{0, QM}, {10, QM}}, {{0, Qm}, {8, QM}}, {{0, Qsus2}, {5, QM}}};
static void song_motorik(void)
{
    static const uint8_t KEYS[4] = {4, 9, 2, 7};
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0, sc;
    uint32_t pi = cm_rnd(3);
    const ch_t *pr = PR_MOTO[pi];
    ch_t prog[16], arcp[4];
    static const uint8_t SEQ[] = {0, 1, 2, 3, 4, 5, 6};
    sc = pi == 1u ? SC_MINOR : SC_MAJOR;
    if (cm_arc) { const ch_t *a = arc_take(pr, &key, &sc); for (i = 0; i < 4u; i++) arcp[i] = a[i]; for (i = 0; i < 16u; i++) prog[i] = arcp[i / 4u]; }
    else for (i = 0; i < 16u; i++) prog[i] = pr[i / 8u];
    mel_init(key, sc, 64, 84, 1);
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_MOTO[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], k, root, fifth;
            uint32_t P = pl->parts, nv;
            ch_t ch = prog[b0 % 16u];
            cm_lift = i == 0 && pl->sec == S_CHORUS;
            voice_bar(key, ch, 62, 3, vc, &nv);
            root = ch_bass(key, ch) + 36; if (root > 45) root -= 12;
            fifth = root + 7;
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if (P & P_DRUMS) {                   /* the beat: never changes */
                cm_pattern(0, b, "X.....X.X.......", 100, 72, 36);
                cm_pattern(0, b, "....X.......X...", 96, 72, 38);
                cm_pattern(0, b, "x.x.x.x.x.x.x.x.", 72, 40, 42);
                if (P & P_HATS) cm_pattern(0, b, "..o...o...o...o.", 60, 100, 46);
                if (i == 0 && pl->sec == S_CHORUS) cm_note(0, b, CM_PPQ, 49, 96);
            }
            if (P & P_BASS) for (k = 0; k < 8; k++) cm_note(1, b + k * 240, 200, root, k == 0 ? 108 : 92);   /* one note, eighths */
            if ((P & P_PAD) && b0 % 8u == 0) for (k = 0; k < (int32_t)nv; k++) cm_note(2, b, 8 * B4 - 60, vc[k], 58);   /* held through the eight */
            if (P & P_COMP) for (k = 0; k < 8; k++) {   /* the guitar: root and fifth chugging */
                cm_note(3, b + k * 240, 150, root + 24, k % 2 ? 60 : 74);
                cm_note(3, b + k * 240 + 4, 150, fifth + 24, k % 2 ? 56 : 70);
            }
            if ((P & P_LEAD) && i % 2u == 0) lead_unit(4, b, b0, pl->len, key, prog, 16, i + 2u >= pl->len, 0, 0, 96, 100);
        }
    }
}

/* MINIMALISM: a figure of sixteen steps on two marimbas; the second slips one step ahead every four bars and the two
 * drift apart and back into line. Notes fill the figure in one by one. A chord every eight bars. */
static const ch_t PR_MINI[3][4] = {{{0, Qadd9}, {9, Qm7}, {5, Qmaj7}, {7, Qsus4}}, {{0, Qm9}, {8, Qmaj7}, {3, Qmaj7}, {10, Qadd9}},
                                   {{0, Qsus2}, {5, Qadd9}, {9, Qm7}, {5, Qmaj7}}};
static void song_minimal(void)
{
    static const uint8_t KEYS[4] = {2, 7, 0, 9};
    static const uint8_t FIG[2][16] = {{0, 2, 1, 3, 2, 4, 1, 3, 0, 2, 1, 4, 3, 2, 4, 1}, {0, 1, 3, 1, 4, 3, 2, 1, 0, 3, 2, 4, 1, 3, 2, 4}};
    static const uint8_t FILL[16] = {0, 8, 4, 12, 2, 10, 6, 14, 3, 11, 7, 15, 1, 9, 5, 13};   /* the order the steps come in */
    uint32_t key = KEYS[cm_rnd(4)], s, i, b0 = 0, pi = cm_rnd(3), sc = pi == 1u ? SC_MINOR : SC_MAJOR, nfill = 7, ph = 0;
    const ch_t *pr = PR_MINI[pi];
    const uint8_t *fig = FIG[cm_rnd(2)];
    ch_t prog[32];
    static const uint8_t SEQ[] = {0, 1, 2, 3, 4};
    pr = arc_take(pr, &key, &sc);
    for (i = 0; i < 32u; i++) prog[i] = pr[i / 8u];
    mel_init(key, sc, 67, 88, 1);
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_MINI[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, vc[6], t[6], k, root;
            uint32_t P = pl->parts, nv, on = 0;
            ch_t ch = prog[b0 % 32u];
            cm_lift = i == 0 && pl->sec == S_CHORUS;
            voice_bar(key, ch, 66, 4, vc, &nv);
            for (k = 0; k < (int32_t)nv; k++) t[k] = vc[k];
            isort(t, nv); t[nv] = t[0] + 12;
            root = ch_bass(key, ch) + 36; if (root > 45) root -= 12;
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if (b0 % 2u == 0 && nfill < 16u) nfill++;   /* (a note more every two bars) */
            for (k = 0; k < (int32_t)nfill; k++) on |= 1u << FILL[k];
            if (b0 >= 12u && b0 % 4u == 0) ph = (ph + 1u) % 16u;   /* (the second marimba slips a step ahead) */
            for (k = 0; k < 16; k++) {
                uint32_t a = (uint32_t)k, c = ((uint32_t)k + ph) % 16u;
                if ((P & P_ARP) && ((on >> a) & 1u)) cm_note(0, b + k * 120, 110, t[fig[a] % (nv + 1u)] + 12, k % 4 == 0 ? 84 : 66);
                if ((P & P_COMP) && ((on >> c) & 1u)) cm_note(1, b + k * 120 + 2, 110, t[fig[c] % (nv + 1u)] + 12, k % 4 == 0 ? 80 : 62);
            }
            if ((P & P_PAD) && b0 % 4u == 0) for (k = (int32_t)nv > 3 ? 1 : 0; k < (int32_t)nv; k++) cm_note(2, b, 4 * B4 - 60, vc[k] - 12, 56);
            if ((P & P_BASS) && b0 % 2u == 0) cm_note(3, b, 2 * B4 - 60, root, 84);
            if ((P & P_LEAD) && i % 4u == 0) lead_unit(4, b, b0, pl->len, key, prog, 32, i + 4u >= pl->len, 0, 0, 90, 140);   /* (long notes over the patterns) */
        }
    }
}

/* DESERT BLUES: one chord nearly all the way; a guitar riff round and round, a second guitar answering in falling
 * pentatonic phrases, bending into them; a one-note bass, a hand drum, claps */
static const int8_t DES_RIFF[2][16] = {{0, -1, 12, 0, 10, -1, 0, 7, 0, -1, 3, 5, 7, -1, 3, 0}, {0, 0, -1, 7, 0, 10, -1, 12, 0, 0, -1, 7, 5, 3, -1, 0}};
static void song_desert(void)
{
    static const uint8_t KEYS[3] = {4, 9, 2};
    static const int8_t PENT[5] = {0, 3, 5, 7, 10};
    static const ch_t PR[2][4] = {{{0, Qm}, {0, Qm}, {0, Qm}, {5, Qm}}, {{0, Qm}, {0, Qm}, {10, QM}, {0, Qm}}};
    uint32_t key = KEYS[cm_rnd(3)], s, i, b0 = 0, sc = SC_DORIAN;
    const ch_t *pr = PR[cm_rnd(2)];
    const int8_t *riff = DES_RIFF[cm_rnd(2)];
    int32_t pent[14], np = 0, lo, p, idx = 0;
    ch_t prog[8];
    static const uint8_t SEQ[] = {0, 1, 2, 1, 2, 3, 4, 5};
    pr = arc_take(pr, &key, &sc);
    for (i = 0; i < 8u; i++) prog[i] = pr[i / 2u];
    lo = 40 + pc12((int32_t)key - 4);
    for (p = lo + 19; p <= lo + 41 && np < 14; p++) { int32_t d = pc12(p - lo), j; for (j = 0; j < 5; j++) if (d == PENT[j]) pent[np++] = p; }
    mel_init(key, sc, 64, 84, 0);               /* (unused for the tune, kept so the song's random numbers stay in step) */
    nvprev = 0;
    for (s = 0; s < sizeof SEQ; s++) {
        const plan_t *pl = &PL_DES[SEQ[s]];
        for (i = 0; i < pl->len; i++, b0++) {
            cm_dfill = i + 1u == pl->len && s + 1u < sizeof SEQ; cm_dfs = cm_rnd(4);
            int32_t b = (int32_t)b0 * B4, k, r;
            uint32_t P = pl->parts;
            ch_t ch = prog[i % 8u];
            cm_lift = i == 0 && pl->sec == S_CHORUS;
            r = lo + pc12(ch_bass(key, ch) - (int32_t)key);   /* (the riff moves with the chord's root) */
            cm_bar_meta(b, key, sc, ch, (P & P_LEAD) != 0);
            if (P & P_COMP) for (k = 0; k < 16; k++) if (riff[k] >= 0) cm_note(2, b + k * 120, riff[k] ? 150 : 220, r + 12 + riff[k], riff[k] ? 70 : 84);
            if (P & P_BASS) cm_pattern(1, b, "X..x..X...x.x...", 96, 200, r - 12 + 12 * (r - 12 < 28));
            if (P & P_ARP) {                     /* the hand drum: the low skin and the high */
                cm_pattern(3, b, "X..x..X...X..x..", 100, 110, 45 + (int32_t)(key % 3u));
                cm_pattern(3, b, "...o.....o....o.", 100, 80, 52 + (int32_t)(key % 3u));
            }
            if (P & P_DRUMS) {
                cm_pattern(0, b, "....X.......X...", 92, 80, 39);
                if (i % 2u) cm_note(0, b + BT(15), 80, 39, 60);
                cm_pattern(0, b, "xoxoxoxoxoxoxoxo", 70, 40, 70);
                cm_pattern(0, b, "X.........X.....", 70, 80, 36);
            }
            if ((P & P_LEAD) && i % 2u == 1u) {   /* the answer: in the second bar of each two, falling, ending on the root */
                static const uint8_t RON[3][6] = {{0, 2, 4, 6, 10, 12}, {0, 3, 6, 8, 10, 14}, {2, 4, 6, 8, 12, 255}};
                const uint8_t *on = RON[cm_rnd(3)];
                uint32_t n = on[5] == 255 ? 5u : 6u, j;
                idx = np - 2 - (int32_t)cm_rnd(3);
                for (j = 0; j < n; j++) {
                    int32_t t = b + BT(on[j]), len = j + 1u < n ? BT(on[j + 1u] - on[j]) - 10 : BT(16 - on[j]) - 30, pp;
                    if (j) idx += cm_rnd(4) == 0 ? 1 : -1 - (int32_t)cm_rnd(2);
                    if (idx < 0) idx = 0;
                    if (j + 1u == n) { int32_t q; for (q = idx; q >= 0; q--) if (pc12(pent[q] - lo) == 0) { idx = q; break; } }   /* (home) */
                    pp = pent[idx];
                    if (j == 0) { cm_bend(4, t - 2, -4096); cm_note(4, t, len, pp, 100); for (k = 1; k <= 6; k++) cm_bend(4, t + k * 20, -4096 + 4096 * k / 6); }   /* (bent up into it) */
                    else cm_note(4, t, len, pp, j % 2 ? 86 : 96);
                }
            }
        }
    }
}
static const song_def_t *cm_compose(uint32_t st, uint32_t seed, const song_meta_t **meta)
{
    const station_t *S = &STATIONS[st % NCM];
    uint32_t t, bars;
    cm_x = seed * 2654435761u + 0x9E3779B9u;
    if (!cm_x) cm_x = 1;
    cm_nev = 0; cm_nbar = 0;
    cm_dvar = cm_rnd(8); cm_dfill = 0;          /* (this song's groove) */
    for (t = 0; t < S->ntr; t++) {
        const trk_t *T = &S->tr[t];
        cm_tracks[t] = T->preset;
        cm_hum_t[t] = T->ht; cm_hum_v[t] = T->hv;
        cm_cc(t, 0, 7, T->vol); cm_cc(t, 0, 10, T->pan); cm_cc(t, 0, 91, T->rev); cm_cc(t, 0, 93, T->cho); cm_cc(t, 0, 94, T->dly);
    }
    if (cm_lead_try) cm_tracks[S->lead] = cm_lead_try;
    {   /* the keys: the lead's instrument on a track of its own, so the song's lead never takes a note you're holding */
        const trk_t *T = &S->tr[S->lead];
        cm_tracks[S->ntr] = cm_lead_try ? cm_lead_try : T->preset; cm_hum_t[S->ntr] = 0; cm_hum_v[S->ntr] = 0;
        cm_cc(S->ntr, 0, 7, T->vol); cm_cc(S->ntr, 0, 10, 64); cm_cc(S->ntr, 0, 91, T->rev); cm_cc(S->ntr, 0, 93, T->cho); cm_cc(S->ntr, 0, 94, T->dly);
    }
    switch (st % NCM) {
    case 16: song_desert(); break;
    case 15: song_minimal(); break;
    case 14: song_motorik(); break;
    case 13: song_dub(); break;
    case 12: song_obs(); break;
    case 11: song_freq(); break;
    case 10: song_low(); break;
    case 9: song_dream(); break;
    case 8: song_night_n(32u); break;
    case 7: song_italo(); break;
    case 6: song_lounge(); break;
    case 5: song_night(); break;
    case 0: song_synthwave(); break;
    case 1: song_frenchhouse(); break;
    case 2: song_trap(); break;
    case 3: song_americana(); break;
    default: song_surf(); break;
    }
    if (cm_arc == 8u && cm_nbar >= 6u) {        /* the last song of the journey */
        uint32_t e, w = 0, o4 = (cm_nbar - 4u) * B4, o2 = (cm_nbar - 2u) * B4, t, pad = S->lead, nv, k;
        int32_t vc[6];
        ch_t home = {0, Qadd9, 0};
        for (t = 0; t < S->ntr; t++) {          /* (the chord on the warmest thing playing) */
            const char *nm = cm_tracks[t];
            if (cm_has(nm, "pad") || cm_has(nm, "string") || cm_has(nm, "rhodes") || cm_has(nm, "piano") || cm_has(nm, "warm")) { pad = t; break; }
        }
        for (e = 0; e < cm_nev; e++) {          /* drums out four bars from the end, the bass two */
            const ev_t *v = &cm_ev[e];
            const char *nm = cm_tracks[v->trk];
            int kit = 0, bass = cm_has(nm, "bass") || nm[0] == '8';
            for (k = 0; k < NPRESET; k++) if (eng_streq(PRESETS[k].name, nm)) { kit = PRESETS[k].kind == K_KIT; break; }
            if (v->type == 0 && ((kit && v->tick >= o4) || (bass && v->tick >= o2))) continue;
            cm_ev[w++] = *v;
        }
        cm_nev = w;
        nv = cm_voice(cm_home, home, vprev, nvprev, 62, 4, vc);   /* home: the first chord's key, resolved, left to ring */
        cm_bar_meta((int32_t)(cm_nbar * B4), cm_home, SC_MAJOR, home, 0);
        for (k = 0; k < nv; k++) cm_note(pad, (int32_t)((cm_nbar - 1u) * B4), 3 * B4, vc[k], 62);
        cm_note(pad, (int32_t)((cm_nbar - 1u) * B4), 3 * B4, (int32_t)cm_home + 36, 58);
    }
    cm_sort();
    bars = cm_nbar;
    cm_song.name = S->style; cm_song.style = S->style; cm_song.spt_q16 = S->spt; cm_song.spb = S->spb;
    cm_song.end_tick = (bars + (cm_arc == 8u ? 3u : 1u)) * B4;   /* a bar of air after the song (the last: the chord rings, then quiet) */
    cm_song.ntr = (uint8_t)(S->ntr + 1u); cm_song.tracks = cm_tracks; cm_song.nev = cm_nev; cm_song.ev = cm_ev;
    cm_meta.lead_trk = (uint8_t)S->lead; cm_meta.lo = (uint8_t)S->lo; cm_meta.hi = (uint8_t)S->hi;
    cm_meta.nbars = (uint16_t)cm_nbar; cm_meta.bars = cm_bars; cm_meta.keys_trk = (uint8_t)S->ntr;
    *meta = &cm_meta;
    return &cm_song;
}
