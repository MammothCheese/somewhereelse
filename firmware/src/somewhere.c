/* SPDX-License-Identifier: GPL-3.0-only */
/* SOMEWHERE ELSE, stage 1: the playable slice.
 *
 * Leave suburbia, drive the first leg with the radio and the station's colour grade, pass (or answer) the ringing
 * roadside telephone, play along with a song when it comes on (your phrase is kept), arrive at Dust Creek and meet
 * Dorla, drive on and hear a song built on your phrase. The story comes from the script kit (firmware/gen/story.h);
 * the songs and their per-bar record from the composer (se/radio_songs.h).
 *
 *   title               PLAY or any key: start
 *   story text          PLAY: next page / say the chosen line; SELECT, KNOB1 or PRESETS: choose
 *   driving             PRESETS, SELECT, KNOB1, OCT- / OCT+: change station; PLAY: pull over (when something's there)
 *   playing along       the keys play the song's lead, always in key (key LEDs: the chord); OCT- / OCT+: octave
 *   FX                  show / hide the readings (audio time, frames a second, share of the screen sent)
 *   MASTER              volume (platform.c)
 *
 * The chip's rules: integers only, no float, no 64-bit division. tests/host.c runs this file on a computer. */
#define APP_NAME "SOMEWHERE"
#ifndef SE_TOUR
#define SE_TOUR 0                               /* (PC film of the roads: no encounters, landmarks more often) */
#endif
#ifndef SE_TEST
#define SE_TEST 1                               /* the testing version: SELECT turns the roads (free drive), ALGORITHM the stations, and the
                                                 * encounters, events and landmarks come at random on any road, without end.
                                                 * 0: the journey as written (legs, places, endings). */
#endif
#define CV_MAX (240u * 20u)                     /* one 20-row strip of the screen at a time */
static void app_idle(void);
#define LCD_IDLE app_idle
#include "platform.c"

#define ENG_FIRMWARE 1
#define ENG_NO_SONG_TABLE 1                     /* the songs are composed while you drive (se/composer.c) */
#define ENG_POOL __attribute__((section(".pool")))
#include "se/engine.c"
#include "se/songmeta.h"
#include "se/composer.c"
#include "se/story.c"
#include "road_envs.h"
#include "journey.h"                            /* the story manager's encounters and cards (tools/journey2c.py) */
#include "font_t.h"                             /* dialogue and choices: Gill Sans, regular, 15 px (tools/make_font.py) */
#include "font_n.h"                             /* narration, the inner voice, the story: Garamond bold, 17 px */
#include "font_p.h"                             /* the road posters' names: Gill Sans Ultra Bold Condensed, 22 px */
#include "font_q.h"                             /* ... and 17 px, for the long ones */
#include "font_r.h"
#include "font_m.h"                             /* ... and 15 px: the title's menu (STORY DRIVE SHELF GROOVE) */                             /* ... and 28 px: the album cover's title */
#include "font_g.h"                             /* the story cards' titles: Garamond, 16 px */
#include "font_i.h"                             /* ... and their mile: Garamond italic, 12 px */
#include "art.h"
#include "cab.h"

#define NSTATIONS 10u
static const uint8_t ST_CM_[NSTATIONS] = {0, 1, 2, 3, 4, 7, 8, 9, 12, 15};   /* each station's piece in the composer (5, 6: the night piece and
                                                                         * the lounge; 9 daydream, 12 observatory; 10, 11 not on the dial) */
#define ST_CM(s) (ST_CM_[(s) % NSTATIONS])
static const uint8_t ST_TONE[NSTATIONS] = {0, 1, 2, 3, 4, 1, 3, 0, 3, 3};   /* the story's tone for each (the later ones borrow a neighbour's) */
/* the stations by name (their styles stay synthwave, French house, trap, americana, surf: the script's tone tags) */
static const char *const ST_NAME[NSTATIONS] = {"AFTERGLOW", "VELOUR", "UNDERPASS", "PORCH LIGHT", "TIDELINE", "RIVIERA", "FAR FIELD",
                                               "DAYDREAM", "OBSERVATORY", "PARALLAX"};
static uint32_t st_mask = (1u << NSTATIONS) - 1u;   /* the stations on the dial (a story run: found as you go) */
static uint32_t found_st;                       /* a station just found (for its panel) */
static void st_mask_set(void);
static const char *const ST_FREQ[NSTATIONS] = {"88.1", "90.3", "92.7", "95.1", "97.5", "101.3", "105.3", "106.5", "107.3", "107.9"};   /* (OBSERVATORY moved down to 107.3: PARALLAX at the top of the band) */
static void app_idle(void) {}

/* ======================================================================== audio */
static volatile uint8_t au_mute = 1;            /* set while the main loop restarts the engine */
static volatile uint32_t au_calls, au_done, au_last_us, au_peak_us;
static volatile int32_t au_gain = 256;          /* the radio's level (lower while you are out of the car) */
static uint32_t midi_keys, midi_edges;           /* MIDI in (the TRS jack, USB), as keys: held, and pressed since last asked */
static uint32_t keys_down(void) { return fm1_in.notes | midi_keys; }   /* the keys held: the FM-1's and MIDI's - read these, never fm1_in.notes */
static uint32_t key_edges(void) { uint32_t e = fm1_input_note_edges() | midi_edges; midi_edges = 0; return e; }
static uint32_t tape_on, tape_drive;            /* FOUR TRACK up (fourtrack.c); its tape out on the road */
static uint32_t tp_mute_mask(void);
static void tp_btn_leds(void);
static void cv_tmix(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c, int32_t a);
static uint32_t title_pop, title_pop_sel;       /* STORY, with a journey saved: CONTINUE or NEW STORY */
static void title_pop_draw(uint32_t y0, int32_t ox);
static void tp_dash(int32_t oy);
static volatile int32_t au_lvl = 256;           /* the piece's own level, so the stations sound equally loud (CM_LVL) */
static inline int32_t au_knee(int32_t v)         /* a soft ceiling: above 24576 a quarter as steep (a raised station's peaks) */
{
    if (v > 24576) return 24576 + ((v - 24576) >> 2);
    if (v < -24576) return -24576 - ((-24576 - v) >> 2);
    return v;
}
static volatile int32_t ring_vol;               /* the roadside telephone, 0..256 (0 = silent) */
static uint32_t ring_t, ring_p1, ring_p2, ring_p3;
static int16_t au_buf[2u * 256u];
#if ENG_FS != 44100
static int16_t au_hist[2][8];                   /* the engine's last eight samples, each side (the doubling's filter) */
static uint32_t au_hp;
#endif
static void amb_render(int32_t *out, uint32_t n);   /* (the scene's room tone: below) */

static void app_audio(int32_t *out, uint32_t n)
{
    uint32_t i;
#ifndef DINGHY_HOST
    uint32_t t0 = fm1_ticks();
#endif
    au_calls++;
    if (n > 256u) n = 256u;
    if (!au_mute) {
        int32_t g = au_gain * au_lvl >> 8;
#if ENG_FS == 44100
        if (!eng_render(au_buf, n)) au_done = 1;   /* the engine at the FM-1's own rate: its samples as they are */
        for (i = 0; i < n; i++) { out[2u * i] += au_knee(au_buf[2u * i] * g >> 8); out[2u * i + 1u] += au_knee(au_buf[2u * i + 1u] * g >> 8); }
#else
        uint32_t m = (n + 1u) / 2u;             /* the engine works at half the rate: each sample kept, and one made between each pair
                                                 * by a half-band filter (eight around it: flat to ~8 kHz, the mirror images above 11 kHz
                                                 * 45 dB down at 17 kHz - was the halfway point, -3 dB at 8 kHz, images -18 dB). Three
                                                 * engine samples late (136 us). */
        static const int32_t HB[4] = {19565, -3854, 717, -44};
        if (!eng_render(au_buf, m)) au_done = 1;
        for (i = 0; i < m; i++) {
            uint32_t c, p = au_hp = (au_hp + 1u) & 7u;   /* p: the newest; between p-4 and p-3 the one made, then p-3 kept */
            int32_t v[2], mid[2];
            au_hist[0][p] = au_buf[2u * i]; au_hist[1][p] = au_buf[2u * i + 1u];
            for (c = 0; c < 2u; c++) {
                const int16_t *h = au_hist[c];
                mid[c] = (HB[0] * (h[(p + 4u) & 7u] + h[(p + 5u) & 7u]) + HB[1] * (h[(p + 3u) & 7u] + h[(p + 6u) & 7u])
                        + HB[2] * (h[(p + 2u) & 7u] + h[(p + 7u) & 7u]) + HB[3] * (h[(p + 1u) & 7u] + h[p])) >> 15;
                v[c] = h[(p + 5u) & 7u];
            }
            out[4u * i] += au_knee(mid[0] * g >> 8); out[4u * i + 1u] += au_knee(mid[1] * g >> 8);
            if (2u * i + 1u < n) { out[4u * i + 2u] += au_knee(v[0] * g >> 8); out[4u * i + 3u] += au_knee(v[1] * g >> 8); }
        }
#endif
    }
    if (ring_vol) {                             /* a bell: two partials struck 20 times a second, 2 s on, 4 s off */
        int32_t v = ring_vol;
        for (i = 0; i < n; i++) {
            ring_t++;
            if (ring_t >= 264600u) ring_t = 0;
            if (ring_t < 88200u) {
                int32_t s;
                ring_p1 += 97391547u; ring_p2 += 131478589u; ring_p3 += 1947830u;   /* 1000 Hz, 1350 Hz, 20 Hz */
                s = (sine(ring_p1) + sine(ring_p2) * 3 / 4) * (sine(ring_p3) > 0 ? 4 : 1) >> 5;
                s = s * v >> 8;
                out[2 * i] += s; out[2 * i + 1] += s;
            }
        }
    }
    amb_render(out, n);
#ifndef DINGHY_HOST
    {
        uint32_t us = (fm1_ticks() - t0) / FM1_TICKS_PER_US;
        au_last_us = us;
        if (us > au_peak_us) au_peak_us = us;
    }
#endif
}

static void au_hold(void)                       /* mute, and wait for one interrupt to see it (none is mid-render) */
{
    uint32_t c, t;
    au_mute = 1;
    c = au_calls; t = fm1_ms;
    while (au_calls == c && fm1_ms - t < 30u) platform_poll();
}

/* ======================================================================== the player's phrase */
#define PPQ 480u
#define BAR (4u * PPQ)
#define G16 (PPQ / 4u)                          /* a 16th note */
static const uint8_t SCALE[5][7] = {{0, 2, 3, 5, 7, 8, 10}, {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 9, 10},
                                    {0, 2, 3, 5, 7, 8, 11}, {0, 2, 4, 6, 7, 9, 11}};
typedef struct { int8_t deg, acc; uint8_t st, len, vel; } fnote_t;   /* scale degree; start, length in 16ths */
typedef struct {
    uint32_t magic;
    uint8_t n, src, station, key, scale, played, pad[2];   /* played: 1 = you played it, 0 = taken from the song */
    fnote_t nt[16];
} frag_t;
#define FRAG_MAGIC 0x46524731u
static frag_t frag;

static int32_t fdiv(int32_t a, int32_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }   /* floor */
static void to_deg(int32_t p, uint32_t key, uint32_t sc, int8_t *deg, int8_t *acc)
{
    int32_t rel = p - 60 - (int32_t)key, oct = fdiv(rel, 12), pc = rel - oct * 12, i;
    for (i = 0; i < 7; i++) if (SCALE[sc][i] == pc) { *deg = (int8_t)(oct * 7 + i); *acc = 0; return; }
    for (i = 0; i < 7; i++) if (SCALE[sc][i] == pc - 1) { *deg = (int8_t)(oct * 7 + i); *acc = 1; return; }
    for (i = 0; i < 7; i++) if (SCALE[sc][i] == pc + 1) { *deg = (int8_t)(oct * 7 + i); *acc = -1; return; }
    *deg = (int8_t)(oct * 7); *acc = 0;
}
static int32_t from_deg(int32_t deg, int32_t acc, uint32_t key, uint32_t sc)
{
    int32_t oct = fdiv(deg, 7);
    return 60 + (int32_t)key + oct * 12 + SCALE[sc][deg - oct * 7] + acc;
}

static const song_def_t *cur_def;              /* the song playing (or about to), from the composer */
static const song_meta_t *cur_meta;
static const song_meta_t *meta_of(uint32_t st) { (void)st; return cur_meta; }
static int32_t bar_at(const song_meta_t *m, uint32_t tick)   /* the bar playing at `tick` (-1 before the first) */
{
    int32_t lo = 0, hi = (int32_t)m->nbars - 1, r = -1;
    while (lo <= hi) {
        int32_t mid = (lo + hi) / 2;
        if (m->bars[mid].tick <= tick) { r = mid; lo = mid + 1; } else hi = mid - 1;
    }
    return r;
}
static int bars_follow(const song_meta_t *m, int32_t a, int32_t b)   /* bar b continues bar a with no gap */
{
    return b < (int32_t)m->nbars && m->bars[b].tick == m->bars[a].tick + (uint32_t)(b - a) * BAR;
}

/* the phrase from recorded notes in [w0, w0 + 4 bars): quantised to 16ths, as scale degrees */
typedef struct { uint32_t t0, t1; uint8_t p, vel; } rec_t;
static rec_t rec[64];
static uint32_t nrec;
static void frag_from(const rec_t *r, uint32_t n, uint32_t w0, const bar_t *b, uint32_t st, uint32_t played)
{
    uint32_t i;
    frag.magic = FRAG_MAGIC; frag.n = 0; frag.station = (uint8_t)st; frag.key = b->key; frag.scale = b->scale;
    frag.played = (uint8_t)played; frag.src = 0;
    for (i = 0; i < n && frag.n < 16u; i++) {
        uint32_t s, l;
        if (r[i].t0 + G16 / 2u < w0 || r[i].t0 >= w0 + 4u * BAR) continue;
        s = (r[i].t0 + G16 / 2u - w0) / G16;
        if (s >= 64u) continue;
        l = ((r[i].t1 > r[i].t0 ? r[i].t1 - r[i].t0 : G16) + G16 / 2u) / G16;
        if (l < 1u) l = 1u;
        if (l > 16u) l = 16u;
        if (frag.n && frag.nt[frag.n - 1].st == s) continue;    /* (a chord: keep its first note) */
        to_deg(r[i].p, b->key, b->scale, &frag.nt[frag.n].deg, &frag.nt[frag.n].acc);
        frag.nt[frag.n].st = (uint8_t)s; frag.nt[frag.n].len = (uint8_t)l; frag.nt[frag.n].vel = r[i].vel;
        frag.n++;
    }
}

/* nothing played: the song's own lead from the next bars where it plays (every player gets a phrase) */
static void frag_from_song(uint32_t st, uint32_t tick)
{
    const song_meta_t *m = meta_of(st);
    const song_def_t *s = cur_def;
    int32_t b = bar_at(m, tick), k;
    uint32_t i, w0;
    if (b < 0) b = 0;
    for (k = b; k < (int32_t)m->nbars && !m->bars[k].lead; k++) {}
    if (k >= (int32_t)m->nbars) for (k = 0; k < (int32_t)m->nbars && !m->bars[k].lead; k++) {}
    if (k >= (int32_t)m->nbars) { frag.n = 0; return; }
    w0 = m->bars[k].tick;
    nrec = 0;
    for (i = 0; i < s->nev && nrec < 64u; i++) {
        const ev_t *e = &s->ev[i];
        if (e->trk != m->lead_trk || e->tick < w0 || e->tick >= w0 + 4u * BAR + PPQ) continue;
        if (e->type == 0 && e->tick < w0 + 4u * BAR) {
            rec[nrec].t0 = e->tick; rec[nrec].t1 = 0; rec[nrec].p = e->a; rec[nrec].vel = e->b; nrec++;
        } else if (e->type == 1) {
            uint32_t j;
            for (j = nrec; j-- > 0;) if (rec[j].p == e->a && !rec[j].t1) { rec[j].t1 = e->tick; break; }
        }
    }
    frag_from(rec, nrec, w0, &m->bars[k], st, 0);
}

/* the musical memory: every phrase of the journey, kept in order (saved at each location) */
#define NFRAG 12u
static frag_t frags[NFRAG];
static uint32_t nfrag;
static void frag_push(void)
{
    uint32_t i;
    if (!frag.n) return;
    if (nfrag >= NFRAG) { for (i = 1; i < NFRAG; i++) frags[i - 1] = frags[i]; nfrag = NFRAG - 1u; }
    frags[nfrag++] = frag;
}

/* Songs on the player's phrases: a track's notes replaced by phrases laid every four bars where the lead plays, in
 * each bar's key. Lead: kept recognisable, strong beats fitted to the chord, every second time round ending on the
 * root. Bass: the same rhythm with every note on a chord tone, low. */
#define OVL_MAX 1500u
static ev_t ovl[OVL_MAX];
static uint32_t novl, ovl_mask_now;
static void ovl_add(uint32_t tick, uint32_t type, uint32_t trk, uint32_t a, uint32_t b)
{
    if (novl >= OVL_MAX) return;
    ovl[novl].tick = tick; ovl[novl].type = (uint8_t)type; ovl[novl].trk = (uint8_t)trk;
    ovl[novl].a = (uint8_t)a; ovl[novl].b = (uint8_t)b;
    novl++;
}
static int32_t pcl(int32_t p) { return ((p % 12) + 12) % 12; }
static int32_t snap_chord(int32_t p, uint32_t mask, int root_only, uint32_t root)
{
    static const int8_t D[5] = {0, -1, 1, -2, 2};
    int32_t i;
    for (i = 0; i < 5; i++) {
        int32_t q = p + D[i];
        if (root_only ? (uint32_t)pcl(q) == root : ((mask >> pcl(q)) & 1u)) return q;
    }
    if (root_only) for (i = 3; i <= 6; i++) {    /* the root, a little further off */
        if ((uint32_t)pcl(p - i) == root) return p - i;
        if ((uint32_t)pcl(p + i) == root) return p + i;
    }
    return p;
}
static uint32_t lay_from, lay_max, lay_n, lay_w[4], lay_lastb, echo_idx, echo_on, echo_final;   /* (an echo: from which bar, how many times, where it fell) */
static void lay(const song_meta_t *m, const frag_t *const *fl, uint32_t nf, uint32_t trk, int32_t lo, int32_t hi, int bass)
{
    int32_t b, rs = 0, mid = (lo + hi) / 2;
    uint32_t j;
    if (!nf || !m->nbars) return;
    for (b = 0; b < (int32_t)m->nbars; b++) {
        int32_t k, sum = 0, shift = 0;
        const frag_t *f;
        if (!m->bars[b].lead) continue;
        if (b == 0 || !m->bars[b - 1].lead || !bars_follow(m, b - 1, b)) rs = b;
        if ((b - rs) % 4) continue;
        if (b < (int32_t)lay_from) continue;
        if (lay_max && lay_n >= lay_max) break;
        k = (b - rs) / 4;
        f = fl[(uint32_t)k % nf];
        if (!f->n) continue;
        if (lay_max) { if (lay_n && b < (int32_t)lay_lastb + 12) continue; lay_w[lay_n++] = m->bars[b].tick; lay_lastb = (uint32_t)b; }   /* (an echo: well apart) */
        for (j = 0; j < f->n; j++) sum += from_deg(f->nt[j].deg, f->nt[j].acc, m->bars[b].key, m->bars[b].scale);
        sum /= (int32_t)f->n;
        while (sum + shift < mid - 6) shift += 12;
        while (sum + shift > mid + 6) shift -= 12;
        for (j = 0; j < f->n; j++) {
            const fnote_t *n = &f->nt[j];
            int32_t nb = b + n->st / 16, p;
            uint32_t t, len = n->len;
            const bar_t *br;
            if (!bars_follow(m, b, nb) || !m->bars[nb].lead) break;
            br = &m->bars[nb];
            if (j + 1u < f->n && (uint32_t)(f->nt[j + 1].st - n->st) < len) len = f->nt[j + 1].st - n->st;
            p = from_deg(n->deg, n->acc, br->key, br->scale) + shift;
            if (bass || (n->st & 3u) == 0) p = snap_chord(p, br->mask, 0, br->root);
            if (!bass && (k & 1) && j + 1u == f->n) p = snap_chord(p, br->mask, 1, br->root);
            while (p < lo) p += 12;
            while (p > hi) p -= 12;
            t = m->bars[b].tick + n->st * G16;
            ovl_add(t, 0, trk, (uint32_t)p, bass ? 100u : (n->vel ? n->vel : 100u));
            ovl_add(t + len * G16 - 12u, 1, trk, (uint32_t)p, 0);
        }
    }
}
static void ovl_sort(void)                      /* by tick, offs before ons */
{
    uint32_t i, j;
    for (i = 1; i < novl; i++) {
        ev_t e = ovl[i];
        j = i;
        while (j > 0 && (ovl[j - 1].tick > e.tick || (ovl[j - 1].tick == e.tick && ovl[j - 1].type == 0 && e.type == 1))) {
            ovl[j] = ovl[j - 1]; j--;
        }
        ovl[j] = e;
    }
}
static const uint8_t CM_BASS[NCM] = {2, 1, 1, 1, 1, 255, 1, 1, 255, 1, 1, 1, 2, 1, 1, 3, 1};   /* (... daydream, lowlight, frequency, observatory) */   /* each piece's bass track (the night piece, ambient: none) */
enum { PH_NONE, PH_MELODY, PH_TAPE, PH_FIRST, PH_ECHO };
static void build_phrase_song(uint32_t st, uint32_t mode)
{
    const song_meta_t *m = cur_meta;
    const frag_t *fl[NFRAG];
    uint32_t i;
    novl = 0; ovl_mask_now = 0;
    if (!nfrag) return;
    if (mode == PH_FIRST) {                      /* a reprise: the first phrase of all, on its own */
        fl[0] = &frags[0];
        lay(m, fl, 1, m->lead_trk, m->lo, m->hi, 0);
        ovl_mask_now |= 1u << m->lead_trk;
    } else if (mode == PH_MELODY) {              /* the newest phrase on the lead; the one before it on the bass */
        fl[0] = &frags[nfrag - 1u];
        lay(m, fl, 1, m->lead_trk, m->lo, m->hi, 0);
        ovl_mask_now |= 1u << m->lead_trk;
        if (nfrag >= 2u && CM_BASS[st % NCM] != 255u) {
            fl[0] = &frags[nfrag - 2u];
            lay(m, fl, 1, CM_BASS[st % NCM], 33, 52, 1);
            ovl_mask_now |= 1u << CM_BASS[st % NCM];
        }
    } else if (mode == PH_ECHO) {                /* an echo: one phrase from earlier on, once or twice in the second half */
        const song_def_t *d = cur_def;
        uint32_t et = m->lead_trk;               /* (the echo on the song's lead) */
        lay_n = 0;
        if (echo_final) {                        /* the last song: the journey's first melody, then the last thing you played */
            uint32_t j = nfrag;
            fl[0] = &frags[0];
            lay_from = m->nbars / 4u; lay_max = 1;
            lay(m, fl, 1, et, m->lo, m->hi, 0);
            while (j-- > 1u) if (frags[j].played) break;
            if (j >= 1u && j < nfrag) { fl[0] = &frags[j]; lay_from = m->nbars * 3u / 5u; lay_max = 2; lay(m, fl, 1, et, m->lo, m->hi, 0); }
        } else {
            fl[0] = &frags[echo_idx % nfrag];
            lay_from = m->nbars / 2u; lay_max = 2;
            lay(m, fl, 1, et, m->lo, m->hi, 0);
        }
        lay_from = 0; lay_max = 0;
        for (i = 0; i < d->nev; i++) {           /* the song's own lead everywhere else */
            const ev_t *e = &d->ev[i];
            uint32_t j, in = 0;
            if (e->trk != m->lead_trk) continue;
            if (e->type == 0) for (j = 0; j < lay_n; j++) if (e->tick >= lay_w[j] && e->tick < lay_w[j] + 4u * BAR) in = 1;
            if (!in) ovl_add(e->tick, e->type, e->trk, e->a, e->b);
        }
        ovl_mask_now |= 1u << m->lead_trk | 1u << et;   /* (the lead rests while the echo plays) */
    } else {                                     /* the tape: every phrase in turn */
        for (i = 0; i < nfrag; i++) fl[i] = &frags[i];
        lay(m, fl, nfrag, m->lead_trk, m->lo, m->hi, 0);
        ovl_mask_now |= 1u << m->lead_trk;
    }
    ovl_sort();
}

static uint32_t station, cur_phrase, song_no[NCM];
static uint32_t run_salt, last_seed, seed_force;  /* the run's dice (from the moment you start); the song now's seed; a seed to replay */
static uint32_t cam_tick, cam_acc;               /* the song tick the road last moved to; the pole spacing carried */
static uint32_t paused, enc_hold;               /* PLAY paused the drive; an encounter is holding the car */
static int32_t drv_gain = 256;                  /* the radio's level on the road, eased (pause, encounters) */
static void play_song_after(uint32_t st);       /* (the groovebox's part: parts muted, the keys' octave) */
static int keys_trk(void)                       /* the track the keys play: the lead's instrument, on its own */
{
    return cur_meta ? (int)(cur_meta->keys_trk ? cur_meta->keys_trk : cur_meta->lead_trk) : 0;
}
static uint32_t arc_for_song(void);
static void play_song(uint32_t st, uint32_t mode)
{
    au_hold();
    eng_loop = 0;
    eng_mute_trk = -1;
    cur_phrase = 0;
    last_seed = seed_force ? seed_force : (st + 1u) * 7919u + song_no[st % NCM]++ + run_salt * 2654435761u;
    seed_force = 0;
    cm_arc = arc_for_song();                    /* (a run: the journey's harmony; the album replays it) */
    cm_mood = (last_seed >> 9) & 1u;            /* the song's harmony: as the stations always were, or bittersweet (its seed decides) */
    eng_drift = cm_mood ? 14 : 0;               /* (bittersweet: each note a few cents off, and a slow wow - see the drive) */
    cur_def = cm_compose(st, last_seed, &cur_meta);   /* a new song, every time (or one off the tape, again) */
    if (mode && nfrag) {
        build_phrase_song(st, mode);
        if (novl) { eng_song_play_ovl(cur_def, ovl, novl, ovl_mask_now); cur_phrase = mode; }
    }
    if (!cur_phrase) eng_song_play(cur_def);
    cam_tick = 0;
#ifdef DINGHY_HOST
    if (cur_phrase) printf("%s song (%s): %u events from %u phrases\n", cur_phrase == PH_TAPE ? "tape" : "phrase",
                           cur_def->style, (unsigned)novl, (unsigned)nfrag);
#endif
    au_done = 0; au_peak_us = 0;
    au_mute = 0;
    play_song_after(st);
}

/* ======================================================================== pictures */
#define HZ 148                                  /* the horizon */
#define VX 120                                  /* the vanishing point */
#define GROUND (240 - HZ)
#define SPQ8 (4 * 256)                          /* world units between poles, Q8 */
#define BG_ENV0 100u                            /* below: a picture (ART_...); BG_ENV0 + e: road e */
static uint32_t bg_npal = 1, env_cur;              /* palettes in the picture (roads: 6, one a station); the road now */
static uint8_t pat_k[64], pat_b[64];               /* the station's patterns: per colour, how (0 none) and with which */
static const env_t *env = &ENVS[0];             /* the road being driven */
static uint8_t bg_idx[240u * 240u] __attribute__((section(".pool")));
static const uint16_t *bg_pal;                  /* [6][bg_ncol]: neutral, then the stations */
static uint32_t bg_ncol, bg_id = 0xFFu, bg_live;
static uint16_t pal_now[64];                    /* the current palette, byte-swapped for the panel */
static int32_t row_z[240];                      /* ground row -> distance, Q8 */
static int32_t cam;                             /* camera position, Q8 world units (wrapped) */

static uint32_t lz4_dec(const uint8_t *s, uint32_t n, uint8_t *d, uint32_t cap)
{
    const uint8_t *e = s + n;
    uint32_t o = 0;
    while (s < e) {
        uint32_t tok = *s++, lit = tok >> 4, ml, off, b;
        if (lit == 15u) do { b = *s++; lit += b; } while (b == 255u && s < e);
        if (o + lit > cap) return 0;
        while (lit--) d[o++] = *s++;
        if (s >= e) break;
        off = (uint32_t)s[0] | (uint32_t)s[1] << 8; s += 2;
        ml = (tok & 15u) + 4u;
        if ((tok & 15u) == 15u) do { b = *s++; ml += b; } while (b == 255u && s < e);
        if (!off || off > o || o + ml > cap) return 0;
        while (ml--) { d[o] = d[o - off]; o++; }
    }
    return o;
}

static void load_bg(uint32_t id)
{
    const uint8_t *lz = 0;
    uint32_t n = 0;
    if (id == bg_id) return;
    if (id < BG_ENV0) {                         /* a picture: one palette, no stations */
        const art_t *A = &ARTS[id % NART];
        lz = A->lz; n = A->lzn; bg_pal = A->pal; bg_ncol = A->ncol; bg_npal = 1;
    } else {                                    /* a road: six palettes (neutral, then each station) and patterns */
        env_cur = (id - BG_ENV0) % NENV;
        env = &ENVS[env_cur];
        lz = env->lz; n = env->lzn; bg_pal = env->pal; bg_ncol = env->ncol; bg_npal = NSTATIONS + 1u;
    }
    if (id < BG_ENV0) {                         /* a picture: 4 bits a pixel; decode into the back half, unpack forward */
        uint8_t *h = bg_idx + sizeof bg_idx / 2;
        uint32_t i;
        if (lz4_dec(lz, n, h, sizeof bg_idx / 2) != sizeof bg_idx / 2) memset(h, 0, sizeof bg_idx / 2);
        for (i = 0; i < sizeof bg_idx / 2; i++) { uint8_t v = h[i]; bg_idx[2 * i] = v >> 4; bg_idx[2 * i + 1] = v & 15u; }
    } else if (lz4_dec(lz, n, bg_idx, sizeof bg_idx) != sizeof bg_idx) memset(bg_idx, 0, sizeof bg_idx);
    bg_id = id;
    bg_live = id >= BG_ENV0;
}

static uint16_t mix565(uint16_t a, uint16_t b, int32_t t)   /* t 0..256 */
{
    int32_t ra = a >> 11, ga = (a >> 5) & 63, ba = a & 31, rb = b >> 11, gb = (b >> 5) & 63, bb = b & 31;
    ra += ((rb - ra) * t) >> 8; ga += ((gb - ga) * t) >> 8; ba += ((bb - ba) * t) >> 8;
    return (uint16_t)(ra << 11 | ga << 5 | ba);
}

/* the palette now: station grade `from` easing to `to` (0 neutral, 1.. the stations), dimmed by `bright` (0..256) */
static int32_t wash;                            /* 0..256: the picture bleached toward white (a new stretch of road) */
static uint32_t brake_k = 256, brake0;          /* (braking: the road's pace as the speed falls, 256 = full; the speed it began at) */
static uint32_t fin_t0;                         /* (the last track's song over: driving on into the white, since when) */
static int32_t zone;                            /* 0..256: in the zone - playing a lot, and the world falls away */
static void set_palette(uint32_t from, uint32_t to, int32_t t, int32_t bright)
{
    uint32_t i;
    for (i = 0; i < bg_ncol && i < 64u; i++) {
        uint16_t c;
        if (bg_npal == 1) from = to = 0;
        c = mix565(bg_pal[from * bg_ncol + i], bg_pal[to * bg_ncol + i], t);
        if (bright < 256) c = mix565(0, c, bright < 0 ? 0 : bright);
        if (wash > 0) c = mix565(c, RGB(252, 246, 232), wash > 256 ? 256 : wash);   /* bleached, between stretches of road */
        if (zone > 0) {                         /* in the zone: the colours drain, a little darker */
            int32_t l = (((c >> 11) * 8) * 77 + (((c >> 5) & 63) * 4) * 150 + ((c & 31) * 8) * 29) >> 8;
            l = l * 7 / 8;
            c = mix565(c, RGB(l, l, l), zone / 2);
        }
        pal_now[i] = swap16(c);
        pat_k[i] = bg_npal > 1u && i < NMAT ? ROAD_PAT[to][i][0] : 0;   /* the station's way of painting */
        pat_b[i] = bg_npal > 1u && i < NMAT ? ROAD_PAT[to][i][1] : 0;
    }
}

/* ======================================================================== the road */
static uint32_t cab_on, view_dy;                 /* in the car: the cab is drawn, the view raised above the dash */
static uint32_t on_road;                         /* the scene showing happens on the road (else at a place) */
static int32_t lane_px;                         /* this object's shift for the right-hand lane (pixels) */
#define LANE 47                                 /* the car's place right of the centre line, in road units */
/* Bends: the road ahead curves away left or right. A road with curvature k is k z^2 / 2 to the side at distance z,
 * which on the screen (divided by z) is k z / 2: nothing at the car, growing steadily with distance, so the road
 * really bends rather than leaning. Each ground row g (distance GROUND / g) is shifted by curve_px/16 * (GROUND/g - 1),
 * capped near the horizon, and everything standing on the road by the same at its distance. Going round a bend the
 * car's heading turns, so the sky and the moon slide the other way (sky_px). The wheel turns with the bend. */
#define CRV_CAP 170
static int32_t curve_px, curve_q8, curve_tgt;   /* the bend now (curvature, 1/16 px a near-distance; + = right), eased; where it's going */
static int32_t sky_q8, sky_px;                  /* the heading's turn so far: the sky's slide (pixels, 0..479; mirrored past 240) */
static int32_t crv_clamp(int32_t v) { return v > CRV_CAP ? CRV_CAP : v < -CRV_CAP ? -CRV_CAP : v; }
static int32_t crv_gc(int32_t c, int32_t g)     /* a bend's shift at ground row g (1..GROUND), for curvature c */
{
    if (g >= GROUND || !c) return 0;
    if (g < 1) g = 1;
    return crv_clamp(c * (GROUND - g) / (16 * g));
}
static int32_t crv_g(int32_t g) { return crv_gc(curve_px, g); }   /* ... for the bend now */
static int32_t lp_z(int32_t z)                  /* an object's shift at distance z (Q8): the lane, and the bend */
{
    if (z < 1) z = 1;
    return (cab_on ? LANE * 256 / z : 0) - (z <= 256 ? 0 : crv_clamp(curve_px * (z - 256) / (16 * 256)));
}
typedef struct { int16_t x0, y0, x1, y1; uint8_t c; } rect_t;
#define NRECT 700u
static rect_t rects[NRECT];
static uint32_t nrects;
static void add_rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t c)
{
    x0 -= lane_px; x1 -= lane_px; y0 -= (int32_t)view_dy; y1 -= (int32_t)view_dy;
    if (nrects >= NRECT || x1 < 0 || x0 > 239 || y1 < 0 || y0 > 239 || x1 < x0 || y1 < y0) return;
    rects[nrects].x0 = (int16_t)x0; rects[nrects].y0 = (int16_t)y0;
    rects[nrects].x1 = (int16_t)x1; rects[nrects].y1 = (int16_t)y1; rects[nrects].c = (uint8_t)c;
    nrects++;
}
#define SC(v, s) ((int32_t)(((int64_t)(v) * (s)) >> 16))      /* world size x scale (Q16) -> pixels */
static int32_t at_least1(int32_t v) { return v < 1 ? 1 : v; }
static void vbar(int32_t x, int32_t yb, int32_t h, int32_t w, uint32_t c) { w = at_least1(w); add_rect(x - w / 2, yb - h, x - w / 2 + w - 1, yb, c); }
static void dot(int32_t x, int32_t y, int32_t r, uint32_t c) { r = at_least1(r); add_rect(x - r / 2, y - r / 2, x - r / 2 + r - 1, y - r / 2 + r - 1, c); }

/* The roadside, as the mockups draw it (environments.py), in rectangles. x, yb: the foot; s: scale, Q16. */
enum { K_POLE, K_CACTUS, K_FENCE, K_GUARD, K_PALM, K_PINE, K_MARKER, K_LAMP, K_TOWN_B, K_CITY_B, K_GANTRY,
       K_TLIGHT, K_TURBINE, K_SNOWPOLE, K_CRANE, K_REFLECT, K_SHOUSE, K_REDWOOD, K_ROUNDTREE, K_CYPRESS };   /* (... the big trees: as objects, so they follow the bends) */   /* (... and a suburban house with its driveway) */   /* (the tunnel's lights, wind turbines, snow poles, harbour cranes, reflector posts) */
static void pole(int32_t x, int32_t yb, int32_t s, uint32_t c)
{
    int32_t h = SC(330, s), cw = SC(18, s);                           /* a telephone pole: about 10 m */
    vbar(x, yb, h, SC(5, s), c);
    add_rect(x - cw, yb - h + SC(12, s), x + cw, yb - h + SC(12, s) + at_least1(SC(3, s)) - 1, c);
}
static void cactus(int32_t x, int32_t yb, int32_t s, uint32_t c)   /* a saguaro: trunk and two arms */
{
    int32_t k = SC(380, s), h = (64 * k) / 100, w = at_least1((7 * k) / 100), aw = at_least1((6 * w) / 10), vw = at_least1((9 * w) / 10);
    add_rect(x - w / 2, yb - h, x + w / 2, yb, c);
    {   int32_t ax = x - (w / 2 + (5 * k) / 100), ay = yb - (55 * h) / 100;
        add_rect(ax, ay - aw, x, ay, c); add_rect(ax - vw / 2, ay - (28 * h) / 100, ax + vw / 2, ay, c); }
    {   int32_t ax = x + (w / 2 + (5 * k) / 100), ay = yb - (42 * h) / 100;
        add_rect(x, ay - aw, ax, ay, c); add_rect(ax - vw / 2, ay - (34 * h) / 100, ax + vw / 2, ay, c); }
}
static void palm(int32_t x, int32_t yb, int32_t s, uint32_t c)
{
    static const int8_t TX[6] = {0, 2, 5, 7, 9, 10};                 /* the trunk's lean, every 44 up */
    static const int8_t FX[5] = {-42, -23, 8, 38, 45}, FY[5] = {8, -1, -4, 5, 20};   /* frond tips from the top */
    int32_t k, j, tx = x + SC(16, s), ty = yb - SC(500, s), w = at_least1(SC(8, s));   /* a palm: about 15 m */
    for (k = 0; k < 5; k++) add_rect(x + SC(TX[k] * 3 / 2, s) - w / 2, yb - SC(100 * (k + 1), s), x + SC(TX[k] * 3 / 2, s) - w / 2 + w - 1, yb - SC(100 * k, s), c);
    for (k = 0; k < 5; k++) for (j = 1; j <= 5; j++) dot(tx + SC(FX[k] * 17 * j / 50, s), ty + SC(FY[k] * 17 * j / 50, s), SC(8, s), c);
}
static void pine(int32_t x, int32_t yb, int32_t s, uint32_t c)
{
    int32_t j, r;
    vbar(x, yb, SC(20, s), SC(6, s), c);        /* a pine: about 9 m */
    for (j = 0; j < 4; j++) {                    /* four tiers, each a stack of narrowing bars */
        int32_t w = SC(50 - j * 9, s), y = yb - SC(18, s) - SC(300 * j, s) * 10 / 44, ah = SC(110, s);
        for (r = 0; r < 4; r++) add_rect(x - w * (4 - r) / 4, y - ah * (r + 1) / 4, x + w * (4 - r) / 4, y - ah * r / 4, c);
    }
}
static void lamp(int32_t x, int32_t yb, int32_t s, int32_t side, uint32_t c)
{
    int32_t h = SC(280, s), t = at_least1(SC(4, s)), ax = x - side * SC(36, s);   /* a street lamp: about 8 m */
    vbar(x, yb, h, t, c);
    add_rect(ax < x ? ax : x, yb - h, ax < x ? x : ax, yb - h + t - 1, c);
}
static uint32_t hash2(uint32_t a, uint32_t b) { uint32_t h = a * 977u + b * 131u + 5u; h ^= h >> 13; h *= 0x5bd1e995u; return h ^ (h >> 15); }
static int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }
/* A building with a body: the face along the road (in slices, its near edge taller), the end wall facing you (in
 * shadow, so the block reads as a volume), a roof edge, windows on both (some lit), a shopfront and an awning on the
 * ground floor in town, and its shadow thrown across the road from the right-hand side. */
static void building(int32_t side, int32_t off, int32_t z, uint32_t key, int city, uint32_t c)
{
    uint32_t hsh = hash2(key, key >> 8), face = c + (hsh >> 9) % 3u, k, nsl;
    int32_t h = city ? 700 + (int32_t)(hsh % 1301u) : 140 + (int32_t)(hsh % 61u);    /* town: one storey and a false front; city 20-60 m */
    int32_t depth = city ? 340 : 300, wb = city ? 400 : 200;          /* along the road (Q8 units), into the lot */
    int32_t zA = z, zB = z + depth, xa, xb, xo, ybA, ytA, w, passed = 0;
    off += city ? 50 : 80;                      /* set back behind the pavement */
    if (zB <= 48) return;                       /* all of it behind us */
    if (zA < 48) { zA = 48; depth = zB - zA; passed = 1; }   /* driving past it: only the rest of its side, no end wall */
#define BX(o, zz) (VX + side * (o) * 256 / (zz))
#define BY(v, zz) (HZ + GROUND * 256 / (zz) - (v) * 256 / (zz))
    xa = BX(off, zA); xb = BX(off, zB); xo = BX(off + wb, zA);
    if ((xa < -10 && xb < -10 && xo < -10) || (xa > 250 && xb > 250 && xo > 250)) return;
    w = xa > xb ? xa - xb : xb - xa;
    ybA = BY(0, zA); ytA = BY(h, zA);
    nsl = (uint32_t)(w / 5 + 1); if (nsl > 6u) nsl = 6u;
    for (k = 0; k < nsl; k++) {                  /* the face along the road */
        int32_t za = zA + depth * (int32_t)k / (int32_t)nsl, zb = zA + depth * (int32_t)(k + 1u) / (int32_t)nsl;
        int32_t x0 = BX(off, za), x1 = BX(off, zb);
        lane_px = lp_z(za);
        add_rect(imin(x0, x1), BY(h, za), imax(x0, x1), (BY(0, za) + BY(0, zb)) / 2, face);
        add_rect(imin(x0, x1), BY(h, za), imax(x0, x1), BY(h, za) + (256 / za > 0 ? 256 / za : 0), env->white);   /* roof edge */
    }
    lane_px = lp_z(zA);
    if (zA < 7 * 256) {                          /* windows along the face: a grid in perspective */
        int32_t nr = city ? (h / 170 > 8 ? 8 : h / 170) : (h > 220 ? 2 : 1), i, j, ncol = 3;
        int32_t v0 = city ? 0 : h * 2 / 5;       /* (town: above the shopfront) */
        for (i = 0; i < ncol; i++) {
            int32_t z0 = zA + depth * (4 * i + 1) / (4 * ncol), z1 = zA + depth * (4 * i + 3) / (4 * ncol);
            int32_t x0 = BX(off, z0), x1 = BX(off, z1);
            lane_px = lp_z(z0);
            for (j = 0; j < nr; j++) {
                int32_t va = v0 + (h - v0) * (3 * j + 1) / (3 * nr + 1), vb = v0 + (h - v0) * (3 * j + 2) / (3 * nr + 1);
                uint32_t lit = (hash2(key * 31u + (uint32_t)i, (uint32_t)j) & 7u) == 0u;
                add_rect(imin(x0, x1), BY(vb, z0), imax(x0, x1), BY(va, z0), lit ? env->win : env->dark);
            }
        }
        lane_px = lp_z(zA);
    }
    if (passed) return;
    /* the end wall facing you: in shadow, with its own windows (a block, not a card) */
    add_rect(imin(xa, xo), ytA, imax(xa, xo), ybA, env->shade);
    add_rect(imin(xa, xo), ytA, imax(xa, xo), ytA + (2 * 256 / zA < 1 ? 1 : 2 * 256 / zA), face);   /* the roof's lip */
    if (zA < 7 * 256) {
        int32_t nr = city ? (h / 170 > 8 ? 8 : h / 170) : (h > 220 ? 2 : 1), i, j, ncol = 3;
        int32_t v0 = city ? 0 : h * 2 / 5;
        for (i = 0; i < ncol; i++)
            for (j = 0; j < nr; j++) {
                int32_t ua = off + wb * (3 * i + 1) / (3 * ncol + 1), ub = off + wb * (3 * i + 2) / (3 * ncol + 1);
                int32_t va = v0 + (h - v0) * (3 * j + 1) / (3 * nr + 1), vb = v0 + (h - v0) * (3 * j + 2) / (3 * nr + 1);
                uint32_t lit = (hash2(key * 17u + (uint32_t)i, (uint32_t)j + 50u) & 7u) == 0u;
                add_rect(imin(BX(ua, zA), BX(ub, zA)), BY(vb, zA), imax(BX(ua, zA), BX(ub, zA)), BY(va, zA), lit ? env->win : env->dark);
            }
        if (!city) {                             /* the ground floor: a shopfront, lit, under an awning */
            int32_t sa = BX(off + wb / 8, zA), sb = BX(off + wb * 7 / 8, zA);
            add_rect(imin(sa, sb), BY(h / 5, zA), imax(sa, sb), ybA, env->dark);
            add_rect(imin(sa, sb) + 1, BY(h / 6, zA), imax(sa, sb) - 1, BY(h / 20, zA), env->win);
            if ((hsh >> 20) % 10u < 7u) {
                int32_t aa = BX(off - 4, zA), ab = BX(off + wb * 15 / 16, zA);
                add_rect(imin(aa, ab), BY(h / 4 + 6, zA), imax(aa, ab), BY(h / 4, zA), env->awning);
            }
        }
    }
#undef BX
#undef BY
}
/* A suburban house: one storey under a pitched roof, set back behind its lawn, its side to the road with a window, the
 * front door and the garage; a driveway from the garage to the kerb; the gable end towards you. */
static void shouse(int32_t side, int32_t off, int32_t z, uint32_t key, uint32_t c)
{   /* Drawn in screen columns along the side (wall below, the roof's slope above, out to the ridge or the far gable),
     * each column's edges placed with its own bend so neighbours always meet; the near gable last, over the joins. */
    uint32_t hsh = hash2(key * 7u + 3u, key >> 4), face = c + (hsh >> 9) % 3u;
    int32_t h = 110 + (int32_t)(hsh % 30u), RF = 72, wb = 170, front = off + 70, ridge = front + wb / 2;
    int32_t zA = z, zB = z + 230, zg = z + 150, passed = 0, k, n, xn, xf, px = 0, pl = 0;
#define BX(o, zz) (VX + side * (o) * 256 / (zz))
#define BY(v, zz) (HZ + GROUND * 256 / (zz) - (v) * 256 / (zz))
#define SX(o, zz) (BX(o, zz) - lp_z(zz))
    if (zB <= 48) return;
    if (zA < 48) { zA = 48; passed = 1; }
    if ((SX(front, zB) < -10 && SX(front + wb, zA) < -10) || (SX(front, zB) > 250 && SX(front + wb, zA) > 250)) return;
    lane_px = 0;
    if (zg > 48)                                 /* the driveway, kerb to garage, laid on the lawn */
        for (k = 0; k < 3; k++) {
            int32_t za = zg + 20 * k, zb = za + 20, xa2 = SX(98, za), xb2 = SX(front, za);
            add_rect(imin(xa2, xb2), BY(0, zb), imax(xa2, xb2), BY(0, za), env->white);
        }
    xn = BX(passed ? front : ridge, zA); xf = BX(front, zB);   /* from the near ridge (over the gable) to the far end */
    n = (xn > xf ? xn - xf : xf - xn) / 3;
    if (n < 1) n = 1;
    if (n > 24) n = 24;
    for (k = 0; k <= n; k++) {                   /* the side, column by column */
        int32_t x = xn + (xf - xn) * k / n, dx = x - VX, ze, l;
        if (dx * side < 1) dx = side;
        ze = front * 256 / (dx * side);          /* where the eave is in this column */
        if (ze < zA) ze = zA;
        if (ze > zB) ze = zB;
        l = lp_z(ze);
        if (k) {
            int32_t xm = (x + px) / 2, dm = xm - VX, zm, zr, top, x0 = imin(px - pl, x - l), x1 = imax(px - pl, x - l), wall;
            if (dm * side < 1) dm = side;
            zm = front * 256 / (dm * side);
            wall = zm >= zA;                     /* (columns over the near gable: the roof only, the gable covers the rest) */
            if (zm < zA) zm = zA;
            if (zm > zB) zm = zB;
            zr = ridge * 256 / (dm * side);      /* the ridge, seen over this column */
            if (zr < zA) zr = zA;
            if (zr <= zB) top = BY(h + RF, zr);
            else {                               /* beyond it: the far gable's slope */
                int32_t o = dm * side * zB / 256;
                top = BY(h + RF * (o - front) / (ridge - front), zB);
            }
            if (wall) add_rect(x0, BY(h, zm), x1, BY(0, zm), face);
            add_rect(x0, top, x1, BY(h, zm) - 1, env->dark);
        }
        px = x; pl = l;
    }
    {   /* a window (lit, now and then), the door, the garage */
        int32_t zw0 = zA + 30, zw1 = zA + 85, zd0 = zA + 115, zd1 = zA + 130;
        if (passed) zw0 = zw1 = zd0 = zd1 = 0;
        if (zw0 > 48) add_rect(imin(SX(front, zw0), SX(front, zw1)), BY(h - 24, zw0), imax(SX(front, zw0), SX(front, zw1)), BY(46, zw1), (hsh & 3u) ? env->dark : env->win);
        if (zd0 > 48) add_rect(imin(SX(front, zd0), SX(front, zd1)), BY(84, zd0), imax(SX(front, zd0), SX(front, zd1)), BY(0, zd1), env->dark);
        if (zg > 48) add_rect(imin(SX(front, zg), SX(front, zg + 60)), BY(90, zg), imax(SX(front, zg), SX(front, zg + 60)), BY(0, zg + 60), env->shade);
    }
    if (!passed) {                               /* the gable end towards you, its roof */
        int32_t xa = SX(front, zA), xo = SX(front + wb, zA), cx = (xa + xo) / 2, hw = (xa > xo ? xa - xo : xo - xa) / 2,
                ov = at_least1(6 * 256 / zA), ns = RF * 256 / zA / 2, j;
        if (ns < 2) ns = 2;
        if (ns > 16) ns = 16;
        add_rect(imin(xa, xo), BY(h, zA), imax(xa, xo), BY(0, zA), env->shade);
        for (j = 0; j < ns; j++) {
            int32_t w = (hw + ov) * (ns - j) / ns;
            add_rect(cx - w, BY(h + RF * (j + 1) / ns, zA), cx + w, BY(h + RF * j / ns, zA), env->dark);
        }
    }
#undef SX
#undef BX
#undef BY
}
static void gantry(int32_t yb, int32_t s, uint32_t c)   /* an overhead highway sign across the road */
{
    int32_t l = VX - SC(150, s), r = VX + SC(150, s), top = yb - SC(330, s), k;   /* clearance about 9 m */
    vbar(l, yb, yb - top, SC(4, s), c); vbar(r, yb, yb - top, SC(4, s), c);
    add_rect(l, top + SC(6, s), r, top + SC(6, s) + at_least1(SC(3, s)) - 1, c);
    for (k = 0; k < 2; k++) {
        int32_t bx = k ? 20 : -70;
        add_rect(VX + SC(bx, s), top - SC(34, s), VX + SC(bx + 60, s), top + SC(6, s), env->sign);
        add_rect(VX + SC(bx + 8, s), top - SC(24, s), VX + SC(bx + 46, s), top - SC(24, s) + at_least1(SC(3, s)) - 1, env->white);
        add_rect(VX + SC(bx + 8, s), top - SC(10, s), VX + SC(bx + 34, s), top - SC(10, s) + at_least1(SC(3, s)) - 1, env->white);
    }
}
static void booth(int32_t s)                    /* the roadside telephone: a box on a post under a pale hood */
{
    int32_t yb = HZ + SC(GROUND, s), x = VX + SC(104, s), w = SC(56, s), h = SC(150, s);
    if (w < 3) w = 3;
    vbar(x, yb, SC(70, s), SC(6, s), env->lines[0].col);
    add_rect(x - w / 2, yb - h, x + w / 2, yb - SC(64, s), env->dark);
    add_rect(x - w / 2, yb - h, x + w / 2, yb - h + SC(14, s), env->white);
    add_rect(x - w / 2 + SC(10, s), yb - h + SC(30, s), x + w / 2 - SC(10, s), yb - SC(80, s), env->lines[0].col);
}

/* ---- landmarks: the road's surprises (one of each, where its leg puts it) ------------------------------------
 * A ball as tall as a house on a plinth, stairs up into the sky, a lone door standing open on the sea, an arch over
 * the road, a striped obelisk, a billboard painted with the same sky, one painted with a moon; and an enormous moon
 * rising at the horizon. Drawn from the road's materials, so every station paints them its own way. */
enum { LM_NONE, LM_SPHERE, LM_STAIRS, LM_DOOR, LM_ARCH, LM_OBELISK, LM_BBSKY, LM_BBMOON, LM_MOON };
#define MAT_SKY1 1u
#define MAT_SKY2 2u
#define MAT_WATER 19u
#define MAT_SUN 20u
#define MAT_FAR 3u
#define MAT_NEAR 4u
#define MAT_OBJ 11u
#define MAT_OBJ2 12u
#define MAT_OBJ4 13u
#define MAT_SHADE 14u
#define MAT_ACCENT 16u
static uint32_t lm_on[2], lm_kind[2], moon_on, moon_t0, moon_rise;
static int32_t lm_z[2];
static uint32_t isqrt32(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}
static void disc_spans(int32_t cx, int32_t cy, int32_t r, uint32_t lit, uint32_t dark, int32_t ymax)
{
    int32_t step = r / 28 + 1, dy;
    if (r < 1) return;
    for (dy = -r; dy <= r; dy += step) {
        int32_t hw = (int32_t)isqrt32((uint32_t)(r * r - dy * dy)), y0 = cy + dy, y1 = cy + dy + step - 1, split;
        if (y0 > ymax) break;
        if (y1 > ymax) y1 = ymax;
        if (dark == lit) { add_rect(cx - hw, y0, cx + hw, y1, lit); continue; }
        split = cx - hw / 3 + dy / 3;            /* the terminator: lit from the right, where the sun is */
        add_rect(cx - hw, y0, split, y1, dark);
        add_rect(split + 1, y0, cx + hw, y1, lit);
    }
}
static void landmark(uint32_t kind, int32_t s, int32_t yb)
{
    int32_t x, w, h, k, t = at_least1(SC(10, s));
    switch (kind) {
    case LM_SPHERE:                              /* a ball as tall as a house, on a plinth, right of the road */
        x = VX + SC(560, s); w = SC(190, s);
        add_rect(x - w, yb - SC(80, s), x + w, yb, env->white);
        add_rect(x - w, yb - SC(80, s), x - w + SC(36, s), yb, env->shade);
        disc_spans(x, yb - SC(80 + 340, s), SC(340, s), env->white, env->shade, 239);
        break;
    case LM_STAIRS:                              /* stairs up into the sky, to nowhere, left of the road */
        for (k = 0; k < 10; k++) {
            int32_t xa = VX - SC(320 + k * 64, s), xb = VX - SC(256 + k * 64, s), ht = SC(80 * (k + 1), s);
            add_rect(xa, yb - ht, xb, yb, env->white);
            add_rect(xa, yb - ht, xa + at_least1(SC(14, s)), yb, env->shade);
            add_rect(xa, yb - ht, xb, yb - ht + t / 2, env->dark);
        }
        break;
    case LM_DOOR:                                /* a door frame standing alone, open: through it, the sea */
        x = VX + SC(320, s); w = SC(80, s); h = SC(280, s);
        add_rect(x - w, yb - h, x + w, yb, env->dark);
        add_rect(x - w + t, yb - h + t, x + w - t, yb - SC(100, s), MAT_SKY2);
        add_rect(x - w + t, yb - SC(100, s), x + w - t, yb, MAT_WATER);
        add_rect(x - w + t, yb - SC(100, s), x + w - t, yb - SC(100, s) + t / 2, env->white);   /* its horizon */
        add_rect(x + w, yb - h + SC(10, s), x + w + SC(50, s), yb - SC(4, s), env->white);       /* the door, swung out */
        break;
    case LM_ARCH: {                              /* a concrete arch over the road */
        int32_t po = SC(300, s), pw = SC(70, s), ph = SC(560, s), R = SC(370, s), Ri = SC(230, s), cy = yb - ph, dy;
        add_rect(VX - po - pw, yb - ph, VX - po, yb, env->shade);
        add_rect(VX + po, yb - ph, VX + po + pw, yb, env->dark);
        for (dy = -R; dy <= 0; dy += R / 24 + 1) {
            int32_t ho = (int32_t)isqrt32((uint32_t)(R * R - dy * dy)), hi = dy > -Ri ? (int32_t)isqrt32((uint32_t)(Ri * Ri - dy * dy)) : 0;
            int32_t y1 = cy + dy + R / 24;
            if (hi) { add_rect(VX - ho, cy + dy, VX - hi, y1, env->shade); add_rect(VX + hi, cy + dy, VX + ho, y1, env->dark); }
            else { add_rect(VX - ho, cy + dy, VX, y1, env->shade); add_rect(VX + 1, cy + dy, VX + ho, y1, env->dark); }
        }
        break;
    }
    case LM_OBELISK:                             /* a striped obelisk, black and white, left of the road */
        x = VX - SC(460, s); w = SC(50, s); h = SC(1100, s);
        for (k = 0; k < 11; k++) add_rect(x - w, yb - h * (k + 1) / 11, x + w, yb - h * k / 11, (k & 1) ? env->dark : env->white);
        for (k = 0; k < 8; k++) add_rect(x - w * (8 - k) / 8, yb - h - SC(14 * (k + 1), s), x + w * (8 - k) / 8, yb - h - SC(14 * k, s), env->white);
        break;
    case LM_BBSKY: case LM_BBMOON:               /* a billboard: painted with the same sky; or with a moon */
        x = VX + SC(300, s); w = SC(320, s); h = SC(180, s);
        add_rect(x + SC(60, s), yb - SC(240, s), x + SC(72, s), yb, env->dark);
        add_rect(x + w - SC(72, s), yb - SC(240, s), x + w - SC(60, s), yb, env->dark);
        add_rect(x - t, yb - SC(240, s) - h - t, x + w + t, yb - SC(240, s) + t, env->dark);
        if (kind == LM_BBSKY) {
            add_rect(x, yb - SC(240, s) - h, x + w, yb - SC(240, s) - h / 2, MAT_SKY1);
            add_rect(x, yb - SC(240, s) - h / 2, x + w, yb - SC(240, s), MAT_SKY2);
            disc_spans(x + w * 2 / 3, yb - SC(240, s) - h * 2 / 3, SC(30, s), env->white, env->white, 239);
            disc_spans(x + w * 2 / 3 + SC(34, s), yb - SC(240, s) - h * 2 / 3 + SC(6, s), SC(24, s), env->white, env->white, 239);
        } else {
            add_rect(x, yb - SC(240, s) - h, x + w, yb - SC(240, s), env->dark);
            disc_spans(x + w / 2, yb - SC(240, s) - h / 2, SC(70, s), MAT_SUN, env->white, yb - SC(240, s) - t);
        }
        break;
    }
}
static void moon_rects(void)                     /* the enormous moon, rising behind everything (only above the horizon) */
{
    int32_t rise = (int32_t)moon_rise, cy = HZ + 70 - (rise > 110 ? 110 : rise);
    if (env_cur == ENV_TUNNEL) return;
    lane_px = sky_px < 240 ? sky_px : sky_px - 480;   /* (round the bend with the sky) */
    disc_spans(VX + 54, cy, 92, MAT_SUN, env->white, HZ - 1);
    disc_spans(VX + 30, cy - 30, 12, env->white, env->white, HZ - 1);
    disc_spans(VX + 80, cy + 10, 18, env->white, env->white, HZ - 1);
}

/* ---- a moment of life: the wedding's fairy lights flicker (the one picture that moves; a few rectangles in its own
 * colours, from fbase, redrawn where they change) */
static int32_t asin_(uint32_t ph, int32_t amp) { return (int32_t)(((int64_t)sine(ph) * amp) >> 15); }   /* amp * sin */
static uint32_t ph_ms(uint32_t period_ms) { return (fm1_ms % period_ms) * (0xFFFFFFFFu / period_ms); }   /* (32-bit only) */
static int anim_rects(uint32_t art)             /* -> 1 when the picture has a moving part (rects filled) */
{
    const art_t *A = &ARTS[art];
    uint32_t f = A->fbase, t = fm1_ms, k;
    lane_px = 0;
    switch (art) {
    case ART_CU_CAKE: {                         /* fairy lights flickering, each its own way */
        static const uint8_t B[12][3] = {{30, 26, 5}, {58, 70, 4}, {84, 22, 6}, {110, 56, 4}, {136, 18, 5}, {160, 64, 5},
                                         {186, 30, 6}, {212, 74, 4}, {226, 20, 5}, {14, 84, 4}, {98, 96, 5}, {150, 100, 4}};
        for (k = 0; k < 12u; k++) {
            uint32_t on = (hash2(k * 7u + 3u, t / 170u + k) % 9u) != 0u;
            disc_spans(B[k][0], B[k][1], B[k][2], on ? f : f + 1u, on ? f : f + 1u, 239);
        }
        return 1;
    }
    }
    return 0;
}

/* ---- the scene's sound: room tone, and what the music does here ----------------------------------------------- */
enum { AMB_NONE, AMB_DINER, AMB_HUM, AMB_AC, AMB_RAIN };
static volatile uint32_t amb;                   /* the room tone (synthesised in the audio interrupt) */
static uint32_t amb_rnd = 0x1234567u, amb_p1, amb_p2, amb_cl, amb_ci, amb_ci2;
static int32_t amb_lp, amb_env;
static volatile uint32_t clunk_on;              /* the cassette turning over (once, half way through the journey) */
static uint32_t clunk_t, clunk_p;
static int32_t clunk_lp;
static int32_t clunk_s(uint32_t t, uint32_t rnd)   /* eject, a moment, the tape back in, the deck taking it up */
{
    int32_t s = 0, n = (int32_t)(rnd >> 16) - 32768, u;
    if (t < 1800u) s += n * (int32_t)(1800u - t) / 4000;                      /* eject: the latch */
    if (t < 3200u) s += (int32_t)(((int64_t)sine(clunk_p += 8738133u) * (int32_t)(3200u - t)) / 3200 / 3);   /* (90 Hz, a body) */
    if (t >= 19000u && t < 20600u) s += n * (int32_t)(20600u - t) / 2600;    /* in: the clunk */
    if (t >= 19000u && t < 23500u) { u = (int32_t)(23500u - t); s += (int32_t)(((int64_t)sine(clunk_p += 6796326u) * u) / 4500 / 2); }
    if (t >= 26000u && t < 52000u) {                                           /* the motor, taking up the slack */
        u = t < 30000u ? (int32_t)(t - 26000u) : t > 46000u ? (int32_t)(52000u - t) * 2 / 3 : 4000;
        clunk_lp += (n - clunk_lp) >> 4;
        s += clunk_lp * u / 40000 + (int32_t)(((int64_t)sine(clunk_p += 12000000u + (t - 26000u) * 40u) * u) / 4000 / 24);
    }
    return s;
}
static volatile uint32_t thun_wait, thun_pk;    /* the storm's thunder: samples until it comes (set by the strike), how loud */
static int32_t thun_env, thun_lp1, thun_lp2, thun_b1, thun_b2, thun_crk, thun_r = 24576, thun_rt = 24576;
static uint32_t thun_on, thun_att, thun_n;
static void amb_render(int32_t *out, uint32_t n)   /* (from app_audio) */
{
    uint32_t i, a = amb;
    if (thun_on || thun_wait) for (i = 0; i < n; i++) {   /* the thunder: a crack, then a roll some way off, after the flash */
        int32_t r, s, body;
        if (thun_wait && --thun_wait == 0u) { thun_on = 1; thun_att = 1; thun_crk = (int32_t)thun_pk; }   /* (the next one: in on top of
                                                 * whatever's still rolling - the one before keeps fading meanwhile, never cut) */
        if (!thun_on) continue;
        amb_rnd ^= amb_rnd << 13; amb_rnd ^= amb_rnd >> 17; amb_rnd ^= amb_rnd << 5;
        r = (int32_t)(amb_rnd >> 16) - 32768;
        thun_lp1 += (r - thun_lp1) >> 6; thun_lp2 += (thun_lp1 - thun_lp2) >> 6;   /* the deep roll (~110 Hz) */
        thun_b1 += (r - thun_b1) >> 4; thun_b2 += (thun_b1 - thun_b2) >> 4;         /* its body (~440 Hz): what a small speaker can play,
                                                 * and what the bass doesn't cover */
        if (thun_att) { thun_env += ((int32_t)thun_pk - thun_env) >> 11; if (thun_env >= (int32_t)thun_pk * 15 / 16) thun_att = 0; }   /* (in over ~0.15 s) */
        else { thun_env -= (thun_env >> 15) + 1; if (thun_env <= 0) { thun_env = 0; thun_on = 0; } }   /* (out over ~3 s) */
        if (!(thun_n++ & 4095u)) thun_rt = 12000 + (int32_t)((amb_rnd >> 9) % 20000u);   /* (it rolls: louder, softer) */
        thun_r += (thun_rt - thun_r) >> 10;
        body = thun_lp2 + thun_b2 * 3 / 4;
        s = (int32_t)(((int64_t)body * thun_env) >> 13);
        s = (int32_t)(((int64_t)s * thun_r) >> 15);
        if (thun_crk > 0) {                     /* the crack: the noise above the body, bright for a moment (~0.1 s) */
            s += (int32_t)(((int64_t)((r - thun_b1) >> 2) * thun_crk) >> 15);
            thun_crk -= (thun_crk >> 11) + 1;
        }
        out[2 * i] += s; out[2 * i + 1] += s;
    }
    if (clunk_on) for (i = 0; i < n; i++) {
        int32_t c;
        amb_rnd ^= amb_rnd << 13; amb_rnd ^= amb_rnd >> 17; amb_rnd ^= amb_rnd << 5;
        c = clunk_s(clunk_t++, amb_rnd);
        out[2 * i] += c; out[2 * i + 1] += c;
        if (clunk_t >= 52000u) { clunk_on = 0; break; }
    }
    if (!a) return;
    for (i = 0; i < n; i++) {
        int32_t s = 0;
        amb_rnd ^= amb_rnd << 13; amb_rnd ^= amb_rnd >> 17; amb_rnd ^= amb_rnd << 5;
        if (a == AMB_RAIN) {                    /* rain on the roof: a soft hiss (no drops: they came out as crackle) */
            amb_lp += (((int32_t)(amb_rnd >> 16) - 32768) - amb_lp) >> 2;
            s = (((int32_t)(amb_rnd >> 16) - 32768) - amb_lp) >> 6;
        } else if (a == AMB_HUM) {              /* a payphone's electrical hum: 60 Hz and its buzz */
            amb_p1 += 5843495u; amb_p2 += 17530485u;
            s = (sine(amb_p1) >> 4) + (sine(amb_p2) >> 6) + (sine(amb_p1 * 2u) > 20000 ? 260 : -260);
        } else if (a == AMB_AC) {               /* an air conditioner: low rushing noise, a little hum */
            amb_lp += (((int32_t)(amb_rnd >> 16) - 32768) - amb_lp) >> 5;
            amb_p1 += 11686990u;
            s = (amb_lp >> 3) + (sine(amb_p1) >> 8);
        } else {                                /* the diner: now and then a cup on a saucer, a spoon */
            if (amb_cl == 0u) { amb_env = 30000; amb_ci = 200000000u + (amb_rnd >> 8) % 120000000u; amb_ci2 = amb_ci * 11u / 4u; amb_cl = 70000u + (amb_rnd >> 12) % 200000u; }
            amb_cl--;
            amb_p1 += amb_ci; amb_p2 += amb_ci2;
            s = (int32_t)(((int64_t)(sine(amb_p1) + sine(amb_p2) / 2) * amb_env) >> 19);
            amb_env -= amb_env >> 10;
            amb_lp += (((int32_t)(amb_rnd >> 16) - 32768) - amb_lp) >> 7;
            s += amb_lp >> 6;
        }
        out[2 * i] += s; out[2 * i + 1] += s;
    }
}

/* ---- the roadside's chance things: a tree, a house, a windmill, cattle, a horse, a deer, a radio mast, a water tower, a
 * barn and silo, a dish, standing stones, a round sign, and sculptures (a ring, a stack of blocks, a red needle, a giant
 * chair). One comes by every 20-45 s of road, of the kinds that belong on that road, set back
 * beyond the poles on either side. Silhouettes in the road's own colours. */
enum { RS_TREE, RS_HOUSE, RS_WINDMILL, RS_COW, RS_HORSE, RS_DEER, RS_RING, RS_BLOCKS, RS_NEEDLE,
       RS_MAST, RS_WTOWER, RS_SILO, RS_DISH, RS_STONES, RS_SIGN, RS_CHAIR,
       RS_MAILBOX, RS_BALES, RS_CHAPEL, RS_DEADTREE, RS_LIGHTHOUSE, RS_CUBE, RS_CASSETTE, RS_BED, RS_FLOORLAMP, RS_TV, NRS };
static int rs_odd(uint32_t k)                   /* the strange ones (the rest are what you'd see out of any car window) */
{
    return k == RS_RING || k == RS_BLOCKS || k == RS_NEEDLE || k == RS_STONES || k == RS_CHAIR || k == RS_CUBE || k == RS_CASSETTE
        || k == RS_BED || k == RS_FLOORLAMP || k == RS_TV;
}
/* the animals, side-on, head to the right (mirrored to face the road): X the silhouette, W a light patch */
static const char *const SPR_COW[12] = {
    "...................XX.", "..................XXXX", ".XXXXXXXXXXXXXXXXXXXXX", "XXXXWWWXXXXXXXXXXXXXX.",
    "XXXWWWWXXXXXXWWXXXXXXX", "X.XXWWXXXXXXWWWXX.XXX.", "X.XXXXXXXXXXXXXXX..XX.", "..XXXXXXXXXXXXXXX.....",
    "..XX.XX......XX.XX....", "..XX.XX......XX.XX....", "..XX.XX......XX.XX....", "..XX.XX......XX.XX...."};
static const char *const SPR_HORSE[16] = {
    "................XX....", "...............XXXX...", "..............XXXXXXX.", ".............XXX..XXXX",
    "............XXX....XX.", "...........XXXX.......", "..XXXXXXXXXXXXX.......", ".XXXXXXXXXXXXXXX......",
    "XXXXXXXXXXXXXXXX......", "XXXXXXXXXXXXXXX.......", "X.XXXXXXXXXXXXX.......", "X.XX.XX.....XX.XX.....",
    "..XX..X.....XX..X.....", "..X...X.....X...X.....", "..X...X.....X...X.....", ".XX..XX....XX..XX....."};
static const char *const SPR_DEER[16] = {
    "..........X..X....", "...........XX.X.X.", "............XXXX..", ".............XX...",
    ".............XXX..", "............XXXXX.", "...........XX.....", "..........XX......",
    ".XXXXXXXXXXX......", "XXXXWXXXXXXX......", "XXXXXXXXXXX.......", ".XXXXXXXXXX.......",
    ".X.X.....X.X......", ".X.X.....X.X......", ".X.X.....X.X......", ".X.X.....X.X......"};
static void sprite(const char *const *rows, int32_t h, int32_t w, int32_t x, int32_t yb, int32_t px, int32_t face, uint32_t cx, uint32_t cw)
{
    int32_t r, c, c0;
    for (r = 0; r < h; r++) {
        int32_t y0 = yb - (h - r) * px + 1, y1 = y0 + px - 1;
        for (c = 0; c < w; ) {
            char ch = rows[r][c];
            if (ch == '.') { c++; continue; }
            c0 = c;
            while (c < w && rows[r][c] == ch) c++;
            if (face > 0) add_rect(x + (c0 - w / 2) * px, y0, x + (c - w / 2) * px - 1, y1, ch == 'W' ? cw : cx);
            else add_rect(x + (w / 2 - c) * px, y0, x + (w / 2 - c0) * px - 1, y1, ch == 'W' ? cw : cx);
        }
    }
}
#define NPROP 3u
static uint32_t pr_on[NPROP], pr_kind[NPROP], pr_key[NPROP];
static int32_t pr_u[NPROP], pr_z[NPROP], pr_side[NPROP], pr_off[NPROP];
static void prop(uint32_t kind, int32_t x, int32_t yb, int32_t s, int32_t side, uint32_t key)
{
    int32_t k, w, h, t = at_least1(SC(8, s)), face = -side;   /* face: toward the road */
    switch (kind) {
    case RS_TREE:                                /* a broad tree: a trunk, a round crown lit from the right */
        vbar(x, yb, SC(130, s), SC(16, s), env->dark);
        disc_spans(x, yb - SC(200, s), SC(95 + (int32_t)(key % 30u), s), env->shade, env->dark, 239);
        break;
    case RS_HOUSE: {                             /* a small house: a pitched roof, a door, a lit window */
        w = SC(150, s); h = SC(160, s);
        add_rect(x - w, yb - h, x + w, yb, env->white);
        add_rect(x + face * w * 2 / 3 - (face > 0 ? 0 : w / 3), yb - h, x + face * w * 2 / 3 + (face > 0 ? w / 3 : 0), yb, env->shade);
        for (k = 0; k < 6; k++) {                /* the roof, in steps */
            int32_t rw = w + SC(16, s) - (w + SC(16, s)) * k / 6;
            add_rect(x - rw, yb - h - SC(18, s) * (k + 1), x + rw, yb - h - SC(18, s) * k, env->dark);
        }
        add_rect(x - SC(18, s), yb - SC(90, s), x + SC(18, s), yb, env->dark);
        add_rect(x - w * 2 / 3, yb - SC(120, s), x - w * 2 / 3 + SC(44, s), yb - SC(80, s), (key & 1u) ? env->win : env->dark);
        add_rect(x + w * 2 / 3 - SC(44, s), yb - SC(120, s), x + w * 2 / 3, yb - SC(80, s), (key & 2u) ? env->win : env->dark);
        break;
    }
    case RS_WINDMILL: {                          /* a water-pumping windmill: a tall frame, a wheel of blades, a vane */
        int32_t top = yb - SC(380, s), r = SC(70, s);
        add_rect(x - SC(30, s), yb - t, x + SC(30, s), yb, env->dark);
        for (k = 0; k < 8; k++) {                /* the tower, narrowing */
            int32_t hw = SC(30 - k * 3, s);
            add_rect(x - hw, yb - SC(48 * (k + 1), s), x - hw + t, yb - SC(48 * k, s), env->dark);
            add_rect(x + hw - t, yb - SC(48 * (k + 1), s), x + hw, yb - SC(48 * k, s), env->dark);
        }
        for (k = 0; k < 18; k++) {               /* the blades: a ring of spokes */
            uint32_t ph = (uint32_t)k * (0xFFFFFFFFu / 18u);
            int32_t j;
            for (j = 2; j <= 6; j++) dot(x + asin_(ph + 0x40000000u, r * j / 6), top + asin_(ph, r * j / 6), at_least1(SC(9, s)), env->dark);
        }
        add_rect(x + face * SC(10, s) - (face > 0 ? 0 : SC(50, s)), top - SC(5, s), x + face * SC(10, s) + (face > 0 ? SC(50, s) : 0), top + SC(5, s), env->dark);
        break;
    }
    case RS_COW: sprite(SPR_COW, 12, 22, x, yb, at_least1(SC(4, s)), face, env->dark, env->white); break;   /* about 1.5 m */
    case RS_HORSE: sprite(SPR_HORSE, 16, 22, x, yb, at_least1(SC(4, s)), face, env->dark, env->dark); break;   /* 2 m at the ears */
    case RS_DEER: sprite(SPR_DEER, 16, 18, x, yb, at_least1(SC(4, s)), face, env->dark, env->white); break;
    case RS_RING: {                              /* a great ring on its edge, on a low plinth */
        int32_t r = SC(170, s), cy = yb - SC(40, s) - r, bw = at_least1(SC(26, s));
        add_rect(x - SC(70, s), yb - SC(40, s), x + SC(70, s), yb, env->shade);
        for (k = 0; k < 48; k++) {
            uint32_t ph = (uint32_t)k * (0xFFFFFFFFu / 48u);
            dot(x + asin_(ph + 0x40000000u, r), cy + asin_(ph, r), bw, k < 24 ? env->white : env->shade);
        }
        break;
    }
    case RS_BLOCKS: {                            /* blocks stacked off true, white and shade */
        int32_t y = yb;
        for (k = 0; k < 4; k++) {
            int32_t sz = SC(130 - k * 24, s), ox = SC(((int32_t)((key >> (k * 2)) & 3u) - 1) * 18, s);
            add_rect(x + ox - sz / 2, y - sz, x + ox + sz / 2, y, (k & 1) ? env->shade : env->white);
            add_rect(x + ox + sz / 2 - sz / 5, y - sz, x + ox + sz / 2, y, env->dark);
            y -= sz;
        }
        break;
    }
    case RS_MAST: {                              /* a radio mast: a lattice narrowing upward, red lights */
        int32_t hh = SC(760, s), j;
        for (j = 0; j < 20; j++) {
            int32_t y0 = yb - hh * (j + 1) / 20, y1 = yb - hh * j / 20, hw = SC(44 - j * 2, s);
            add_rect(x - hw, y0, x - hw + t / 2, y1, env->dark); add_rect(x + hw - t / 2, y0, x + hw, y1, env->dark);
            if (j % 2 == 0) add_rect(x - hw, y0, x + hw, y0 + at_least1(t / 3), env->dark);
        }
        disc_spans(x, yb - hh, at_least1(SC(10, s)), env->awning, env->awning, 239);
        disc_spans(x, yb - hh / 2, at_least1(SC(8, s)), env->awning, env->awning, 239);
        break;
    }
    case RS_WTOWER: {                            /* a water tower: legs, a tank, a pointed roof */
        int32_t top = yb - SC(300, s), tw = SC(84, s), th = SC(110, s), j;
        for (j = 0; j < 8; j++) {
            int32_t y0 = yb - SC(300, s) * (j + 1) / 8, y1 = yb - SC(300, s) * j / 8, o = SC(70 - j * 3, s);
            add_rect(x - o, y0, x - o + t / 2, y1, env->dark); add_rect(x + o - t / 2, y0, x + o, y1, env->dark);
        }
        add_rect(x - SC(64, s), yb - SC(150, s), x + SC(64, s), yb - SC(150, s) + at_least1(t / 2), env->dark);
        add_rect(x - tw, top - th, x + tw, top, env->white);
        add_rect(x + tw * 2 / 3, top - th, x + tw, top, env->shade);
        add_rect(x - tw, top - th / 2, x + tw, top - th / 2 + at_least1(t / 2), env->dark);
        for (j = 0; j < 5; j++) { int32_t rw = tw + SC(8, s) - (tw + SC(8, s)) * j / 5; add_rect(x - rw, top - th - SC(14, s) * (j + 1), x + rw, top - th - SC(14, s) * j, env->dark); }
        break;
    }
    case RS_SILO: {                              /* a red barn and a tall silo */
        int32_t bx0 = x - SC(140, s), bx1 = x + SC(40, s), bh = SC(150, s), j;
        add_rect(bx0, yb - bh, bx1, yb, env->awning);
        for (j = 0; j < 6; j++) { int32_t rw = (bx1 - bx0) / 2 + SC(10, s) - ((bx1 - bx0) / 2 + SC(10, s)) * j / 6, cx = (bx0 + bx1) / 2;
                                  add_rect(cx - rw, yb - bh - SC(16, s) * (j + 1), cx + rw, yb - bh - SC(16, s) * j, env->dark); }
        add_rect((bx0 + bx1) / 2 - SC(30, s), yb - SC(100, s), (bx0 + bx1) / 2 + SC(30, s), yb, env->white);
        add_rect((bx0 + bx1) / 2 - SC(24, s), yb - SC(94, s), (bx0 + bx1) / 2 + SC(24, s), yb, env->dark);
        add_rect(x + SC(60, s), yb - SC(340, s), x + SC(124, s), yb, env->white);
        add_rect(x + SC(108, s), yb - SC(340, s), x + SC(124, s), yb, env->shade);
        disc_spans(x + SC(92, s), yb - SC(340, s), SC(32, s), env->white, env->shade, yb - SC(340, s));
        break;
    }
    case RS_DISH:                                /* a dish, turned up to the sky */
        vbar(x, yb, SC(150, s), SC(16, s), env->dark);
        add_rect(x - SC(40, s), yb - t, x + SC(40, s), yb, env->dark);
        disc_spans(x, yb - SC(220, s), SC(96, s), env->white, env->shade, 239);
        add_rect(imin(x, x + face * SC(80, s)), yb - SC(226, s), imax(x, x + face * SC(80, s)), yb - SC(220, s), env->dark);
        disc_spans(x + face * SC(80, s), yb - SC(223, s), at_least1(SC(10, s)), env->dark, env->dark, 239);
        break;
    case RS_STONES: {                            /* standing stones, one pair capped */
        static const int16_t OX[5] = {-170, -95, -20, 55, 140}, HT[5] = {140, 190, 120, 196, 150};
        for (k = 0; k < 5; k++) {
            int32_t hh = SC(HT[k] - (int32_t)((key >> k) & 3u) * 12, s);
            add_rect(x + SC(OX[k], s) - SC(20, s), yb - hh, x + SC(OX[k], s) + SC(20, s), yb, (k & 1) ? env->shade : env->dark);
        }
        add_rect(x + SC(OX[1], s) - SC(26, s), yb - SC(214, s), x + SC(OX[3], s) + SC(26, s), yb - SC(190, s), env->dark);
        break;
    }
    case RS_SIGN:                                /* a round sign on a post: a red ring, a bar */
        vbar(x, yb, SC(170, s), SC(8, s), env->dark);
        disc_spans(x, yb - SC(200, s), SC(36, s), env->awning, env->awning, 239);
        disc_spans(x, yb - SC(200, s), SC(26, s), env->white, env->white, 239);
        add_rect(x - SC(18, s), yb - SC(205, s), x + SC(18, s), yb - SC(195, s), env->dark);
        break;
    case RS_CHAIR:                               /* a chair as tall as a house, empty, facing the road */
        add_rect(x - SC(80, s), yb - SC(430, s), x + SC(80, s), yb - SC(200, s), env->shade);     /* its back */
        add_rect(x - SC(64, s), yb - SC(414, s), x + SC(64, s), yb - SC(390, s), env->white);     /* the top rail */
        add_rect(x - SC(80, s), yb - SC(430, s), x - SC(64, s), yb - SC(200, s), env->dark); add_rect(x + SC(64, s), yb - SC(430, s), x + SC(80, s), yb - SC(200, s), env->dark);
        add_rect(x - SC(92, s), yb - SC(206, s), x + SC(92, s), yb - SC(178, s), env->white);     /* the seat */
        add_rect(x - SC(88, s), yb - SC(178, s), x - SC(70, s), yb, env->dark); add_rect(x + SC(70, s), yb - SC(178, s), x + SC(88, s), yb, env->dark);
        break;
    case RS_MAILBOX:                             /* a mailbox on a post, its flag up */
        vbar(x, yb, SC(100, s), SC(8, s), env->dark);
        add_rect(x - SC(22, s), yb - SC(126, s), x + SC(22, s), yb - SC(100, s), env->white);
        add_rect(x + face * SC(22, s) - (face > 0 ? 0 : SC(4, s)), yb - SC(140, s), x + face * SC(22, s) + (face > 0 ? SC(4, s) : 0), yb - SC(112, s), env->awning);
        break;
    case RS_BALES:                               /* round hay bales, three in a row */
        for (k = -1; k <= 1; k++) {
            disc_spans(x + k * SC(90, s), yb - SC(40, s), SC(40, s), env->win, env->shade, yb);
            disc_spans(x + k * SC(90, s) + face * SC(10, s), yb - SC(40, s), SC(14, s), env->shade, env->shade, yb);
        }
        break;
    case RS_CHAPEL: {                            /* a small white chapel, a spire, a round window */
        w = SC(70, s); h = SC(130, s);
        add_rect(x - w, yb - h, x + w, yb, env->white);
        for (k = 0; k < 6; k++) { int32_t rw = w + SC(10, s) - (w + SC(10, s)) * k / 6; add_rect(x - rw, yb - h - SC(14, s) * (k + 1), x + rw, yb - h - SC(14, s) * k, env->dark); }
        for (k = 0; k < 8; k++) add_rect(x - SC(16 - k * 2, s), yb - h - SC(84 + 30 * (k + 1), s), x + SC(16 - k * 2, s), yb - h - SC(84 + 30 * k, s), env->dark);
        add_rect(x - SC(16, s), yb - SC(70, s), x + SC(16, s), yb, env->dark);
        disc_spans(x, yb - SC(100, s), at_least1(SC(14, s)), env->win, env->win, 239);
        break;
    }
    case RS_DEADTREE: {                          /* a dead tree: a bare trunk, branches reaching */
        int32_t j, b;
        vbar(x, yb, SC(230, s), SC(16, s), env->dark);
        for (b = 0; b < 5; b++) {
            uint32_t ph = 0xA0000000u + (uint32_t)b * 0x0C000000u + (key & 7u) * 0x01000000u;
            int32_t by = yb - SC(110 + b * 26, s);
            for (j = 1; j <= 7; j++) dot(x + asin_(ph + 0x40000000u, SC(14 * j, s)) * (b & 1 ? -1 : 1), by + asin_(ph, SC(14 * j, s)), at_least1(SC(7 - j / 2, s)), env->dark);
        }
        break;
    }
    case RS_LIGHTHOUSE: {                        /* a lighthouse: banded red and white, its light */
        int32_t j, hh = SC(700, s);
        for (j = 0; j < 7; j++) {
            int32_t wj = SC(46 - j * 3, s);
            add_rect(x - wj, yb - hh * (j + 1) / 7, x + wj, yb - hh * j / 7, (j & 1) ? env->white : env->awning);
        }
        add_rect(x - SC(30, s), yb - hh - SC(50, s), x + SC(30, s), yb - hh, env->win);
        for (j = 0; j < 4; j++) add_rect(x - SC(34 - j * 9, s), yb - hh - SC(50 + 12 * (j + 1), s), x + SC(34 - j * 9, s), yb - hh - SC(50 + 12 * j, s), env->dark);
        break;
    }
    case RS_CUBE: {                              /* a cube, hanging in the air above the field */
        int32_t sz = SC(120, s), fl = yb - SC(160, s), dd = SC(36, s);
        add_rect(x - sz / 2, fl - sz, x + sz / 2, fl, env->white);
        for (k = 0; k < 6; k++) {                /* its side and top, in steps */
            add_rect(x + sz / 2 + dd * k / 6, fl - sz - dd * k / 6, x + sz / 2 + dd * (k + 1) / 6, fl - dd * k / 6, env->shade);
            add_rect(x - sz / 2 + dd * k / 6, fl - sz - dd * (k + 1) / 6, x + sz / 2 + dd * k / 6, fl - sz - dd * k / 6, env->white);
        }
        break;
    }
    case RS_CASSETTE: {                          /* a cassette as big as a barn, standing on its edge */
        w = SC(170, s); h = SC(210, s);
        add_rect(x - w, yb - h, x + w, yb, env->dark);
        add_rect(x - w + SC(16, s), yb - h + SC(16, s), x + w - SC(16, s), yb - h + SC(70, s), env->white);   /* the label */
        add_rect(x - w + SC(30, s), yb - h + SC(40, s), x + SC(40, s), yb - h + SC(44, s), env->awning);
        disc_spans(x - SC(70, s), yb - SC(80, s), SC(34, s), env->white, env->white, 239); disc_spans(x - SC(70, s), yb - SC(80, s), SC(14, s), env->dark, env->dark, 239);
        disc_spans(x + SC(70, s), yb - SC(80, s), SC(34, s), env->white, env->white, 239); disc_spans(x + SC(70, s), yb - SC(80, s), SC(14, s), env->dark, env->dark, 239);
        add_rect(x - SC(36, s), yb - SC(96, s), x + SC(36, s), yb - SC(64, s), env->shade);   /* the window, the tape across it */
        break;
    }
    case RS_BED: {                               /* a made bed out in the open */
        w = SC(120, s);
        add_rect(x - w, yb - SC(70, s), x + w, yb - SC(40, s), env->white);
        add_rect(x - w + SC(70, s), yb - SC(74, s), x + w, yb - SC(40, s), env->awning);   /* the blanket */
        add_rect(x - w + SC(10, s), yb - SC(84, s), x - w + SC(56, s), yb - SC(70, s), env->white);   /* the pillow */
        add_rect(x - w - SC(12, s), yb - SC(130, s), x - w, yb, env->dark);   /* the headboard */
        add_rect(x + w - SC(10, s), yb - SC(40, s), x + w, yb, env->dark); add_rect(x - w, yb - SC(40, s), x - w + SC(10, s), yb, env->dark);
        break;
    }
    case RS_FLOORLAMP:                           /* a floor lamp as tall as a house, lit */
        disc_spans(x, yb - SC(10, s), SC(50, s), env->dark, env->dark, yb);
        vbar(x, yb, SC(560, s), SC(10, s), env->dark);
        for (k = 0; k < 6; k++) { int32_t rw = SC(50 + k * 12, s); add_rect(x - rw, yb - SC(680 - 20 * k, s), x + rw, yb - SC(660 - 20 * k, s), env->win); }
        break;
    case RS_TV: {                                /* an old television in the grass, showing the sky */
        w = SC(90, s); h = SC(130, s);
        add_rect(x - w, yb - h, x + w, yb, env->dark);
        add_rect(x - w + SC(12, s), yb - h + SC(12, s), x + w - SC(34, s), yb - SC(14, s), MAT_SKY1);
        add_rect(x - w + SC(12, s), yb - SC(50, s), x + w - SC(34, s), yb - SC(14, s), MAT_SKY2);
        disc_spans(x + SC(10, s), yb - SC(80, s), at_least1(SC(14, s)), MAT_SUN, MAT_SUN, 239);
        add_rect(x + w - SC(24, s), yb - h + SC(20, s), x + w - SC(12, s), yb - h + SC(32, s), env->white);
        { int32_t j; for (j = 1; j <= 6; j++) { dot(x - SC(8 * j, s), yb - h - SC(14 * j, s), at_least1(SC(5, s)), env->dark); dot(x + SC(8 * j, s), yb - h - SC(14 * j, s), at_least1(SC(5, s)), env->dark); } }
        break;
    }
    default:                                     /* a red needle with a ball, very tall */
        add_rect(x - SC(10, s), yb - SC(620, s), x + SC(10, s), yb, env->awning);
        disc_spans(x, yb - SC(650, s), SC(34, s), env->awning, env->awning, 239);
        add_rect(x - SC(60, s), yb - SC(14, s), x + SC(60, s), yb, env->dark);
        break;
    }
}

static int32_t booth_z;                         /* the telephone's distance (Q8, +256 as the others), 0 = none */
typedef struct { int32_t z; uint8_t line, i; } obj_t;
/* ---- the big trees (drawn here rather than painted into the picture, so a bend carries them with the road) ---- */
static void blob(int32_t cx, int32_t cy, int32_t r, uint32_t c)   /* a round crown, in five bands */
{
    static const uint8_t HW[3] = {64, 56, 34};    /* (each band's half width, /64 of the radius) */
    int32_t j, bh = at_least1(r * 2 / 5);
    if (r < 1) r = 1;
    add_rect(cx - r * HW[0] / 64, cy - bh / 2, cx + r * HW[0] / 64, cy + bh / 2, c);
    for (j = 1; j < 3; j++) {
        int32_t w = r * HW[j] / 64, y0 = cy - bh / 2 - bh * j, y1 = cy + bh / 2 + bh * (j - 1);
        add_rect(cx - w, y0, cx + w, y0 + bh - 1, c); add_rect(cx - w, y1 + 1, cx + w, y1 + bh, c);
    }
}
static void redwood(int32_t x, int32_t yb, int32_t s, int32_t side, uint32_t key)   /* a redwood: a trunk off the top of the screen */
{
    int32_t wb = SC(78, s), wt = SC(56, s), k, top = -2, H = yb - top;
    uint32_t h = hash2(key, 0x8EDu);
    if (H < 2) return;
    add_rect(x - wb * 7 / 8, yb - SC(34, s), x + wb * 7 / 8, yb, MAT_NEAR);   /* the root flare */
    add_rect(x - wb * 5 / 8, yb - SC(70, s), x + wb * 5 / 8, yb - SC(34, s), MAT_NEAR);
    for (k = 0; k < 6; k++) {                   /* the trunk, narrowing as it goes up */
        int32_t w = wb + (wt - wb) * k / 6, y0 = yb - H * (k + 1) / 6, y1 = yb - H * k / 6;
        add_rect(x - w / 2, y0, x + w / 2, y1, MAT_NEAR);
    }
    for (k = -1; k <= 1; k += 2) add_rect(x + k * wb / 5, top, x + k * wb / 5 + at_least1(SC(4, s)) - 1, yb - SC(8, s), MAT_SHADE);   /* bark */
    add_rect(x - side * wb / 2 - (side > 0 ? 0 : at_least1(SC(6, s)) - 1), top, x - side * wb / 2 + (side > 0 ? at_least1(SC(6, s)) - 1 : 0), yb, MAT_ACCENT);   /* the road side, lit */
    for (k = 0; k < 4; k++) {                   /* branches high up, reaching out over the road */
        int32_t y = yb - SC(520 + 150 * k + (int32_t)((h >> (k * 4)) % 60u), s), L = SC(70 + (int32_t)((h >> (k * 3)) % 60u), s), th = at_least1(SC(10, s));
        int32_t xa = x - side * wt / 2, xb = xa - side * L;
        if (y < top) break;
        add_rect(imin(xa, xb), y, imax(xa, xb), y + th, MAT_FAR);
        add_rect(imin(xb, xb - side * L / 3), y + th, imax(xb, xb - side * L / 3), y + 3 * th, MAT_FAR);   /* (its tip drooping) */
    }
}
static void roundtree(int32_t x, int32_t yb, int32_t s, uint32_t col, uint32_t key)   /* a round tree: on the autumn road, full crowns in three colours */
{
    static const uint8_t C3[3] = {MAT_NEAR, MAT_ACCENT, MAT_OBJ4};
    uint32_t h = hash2(key, 0xA07u), c0 = C3[(col + h) % 3u], c1 = C3[(col + h + 1u) % 3u], c2 = C3[(col + h + 2u) % 3u];
    if (env_cur != ENV_AUTUMN) c0 = c1 = c2 = col;   /* (elsewhere - the town's street trees: one green) */
    int32_t r = SC(76 + (int32_t)(h % 20u), s), cy = yb - SC(200, s);
    vbar(x, yb, SC(130, s), SC(12, s), MAT_OBJ);
    blob(x, cy, r, c0);
    blob(x - r * 3 / 5, cy + r / 4, r * 2 / 3, c1); blob(x + r * 3 / 5, cy + r / 5, r * 2 / 3, c0);
    blob(x - r / 5, cy - r / 2, r / 2, c2); blob(x + r / 3, cy + r / 2, r / 3, c1);
}
static void cypress(int32_t x, int32_t yb, int32_t s, uint32_t key)   /* a bald cypress in the swamp: a flared trunk, flat crown, moss, its reflection */
{
    uint32_t h = hash2(key, 0xC1Bu);
    int32_t top = yb - SC(250 + (int32_t)(h % 50u), s), w = SC(9, s), cw = SC(62, s), k;
    add_rect(x - w, yb, x + w, yb + SC(70, s), MAT_SHADE);                       /* its reflection, under it */
    add_rect(x - w * 3, yb - SC(16, s), x + w * 3, yb, MAT_NEAR);                /* the flare */
    add_rect(x - w * 2, yb - SC(40, s), x + w * 2, yb - SC(16, s), MAT_NEAR);
    add_rect(x - w, top, x + w, yb - SC(40, s), MAT_NEAR);
    for (k = -1; k <= 1; k += 2) add_rect(x + k * w * 4, yb - SC(8, s), x + k * w * 4 + at_least1(SC(5, s)) - 1, yb, MAT_NEAR);   /* knees */
    add_rect(x - cw, top - SC(10, s), x + cw * 3 / 4, top + SC(10, s), MAT_NEAR); /* the crown, in flat layers */
    add_rect(x - cw * 3 / 4, top - SC(30, s), x + cw / 2, top - SC(12, s), MAT_NEAR);
    add_rect(x - cw / 3, top - SC(46, s), x + cw / 3, top - SC(30, s), MAT_NEAR);
    for (k = 0; k < 7; k++) {                   /* the moss, hanging from it */
        int32_t mx = x - cw + k * cw * 2 / 7 + SC(6, s), L = SC(20 + (int32_t)((h >> (k * 3)) % 40u), s);
        add_rect(mx, top + SC(10, s), mx + at_least1(SC(4, s)) - 1, top + SC(10, s) + L, MAT_OBJ2);
    }
}
/* ---- the storm's lightning: now and then, a fork down to the horizon, flickering twice ---- */
static uint32_t ltn_t0, ltn_next = 2500u, ltn_x, ltn_h;
static int32_t ltn_flash(void)                  /* the whole view, lit by the strike: a flash, a dip, a second flash */
{
    uint32_t e = fm1_ms - ltn_t0;
    if (env_cur != ENV_STORM || !ltn_t0) return 0;
    return e < 50u ? 170 : e < 120u ? 80 : (e > 190u && e < 240u) ? 130 : (e > 240u && e < 320u) ? 50 : 0;
}
static void lightning_rects(void)
{
    uint32_t e = fm1_ms - ltn_t0, k;
    int32_t x, y, y0 = HZ - 72;
    static uint32_t was_storm;
    if (env_cur != ENV_STORM) { was_storm = 0; return; }
    if (!was_storm) { was_storm = 1; ltn_next = fm1_ms + 800u + hash2(fm1_ms, 5u) % 1000u; ltn_t0 = 0; e = 9999u; }   /* (arriving: the first soon after) */
    if (fm1_ms >= ltn_next) {                   /* the next strike: somewhere along the horizon, 1.5-4.5 s on */
        ltn_t0 = fm1_ms; ltn_h = hash2(fm1_ms, 0x1717u); ltn_x = 30u + ltn_h % 180u;
        if (!thun_wait) { thun_pk = 8000u + (ltn_h >> 4) % 10000u; thun_wait = 44100u * (300u + (ltn_h >> 12) % 1100u) / 1000u; }   /* (its thunder, 0.3-1.4 s on) */
        ltn_next = fm1_ms + 1500u + (ltn_h >> 8) % 3000u; e = 0;
    }
    if (!(e < 120u || (e > 190u && e < 320u) || (e > 400u && e < 450u))) return;   /* (on, off, on, off, a last flicker) */
    x = (int32_t)ltn_x;
    for (k = 0; k < 8; k++) {                   /* the bolt: from high in the cloud down to the horizon, jagged, thick at the top */
        int32_t dx = (int32_t)((ltn_h >> (k * 3)) % 13u) - 6, nx = x + dx, y1 = y0 + 9 * (int32_t)(k + 1), j, wd = k < 3 ? 2 : 1;
        y = y0 + 9 * (int32_t)k;
        for (j = 0; j < 9; j++) add_rect(x + dx * j / 9, y + j, x + dx * j / 9 + wd, y + j, MAT_SUN);
        if (k == 2 || k == 5) {                 /* (branches, forking off sideways) */
            int32_t dir = ((ltn_h >> (k + 9)) & 1u) ? 1 : -1, L = k == 2 ? 14 : 9;
            for (j = 0; j < L; j++) add_rect(nx + dir * j, y1 + j * 2 / 3, nx + dir * j, y1 + j * 2 / 3, MAT_SUN);
        }
        x = nx;
    }
}
static void build_rects(void)
{
    obj_t o[64], t;
    uint32_t n = 0, a, b, li;
    int32_t span = 6 * SPQ8;
    for (li = 0; li < env->nlines; li++)
        for (a = 0; a < (env->lines[li].kind == K_GANTRY ? 1u : env->lines[li].kind == K_TURBINE || env->lines[li].kind == K_CRANE ? 2u : 6u) && n < 63u; a++) {   /* (one gantry a stretch; turbines and cranes, two) */
            int32_t z = ((int32_t)a * SPQ8 + env->lines[li].phase * SPQ8 / 256 - cam) % span;
            if (z < 0) z += span;
            o[n].z = z + 256; o[n].line = (uint8_t)li; o[n].i = (uint8_t)a;
            if (env->lines[li].kind == K_TOWN_B || env->lines[li].kind == K_CITY_B || env->lines[li].kind == K_SHOUSE) o[n].z -= 360;   /* (a building passes later: its side runs on) */
            n++;
        }
    if (booth_z > 256 && booth_z < 8 * SPQ8) { o[n].z = booth_z; o[n].line = 255; o[n].i = 0; n++; }
    for (a = 0; a < 2u; a++) if (lm_on[a] && lm_z[a] > 256 && lm_z[a] < 9 * SPQ8 && n < 64u) { o[n].z = lm_z[a]; o[n].line = 254; o[n].i = (uint8_t)a; n++; }
    for (a = 0; a < NPROP; a++) if (pr_on[a] && pr_z[a] > 256 && pr_z[a] < 9 * SPQ8 && n < 64u) { o[n].z = pr_z[a]; o[n].line = 253; o[n].i = (uint8_t)a; n++; }
    for (a = 1; a < n; a++)                      /* far to near */
        for (b = a; b > 0 && o[b].z > o[b - 1].z; b--) { t = o[b]; o[b] = o[b - 1]; o[b - 1] = t; }
    nrects = 0;
    if (moon_on) moon_rects();                  /* the moon first: behind everything */
    lightning_rects();                          /* (the storm's: far off, behind the roadside) */
    for (a = 0; a < n; a++) {
        int32_t s = o[a].z > 0 ? (int32_t)((256u << 16) / (uint32_t)o[a].z) : (1 << 24), yb = HZ + SC(GROUND, s), x;
        const rline_t *L;
        lane_px = lp_z(o[a].z);
        if (o[a].line == 254) { if (env_cur != ENV_TUNNEL) landmark(lm_kind[o[a].i], s, yb); continue; }   /* (none in the tunnel) */
        if (o[a].line == 253) { uint32_t q = o[a].i; prop(pr_kind[q], VX + pr_side[q] * SC(pr_off[q], s), yb, s, pr_side[q], pr_key[q]); continue; }
        if (o[a].line == 255) {
            booth(s); continue;
        }
        L = &env->lines[o[a].line];
        x = VX + L->side * SC(L->off, s);
        if (L->kind != K_TOWN_B && L->kind != K_CITY_B && L->kind != K_SHOUSE && L->kind != K_GANTRY && L->kind != K_TURBINE && L->kind != K_CRANE
            && L->kind != K_TLIGHT && L->kind != K_REDWOOD && L->kind != K_ROUNDTREE && L->kind != K_CYPRESS
            && (x - lane_px < -8 || x - lane_px > 248)) continue;
        switch (L->kind) {
        case K_POLE: pole(x, yb, s, L->col); break;
        case K_CACTUS: cactus(x, yb, s, L->col); break;
        case K_FENCE: vbar(x, yb, SC(42, s), SC(4, s), L->col); break;
        case K_GUARD: vbar(x, yb, SC(28, s), SC(5, s), L->col); break;
        case K_PALM: palm(x, yb, s, L->col); break;
        case K_PINE: pine(x, yb, s, L->col); break;
        case K_REDWOOD: redwood(x, yb, s, L->side, o[a].line * 16u + o[a].i + (uint32_t)(cam / (6 * SPQ8)) * 131u); break;
        case K_ROUNDTREE: roundtree(x, yb, s, L->col, o[a].line * 16u + o[a].i + (uint32_t)(cam / (6 * SPQ8)) * 131u); break;
        case K_CYPRESS: cypress(x, yb, s, o[a].line * 16u + o[a].i + (uint32_t)(cam / (6 * SPQ8)) * 131u); break;
        case K_MARKER: vbar(x, yb, SC(60, s), SC(2, s), L->col); break;
        case K_LAMP: lamp(x, yb, s, L->side, L->col); break;
        case K_TOWN_B: building(L->side, L->off, o[a].z, o[a].line * 16u + o[a].i, 0, L->col); break;
        case K_CITY_B: building(L->side, L->off, o[a].z, o[a].line * 16u + o[a].i, 1, L->col); break;
        case K_GANTRY: gantry(yb, s, L->col); break;
        case K_SHOUSE: shouse(L->side, L->off, o[a].z, o[a].line * 16u + o[a].i + (uint32_t)(cam / (6 * SPQ8)) * 97u, L->col); break;
        case K_TLIGHT:                          /* the tunnel's ceiling lights, running on ahead */
            add_rect(VX - SC(46, s), yb - SC(470, s), VX + SC(46, s), yb - SC(470, s) + at_least1(SC(9, s)) - 1, L->col);
            break;
        case K_TURBINE: {                       /* a wind turbine: a tall white tower, three blades (each its own angle) */
            int32_t top = yb - SC(1100, s), j, b;
            uint32_t a0 = (o[a].i * 0x2AAAAAAAu + (uint32_t)o[a].line * 0x13579BDFu);
            vbar(x, yb, SC(1100, s), SC(18, s), L->col);
            add_rect(x - SC(10, s), top - SC(16, s), x + SC(34, s), top + SC(8, s), L->col);
            for (b = 0; b < 3; b++) {
                uint32_t ph = a0 + (uint32_t)b * 0x55555555u;
                for (j = 1; j <= 14; j++) dot(x + asin_(ph + 0x40000000u, SC(30 * j, s)), top + asin_(ph, SC(30 * j, s)), at_least1(SC(12 - j / 2, s)), L->col);
            }
            break;
        }
        case K_SNOWPOLE: {                      /* a snow pole: banded red and white */
            int32_t j, h = SC(120, s), w = at_least1(SC(5, s));
            for (j = 0; j < 6; j++) add_rect(x - w / 2, yb - h * (j + 1) / 6, x - w / 2 + w - 1, yb - h * j / 6, (j & 1) ? env->white : L->col);
            break;
        }
        case K_CRANE: {                         /* a harbour crane: an A-frame, the boom out over the water */
            int32_t h = SC(620, s), lg = SC(90, s), bx = x + L->side * SC(520, s), w = at_least1(SC(10, s));
            vbar(x - lg, yb, h, SC(14, s), L->col); vbar(x + lg, yb, h, SC(14, s), L->col);
            add_rect(x - lg, yb - SC(300, s), x + lg, yb - SC(300, s) + w - 1, L->col);
            add_rect(imin(x - L->side * SC(160, s), bx), yb - h - w, imax(x - L->side * SC(160, s), bx), yb - h, L->col);
            add_rect(x - SC(30, s), yb - h - SC(60, s), x + SC(30, s), yb - h - w, env->dark);
            vbar(bx - L->side * SC(30, s), yb - h + SC(260, s), SC(260, s), at_least1(SC(3, s)), env->dark);
            break;
        }
        case K_REFLECT:                         /* a reflector post: dark, its reflector lit */
            vbar(x, yb, SC(64, s), SC(5, s), env->dark);
            add_rect(x - at_least1(SC(4, s)), yb - SC(64, s), x + at_least1(SC(4, s)), yb - SC(52, s), L->col);
            break;
        }
    }
    lane_px = 0;
    if ((env_cur == ENV_RAIN || env_cur == ENV_STORM) && cab_on) {         /* rain on the windscreen: streaks running down and across */
        uint32_t i, t = fm1_ms / 40u;
        for (i = 0; i < 34u; i++) {
            uint32_t h = hash2(i * 7u + 1u, 77u), sp = 3u + h % 4u;
            int32_t x0 = (int32_t)(h >> 8) % 250, y0 = (int32_t)((h >> 16) + t * sp) % 150, k;
            for (k = 0; k < 4; k++) add_rect(x0 - k, y0 + k * 2 + (int32_t)view_dy, x0 - k, y0 + k * 2 + 1 + (int32_t)view_dy, env->white);
        }
    }
}

static void rows_init(void)
{
    int32_t y;
    for (y = HZ + 1; y < 240; y++) row_z[y] = (GROUND << 8) / (y - HZ);
}

/* ======================================================================== text */
static char *put_u(char *p, uint32_t v)
{
    char t[10]; int n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < 10);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}
static char *put_s(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static const felucca_font_t *tfont = 0;         /* the font being measured (narration or dialogue) */
static int32_t tw_n(const char *s, uint32_t n)  /* the width of the first n characters, in that font */
{
    const felucca_font_t *f = tfont ? tfont : &FONT_T;
    int32_t w = 0;
    while (n-- && *s) w += f->adv[glyph(f, (uint8_t)*s++)];
    return w;
}
static void text_n(int32_t x, int32_t y, const char *s, uint32_t n, uint16_t c)
{
    char t[80];
    uint32_t i;
    for (i = 0; i < n && i < 79u && s[i]; i++) t[i] = s[i];
    t[i] = 0;
    cv_text(x, y, &FONT_S, t, c);
}

/* the story band: the lower half of the screen, six lines a page, the choices on the last page */
#define BAND_Y 120
static uint32_t band_lines = 6u;                 /* lines a page: 6 in the band, 4 in the windscreen */
static int32_t band_w = 224;                    /* the text's width */
#define BAND_LINES band_lines
#define C_BAND RGB(24, 22, 34)
#define C_TEXT RGB(238, 228, 210)
#define C_NAME RGB(236, 128, 146)
#define C_PICK RGB(250, 214, 150)
#define C_FAINT RGB(150, 140, 136)
typedef struct { const char *s; uint8_t n, col, page, num, first; } tline_t;   /* col: 0 narration, 1 a name, 2 dialogue; num = choice + 1 */
static tline_t tl[64];
static uint32_t ntl, npage, page_now, ch_sel, band_on, band_dirty;
static uint32_t sub_on, sub_t0;                 /* on the road, in the car: the story as subtitles across the top, a line at a time */

static void tl_push(const char *s, uint32_t n, uint32_t col, uint32_t num, uint32_t first, uint32_t *rows)
{
    if (ntl >= 64u) return;
    if (*rows >= BAND_LINES) { npage++; *rows = 0; }
    tl[ntl].s = s; tl[ntl].n = (uint8_t)n; tl[ntl].col = (uint8_t)col; tl[ntl].page = (uint8_t)npage;
    tl[ntl].num = (uint8_t)num; tl[ntl].first = (uint8_t)first;
    ntl++; (*rows)++;
}
static uint32_t wrap_count(const char *s, int32_t maxw, int emit, uint32_t col, uint32_t num, uint32_t *rows)
{
    uint32_t lines = 0, first = 1;
    tfont = &FONT_N;                            /* the story all in the serif: narration, names, dialogue and the choices */
    while (*s) {
        uint32_t n = 0, cut = 0;
        while (s[n] && tw_n(s, n + 1u) <= maxw) { n++; if (s[n] == ' ' || !s[n]) cut = n; }
        if (!cut) cut = n ? n : 1u;
        if (emit) tl_push(s, cut, col, num, first, rows);
        first = 0; lines++;
        s += cut;
        while (*s == ' ') s++;
    }
    return lines;
}
static void band_build(void)                    /* lay out the scene st_enter decided */
{
    uint32_t i, rows = 0, k, need = 0;
    ntl = 0; npage = 0; page_now = 0; ch_sel = 0;
    for (i = 0; i < sc_nline; i++) {
        const st_item_t *it;
        if (sc_line[i] == 0xFFFFu) { if (rows) { npage++; rows = 0; } continue; }
        it = &ST_ITEM[sc_line[i]];
        if (sub_on && rows) { npage++; rows = 0; }   /* (subtitles: a line at a time) */
        if (it->kind == 1) wrap_count(st_str(ST_CHAR[it->who]), band_w, 1, 1, 0, &rows);
        wrap_count(st_str(it->text), band_w, 1, it->kind == 1 ? 2u : 0u, 0, &rows);
    }
    for (k = 0; k < sc_nch; k++) need += wrap_count(st_str(ST_CHOICE[sc_ch[k]].text), band_w - 20, 0, 0, 0, &rows);
    if (sc_nch && rows && rows + need > BAND_LINES) { npage++; rows = 0; }
    for (k = 0; k < sc_nch; k++) wrap_count(st_str(ST_CHOICE[sc_ch[k]].text), band_w - 20, 1, 0, k + 1u, &rows);
    if (!ntl) tl_push("", 0, 0, 0, 1, &rows);
    npage = tl[ntl - 1].page;
    band_dirty = 1;
}
static void band_strip(uint32_t y0)             /* one 20-row strip of the band into the canvas */
{
    uint32_t i, r = 0;
    int32_t y;
    cv_begin(240, 20, C_BAND);
    if (y0 == BAND_Y) cv_rect(0, 0, 240, 2, RGB(132, 78, 96));
    for (i = 0; i < ntl; i++) {
        const tline_t *t = &tl[i];
        if (t->page != page_now) continue;
        y = 128 + (int32_t)r * 16 - (int32_t)y0;
        r++;
        if (y <= -16 || y >= 20) continue;
        if (t->num) {
            uint32_t sel = t->num - 1u == ch_sel;
            if (t->first && sel) cv_text(8, y, &FONT_S, ">", C_PICK);
            text_n(24, y, t->s, t->n, sel ? C_PICK : C_FAINT);
        } else text_n(8, y, t->s, t->n, t->col ? C_NAME : C_TEXT);
    }
    y = 222 - (int32_t)y0;                      /* more to read */
    if (y > -16 && y < 20 && (page_now < npage || !sc_nch)) cv_text(224, y, &FONT_S, ">", C_FAINT);
}

/* ======================================================================== playing along */
#define KEY_LO 53                               /* F3, the lowest key */
static struct {
    uint32_t armed, on, b0, nbars, tend, held, trk, last_bar;
    int32_t oct;
    uint8_t note_of[27];
} sg;
static uint32_t keys_dirty, led_mask_shown = 0xFFFFFFFFu, led_held_shown;

static int32_t sing_pitch(uint32_t k, const bar_t *b)   /* a key -> a note in key (outside the scale: the chord) */
{
    int32_t p = KEY_LO + (int32_t)k + 12 * sg.oct, pc = pcl(p - (int32_t)b->key), i;
    for (i = 0; i < 7; i++) if (SCALE[b->scale][i] == pc) return p;
    return snap_chord(p, b->mask, 0, b->root);
}
static const bar_t *bar_now(void)
{
    const song_meta_t *m = meta_of(station);
    int32_t b = bar_at(m, eng_tick);
    return &m->bars[b < 0 ? 0 : b];
}
static uint32_t opt_lock = 1, opt_lights = 1, opt_chord, key_glow_on;   /* EDIT's options: notes locked in tune, the keys in key lit,
                                                 * the chord shown (key_glow_on: driving, the lights wanted) */
static void sing_leds(int force)
{
    const bar_t *b = bar_now();
    uint32_t mask = 0, k;
    for (k = 0; k < 27u; k++) if ((b->mask >> pcl(KEY_LO + (int32_t)k)) & 1u) mask |= 1u << k;
    if (!sg.armed && !sg.on) {                  /* driving: the notes in key, lit (if wanted) */
        mask = 0;
        if (key_glow_on) for (k = 0; k < 27u; k++) {
            int32_t pc = pcl(KEY_LO + (int32_t)k - (int32_t)b->key), j;
            for (j = 0; j < 7; j++) if (SCALE[b->scale % 5u][j] == pc) { mask |= 1u << k; break; }
        }
    }
    if (!force && mask == led_mask_shown && sg.held == led_held_shown) return;
    for (k = 0; k < 27u; k++) {
        fm1_led_key_glow(KEY_LED(k), (int)((mask >> k) & 1u));
        fm1_led_key(KEY_LED(k), (int)((sg.held >> k) & 1u));
    }
    if (mask != led_mask_shown || sg.held != led_held_shown) keys_dirty = 1;
    led_mask_shown = mask; led_held_shown = sg.held;
}
static void lp_stop(void);
static void keys_release(void);
static uint32_t lp_st_get(void);
static int sing_arm(void)                       /* from the next bar where the lead plays: 8 bars for you */
{
    if (lp_st_get()) lp_stop();
    const song_meta_t *m = meta_of(station);
    int32_t b = bar_at(m, eng_tick), k, n = 1;
    for (k = b + 1; k < (int32_t)m->nbars && !m->bars[k].lead; k++) {}
    if (k >= (int32_t)m->nbars || b < 0) return 0;
    while (n < 8 && bars_follow(m, k, k + n) && m->bars[k + n].lead) n++;
    sg.b0 = (uint32_t)k; sg.nbars = (uint32_t)n; sg.tend = m->bars[k].tick + (uint32_t)n * BAR;
    sg.trk = (uint32_t)(m->keys_trk ? m->keys_trk : m->lead_trk); sg.held = 0; sg.on = 0; sg.armed = 1;
    sg.oct = fdiv((m->lo + m->hi) / 2 - 66 + 6, 12);
    nrec = 0;
    (void)key_edges();
    sing_leds(1);
    return 1;
}
static void sing_end(void)
{
    const song_meta_t *m = meta_of(station);
    uint32_t k, j, best = 0, bestn = 0, span = sg.nbars > 4u ? sg.nbars - 4u : 0u;
    for (k = 0; k < 27u; k++) if ((sg.held >> k) & 1u) eng_live((int)sg.trk, sg.note_of[k], 0);
    for (k = 0; k < nrec; k++) if (!rec[k].t1) rec[k].t1 = eng_tick;
    eng_mute_trk = -1;
    for (j = 0; j <= span; j++) {               /* the busiest four bars */
        uint32_t w0 = m->bars[sg.b0 + j].tick, c = 0;
        for (k = 0; k < nrec; k++) if (rec[k].t0 + G16 / 2u >= w0 && rec[k].t0 < w0 + 4u * BAR) c++;
        if (c > bestn) { bestn = c; best = j; }
    }
    frag_from(rec, nrec, m->bars[sg.b0 + best].tick, &m->bars[sg.b0 + best], station, 1);
    if (!frag.n) frag_from_song(station, eng_tick);
    frag_push();                                /* into the musical memory */
    sg.armed = sg.on = 0; sg.held = 0;
    sing_leds(1);
}
static void sing_poll(void)
{
    const bar_t *b;
    uint32_t now_keys = keys_down(), pressed = key_edges() | (now_keys & ~sg.held), released = sg.held & ~now_keys, k;
    if (!sg.armed && !sg.on) return;
    if (sg.armed && eng_tick >= meta_of(station)->bars[sg.b0].tick) { sg.armed = 0; sg.on = 1; eng_mute_trk = (int32_t)sg.trk; keys_dirty = 1; }
    if (sg.on && eng_tick >= sg.tend) { sing_end(); return; }
    b = bar_now();
    released &= ~pressed;
    for (k = 0; k < 27u; k++) if ((released >> k) & 1u) {
        uint32_t j;
        eng_live((int)sg.trk, sg.note_of[k], 0);
        for (j = nrec; j-- > 0;) if (rec[j].p == sg.note_of[k] && !rec[j].t1) { rec[j].t1 = eng_tick; break; }
    }
    sg.held &= ~released;
    for (k = 0; k < 27u; k++) if ((pressed >> k) & 1u) {
        int32_t p = sing_pitch(k, b);
        if ((sg.held >> k) & 1u) eng_live((int)sg.trk, sg.note_of[k], 0);
        sg.note_of[k] = (uint8_t)p;
        eng_live((int)sg.trk, p, 100);
        if (nrec < 64u) { rec[nrec].t0 = eng_tick; rec[nrec].t1 = 0; rec[nrec].p = (uint8_t)p; rec[nrec].vel = 100; nrec++; }
        sg.held |= 1u << k;
    }
    if (bar_at(meta_of(station), eng_tick) != (int32_t)sg.last_bar) { sg.last_bar = (uint32_t)bar_at(meta_of(station), eng_tick); sing_leds(1); }
    else sing_leds(0);
}
static void keys_strip(uint32_t y0)             /* the instrument: the 27 keys, the chord marked, held keys lit */
{
    static const uint8_t WHITE[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
    uint32_t k, wi = 0;
    int32_t top = 200 - (int32_t)y0;
    cv_begin(240, 20, RGB(18, 16, 26));
    for (k = 0; k < 27u; k++) {                 /* white keys */
        uint32_t pc = (uint32_t)pcl(KEY_LO + (int32_t)k);
        if (!WHITE[pc]) continue;
        cv_rect((int32_t)wi * 15 + 1, top + 2, 13, 38, (sg.held >> k) & 1u ? C_PICK : RGB(206, 196, 180));
        if ((led_mask_shown >> k) & 1u) cv_rect((int32_t)wi * 15 + 5, top + 31, 5, 5, C_NAME);
        wi++;
    }
    wi = 0;
    for (k = 0; k < 27u; k++) {                 /* black keys, over them */
        uint32_t pc = (uint32_t)pcl(KEY_LO + (int32_t)k);
        if (WHITE[pc]) { wi++; continue; }
        cv_rect((int32_t)wi * 15 - 5, top + 2, 10, 22, (sg.held >> k) & 1u ? C_PICK : RGB(44, 40, 54));
        if ((led_mask_shown >> k) & 1u) cv_rect((int32_t)wi * 15 - 2, top + 16, 4, 4, C_NAME);
    }
    if (sg.armed) cv_rect(0, top, 240, 2, C_FAINT); else cv_rect(0, top, 240, 2, C_PICK);
}

/* ======================================================================== the screen */
static uint32_t fps, sent_pct, perf_on, hud_on;
static char perf_line[40];                      /* (the readout: HOME held) */
static uint32_t batt_low;
static uint32_t usb_powered(void);
static void batt_draw(uint32_t y0)              /* over every screen: LOW BATTERY blinking at the top (1 s on, 1 s off) */
{
    const char *s = "LOW BATTERY";
    int32_t w, x;
    const uint16_t c = RGB(255, 150, 40), dark = RGB(22, 14, 34);
    if (y0 != 0u || perf_on || !batt_low || usb_powered() || !((fm1_ms / 1000u) & 1u)) return;
    w = (int32_t)text_w(&FONT_S, s) + 36;
    x = (240 - w) / 2;
    cv_rect(x, 1, w, 18, c); cv_rect(x + 2, 3, w - 4, 14, dark);   /* (a framed badge) */
    cv_rect(x + 6, 5, 17, 10, c); cv_rect(x + 8, 7, 13, 6, dark);   /* (an empty battery: its case...) */
    cv_rect(x + 23, 8, 2, 4, c);                 /* (...its nub, and a last sliver of charge) */
    cv_rect(x + 9, 8, 3, 4, c);
    cv_text(x + 29, 1, &FONT_S, s, c);
}
static void perf_draw(uint32_t y0)              /* across the top of the screen, over whatever's there */
{
    if (y0 != 0u || !perf_on) return;
    cv_rect(0, 0, 240, 16, RGB(10, 10, 14));
    cv_text(4, 0, &FONT_S, perf_line, au_peak_us > 2900u ? RGB(255, 110, 90) : RGB(110, 236, 222));   /* (red past half the budget) */
}
static char hud_line[64], hud_shown[64], hud_left[24];
static uint16_t hud_ink = RGB(250, 238, 210);    /* the top line's colour (on the title: dark red, to read on its pale sky) */
#define HUD_TITLE_Y0 200u                       /* the title's menu: in the strip at the foot, on the left */
static uint32_t hud_foot;                       /* (the title: the menu goes at the foot) */
static const char *hud_opt[5];
static uint32_t hud_nopt, hud_sel;
static void hud_draw(int32_t x_off, uint32_t y0)
{
    if (hud_foot) {                             /* the title's menu: the one chosen lit, a cream box, the sea's colour in it - in the bold
                                                 * condensed face (was the small one: hard to read), over the two strips at the foot */
        int32_t w[5], tot = 0, gap, x = 10, i, oy = (int32_t)HUD_TITLE_Y0 - (int32_t)y0;
        for (i = 0; i < (int32_t)hud_nopt; i++) { w[i] = (int32_t)text_w(&FONT_M, hud_opt[i]); tot += w[i]; }
        gap = hud_nopt > 1u ? (226 - 10 - tot) / (int32_t)(hud_nopt - 1u) : 0;
        if (gap > 24) gap = 24;
        for (i = 0; i < (int32_t)hud_nopt; i++) {
            if ((uint32_t)i == hud_sel) {
                cv_rect(x - 5 - x_off, 3 + oy, w[i] + 10, 22, RGB(240, 228, 204));
                cv_tmix(x - x_off, 5 + oy, &FONT_M, hud_opt[i], RGB(30, 84, 92), 256);
            } else cv_tmix(x - x_off, 5 + oy, &FONT_M, hud_opt[i], RGB(170, 210, 208), 256);
            x += w[i] + gap;
        }
        return;
    }
    if (hud_left[0]) cv_text(4 - x_off, 2, &FONT_S, hud_left, RGB(250, 238, 210));
    cv_text(236 - (int32_t)text_w(&FONT_S, hud_line) - x_off, 2, &FONT_S, hud_line, hud_ink);
}

#define NSTRIP 12u
static rect_t prev_rects[NRECT];
static uint32_t nprev, full_redraw = 1;
static void span_add(int32_t *x0, int32_t *x1, int32_t a, int32_t b)
{
    if (a < 0) a = 0;
    if (b > 239) b = 239;
    if (a > b) return;
    if (a < *x0) *x0 = a;
    if (b > *x1) *x1 = b;
}
/* ---- the cab (art direction v5): the road seen through the windscreen, the dashboard as the interface ------ */
#define VIEW_DY 44                              /* the window shows the road picture from this row down: the horizon up */
#define C_VFD RGB(110, 236, 222)
static uint16_t cab_sw[16];                     /* the cab's palette, byte-swapped for the panel */
static uint32_t dash_dirty = 1, spd, spd_shown = 999, fuel_shown = 99, tape_shown = 99, keep_shown = 99;
static char vfd_msg[24], vfd_shown[24] = "-";
static uint16_t c_road_txt, c_road_dim;          /* the text's colours, picked against the picture */
static int32_t txt_x = 28, txt_y = 56;
/* the intro: its lines come up one at a time, white on black; with the second page the drive begins, the suburbs
 * coming up out of the dark behind them */
static uint32_t intro_on, intro_show, intro_line_t, intro_page_t, intro_fade_t;
static uint32_t scr_dim = 256;
static uint32_t zone_on;
static uint8_t zone_vx[240], zone_vy[240];      /* how far each column and row is from the road ahead (the edges darken first) */
static void zone_tables(void)
{
    int32_t i, v;
    for (i = 0; i < 240; i++) {
        v = (i < 120 ? 120 - i : i - 119) - 46; v = v < 0 ? 0 : v * 256 / 74; zone_vx[i] = (uint8_t)(v > 230 ? 230 : v);
        v = i < 70 ? (70 - i) * 256 / 70 : i >= CAB_DASH_Y ? 210 : 0; zone_vy[i] = (uint8_t)(v > 230 ? 230 : v);
    }
}
static void zone_strip(uint32_t y0, int32_t x0)  /* this strip: darker the further from the road ahead */
{
    uint32_t x, y;
    if (zone <= 0 || 1) return;                 /* (no longer drawn: the window stays as it is however long you play - the zone
                                                 * keeps only its touch more reverb) */
    for (y = 0; y < cv_h; y++) {
        uint32_t vy = zone_vy[(y0 + y) % 240u];
        for (x = 0; x < cv_w; x++) {
            uint32_t v = zone_vx[(uint32_t)x0 + x], k;
            if (vy > v) v = vy;
            if (!v) continue;
            k = 256u - (uint32_t)zone * v * 9u / 4096u;   /* (subtle: at most about half as dark as it was) */
            cv_px[y * cv_w + x] = swap16(mix565(0, swap16(cv_px[y * cv_w + x]), (int32_t)k));
        }
    }
}                  /* the whole screen dimmed toward black (0..256): the intro's dark */
static void scr_dim_strip(void)                 /* this strip, dimmed (before any text goes over it) */
{
    uint32_t i, n = cv_w * cv_h;
    if (scr_dim >= 256u) return;
    if (!scr_dim) { for (i = 0; i < n; i++) cv_px[i] = 0; return; }
    for (i = 0; i < n; i++) cv_px[i] = swap16(mix565(0, swap16(cv_px[i]), (int32_t)scr_dim));
}
/* a pop-up over the windscreen: a tip (the first drive), or HOME's menu */
enum { POP_NONE, POP_TIP, POP_MENU, POP_FOUND, POP_OPTS };
static uint32_t pop_on, pop_sel, tut_i, tut_off, tut_t, tut_use, tut_notes;
static uint32_t menu_n = 2, keep_view, found_t, opts_paused;         /* HOME's menu: its options (3 on a story run: the keepsakes too); the keepsakes up close */
static int32_t tut_kv[4];                       /* (the knobs turned while a tip is up) */
static const uint8_t TIP_USES[6] = {3, 2, 3, 1, 1, 2};   /* goes at the control before a tip takes itself away */
#define NTIP 6u                                 /* (the knobs: found by playing, no tip) */
static const char *const TIP[NTIP][3] = {
    {"PRESETS: YOUR SPEED", "THE SONG'S BPM FOLLOWS IT", ""},
    {"ALGORITHM: THE STATION", "MORE ARE FOUND ON THE ROAD", ""},
    {"FX: THE MELODY OUT", "THEN PLAY IT ON THE KEYS", ""},
    {"REC: LOOP 4 BARS OF KEYS", "RADIO FLASHES TO COUNT IN", "REC AGAIN TURNS IT OFF"},
    {"NOTES ALWAYS PLAY IN KEY", "THE LIT KEYS ARE IN KEY", "EDIT TO TURN THEM OFF"},
    {"SEQ ENV LFO ARP GLO", "EACH MUTES A PART", ""}};
static void pop_draw(uint32_t y0, int32_t x0)   /* the pop-up's panel, into this strip */
{
    int32_t oy = -(int32_t)y0, ox = -x0, px = 8, py = 62, ph = pop_on == POP_MENU || pop_on == POP_OPTS ? 70 : pop_on == POP_TIP && TIP[tut_i % NTIP][2][0] ? 76 : 60;
    if (y0 + 20u <= (uint32_t)py || y0 >= (uint32_t)(py + ph)) return;
    cv_rect(px + ox, py + oy, 224, ph, RGB(24, 22, 34));
    cv_rect(px + ox, py + oy, 224, 2, RGB(132, 78, 96));
    if (pop_on == POP_OPTS) {                   /* the options: SELECT (or OCT) to move, PLAY to switch, EDIT to close */
        static const char *const NM[3] = {"NOTE LOCK", "KEY LIGHTS", "CHORD"};
        uint32_t k, on[3];
        on[0] = opt_lock; on[1] = opt_lights; on[2] = opt_chord;
        cv_text(px + 10 + ox, py + 8 + oy, &FONT_S, "OPTIONS", RGB(238, 228, 210));
        for (k = 0; k < 3u; k++) {
            uint16_t c = k == pop_sel ? RGB(250, 214, 150) : RGB(150, 140, 136);
            if (k == pop_sel) cv_text(px + 10 + ox, py + 24 + (int32_t)k * 14 + oy, &FONT_S, ">", c);
            cv_text(px + 24 + ox, py + 24 + (int32_t)k * 14 + oy, &FONT_S, NM[k], c);
            cv_text(px + 170 + ox, py + 24 + (int32_t)k * 14 + oy, &FONT_S, on[k] ? "ON" : "OFF", on[k] ? RGB(238, 228, 210) : c);
        }
    } else if (pop_on == POP_FOUND) {           /* a new frequency */
        char t[32], *q = put_s(t, ST_NAME[found_st % NSTATIONS]); q = put_s(q, "  "); put_s(q, ST_FREQ[found_st % NSTATIONS]);
        cv_text(px + 10 + ox, py + 8 + oy, &FONT_S, "NEW FREQUENCY FOUND", RGB(250, 214, 150));
        cv_text(px + 10 + ox, py + 24 + oy, &FONT_S, t, RGB(238, 228, 210));
        cv_text(px + 10 + ox, py + 44 + oy, &FONT_S, "ALGORITHM TO TUNE IN", RGB(150, 140, 136));
    } else if (pop_on == POP_TIP) {
        cv_text(px + 10 + ox, py + 8 + oy, &FONT_S, TIP[tut_i % NTIP][0], RGB(238, 228, 210));
        int32_t fy = TIP[tut_i % NTIP][2][0] ? 60 : 44;   /* (a three-line tip: the panel taller, the footer lower) */
        cv_text(px + 10 + ox, py + 24 + oy, &FONT_S, TIP[tut_i % NTIP][1], RGB(176, 166, 160));
        if (TIP[tut_i % NTIP][2][0]) cv_text(px + 10 + ox, py + 40 + oy, &FONT_S, TIP[tut_i % NTIP][2], RGB(176, 166, 160));
        cv_text(px + 10 + ox, py + fy + oy, &FONT_S, "PLAY", RGB(250, 214, 150));
        cv_text(px + 46 + ox, py + fy + oy, &FONT_S, "OK", RGB(150, 140, 136));
        cv_text(px + 86 + ox, py + fy + oy, &FONT_S, "REC", RGB(250, 214, 150));
        cv_text(px + 116 + ox, py + fy + oy, &FONT_S, "NO MORE TIPS", RGB(150, 140, 136));
    } else {
        uint32_t k;
        static const char *const OPT3[3] = {"KEEP DRIVING", "KEEPSAKES", "MAIN MENU"}, *const OPT2[2] = {"KEEP DRIVING", "MAIN MENU"},
                          *const OPTT[3] = {"KEEP DRIVING", "FOUR TRACK", "MAIN MENU"};
        const char *const *OPT = menu_n == 3u ? (tape_drive ? OPTT : OPT3) : OPT2;
        cv_text(px + 10 + ox, py + 8 + oy, &FONT_S, "MENU", RGB(238, 228, 210));
        for (k = 0; k < menu_n; k++) {
            uint16_t c = k == pop_sel ? RGB(250, 214, 150) : RGB(150, 140, 136);
            if (k == pop_sel) cv_text(px + 10 + ox, py + 24 + (int32_t)k * 14 + oy, &FONT_S, ">", c);
            cv_text(px + 24 + ox, py + 24 + (int32_t)k * 14 + oy, &FONT_S, OPT[k], c);
        }
    }
}              /* where the text sits (the windscreen's sky, or a place's empty space) */

static void cab_init(void) { uint32_t i; for (i = 0; i < 16u; i++) cab_sw[i] = swap16(CAB_PAL[i]); }

static uint16_t c_road_shadow;                  /* the text's shadow: the picture's opposite, so it always reads */
static const felucca_font_t *mixfont = &FONT_T;
static void cv_text_mix1(int32_t x, int32_t y, const char *s, uint32_t n, uint16_t c, int32_t a);
static void cv_text_mix(int32_t x, int32_t y, const char *s, uint32_t n, uint16_t c)   /* text over the picture */
{
    cv_text_mix1(x + 1, y + 1, s, n, c_road_shadow, 150);
    cv_text_mix1(x, y, s, n, c, 256);
}
static void cv_text_mix1(int32_t x, int32_t y, const char *s, uint32_t n, uint16_t c, int32_t a)
{
    const felucca_font_t *f = mixfont;
    for (; n-- && *s; s++) {
        uint32_t gi = glyph(f, (uint8_t)*s), gx, gy, w = f->bw[gi], bpr = (w + 1u) / 2u;
        const uint8_t *gd = f->data + f->off[gi];
        for (gy = 0; gy < f->h; gy++)
            for (gx = 0; gx < w; gx++) {
                uint32_t v = gd[gy * bpr + gx / 2u];
                int32_t px = x - f->pad + (int32_t)gx, py = y + (int32_t)gy + cv_oy;
                v = (gx & 1u) ? (v & 15u) : (v >> 4);
                if (v && (uint32_t)px < cv_w && (uint32_t)py < cv_h) {
                    uint16_t *q = &cv_px[(uint32_t)py * cv_w + (uint32_t)px];
                    *q = swap16(mix565(swap16(*q), c, (int32_t)(v * 17u) * a >> 8));
                }
            }
        x += f->adv[gi];
    }
}

static void seven(int32_t x, int32_t y, int32_t s, const char *str, uint16_t on)   /* seven-segment digits */
{
    static const uint8_t SEGS[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};   /* gfedcba */
    int32_t w = s * 55 / 100, t = s / 8 < 1 ? 1 : s / 8, h = s / 2;
    for (; *str; str++) {
        uint32_t m;
        if (*str == '.') { cv_rect(x - s * 22 / 100, y + s - 2, 2, 2, on); x += 2; continue; }
        if (*str < '0' || *str > '9') { x += w + s * 3 / 10; continue; }
        m = SEGS[*str - '0'];
        if (m & 1u) cv_rect(x, y, w, t, on);
        if (m & 2u) cv_rect(x + w - t, y, t, h, on);
        if (m & 4u) cv_rect(x + w - t, y + h, t, s - h, on);
        if (m & 8u) cv_rect(x, y + s - t, w, t, on);
        if (m & 16u) cv_rect(x, y + h, t, s - h, on);
        if (m & 32u) cv_rect(x, y, t, h, on);
        if (m & 64u) cv_rect(x, y + h - t / 2, w, t, on);
        x += w + s * 3 / 10;
    }
}

static uint16_t mirror_px(int32_t x, int32_t y)  /* the road behind, small and moving away */
{
    int32_t my = y - CAB_MY0, g, cx;
    const uint8_t *gr = bg_idx + (uint32_t)(HZ + 60) * 240u;
    if (my < 7) return pal_now[bg_idx[(uint32_t)(40 + my * 12) * 240u + (uint32_t)(239 - x)]];
    g = my - 6;                                  /* 1..10 rows of ground */
    cx = 120 - g * 16 / 10;
    if (x >= cx - g / 3 - 1 && x <= cx + g / 3 && ((g * 40 + (cam >> 2)) & 63) < 28) return pal_now[env->dash];
    if (x >= 120 - g * 44 / 10 && x <= 120 + g * 22 / 10) return pal_now[gr[VX]];
    return pal_now[gr[18]];
}

enum { G_TITLE, G_SCENE, G_DRIVE, G_CARD, G_FORK };
static uint32_t gmode = G_TITLE;

/* ---- the groovebox: the car radio as an instrument while you drive ------------------------------------------
 * KNOB1 throttle (the song's tempo follows the car), KNOB2 DJ filter, KNOB3 echo, KNOB4 drive. SEQ, ENV, LFO, ARP,
 * GLO bring the drums, bass, pads, rhythm parts and lead in and out (their LEDs: lit = playing). The keys play the
 * song's lead in key; REC records four bars of them and loops them in whatever key is playing. The road adds its own
 * space (echo in the mountains, reverb between the towers, chorus by the sea), stopping is a tape stop, and a new
 * stretch of road lands on the next chorus. */
enum { PT_DRUMS, PT_BASS, PT_PADS, PT_RHYTHM, PT_LEAD };
static const uint8_t MIX_BTN[5] = {BTN_SEQ, BTN_ENV, BTN_LFO, BTN_ARP, BTN_GLO};
static const char *const KNOB_NAME[4] = {"THROTTLE", "FILTER", "ECHO", "DRIVE"};
static uint32_t mix_off, mix_led = 0xFFFFu, cur_st;    /* parts silenced (bits); the song's station (for its parts) */
static int32_t thr = 55, djf, echo = 128, drv;          /* throttle (mph), DJ filter, echo (128 = as it is), drive */
static uint32_t knob_t, knob_k, vfd_kind, vfd_val, vfd_kv = 0xFFFFFFFFu;
static const int16_t ENV_FX[NENV][4] = {                /* per road: reverb, delay, chorus (Q8), reverb floor */
    {110, 100, 256, 0}, {256, 256, 256, 0}, {256, 200, 640, 0}, {220, 720, 256, 40}, {256, 256, 256, 0}, {640, 256, 256, 90}, {520, 300, 256, 80},
    {700, 820, 256, 110},                       /* the canyon: the walls give it back, long */
    {300, 256, 480, 30},                        /* the lake: still air, a little shimmer */
    {200, 520, 380, 20},                        /* the bridge: open water, the echo off the far shore */
    {160, 140, 256, 0},                         /* the suburbs: close, dry */
    {300, 256, 256, 40},                        /* the forest: soft, the trees take the edges off */
    {260, 200, 320, 30},                        /* the rain */
    {900, 620, 256, 150},                       /* the tunnel: everything rings */
    {200, 320, 256, 0},                         /* the wind farm: open */
    {420, 420, 400, 40},                        /* the night highway: wide */
    {200, 256, 256, 0},                         /* the wheat */
    {120, 150, 256, 0},                         /* the snow: hushed */
    {300, 500, 256, 30},                        /* the harbour: off the water */
    {260, 240, 560, 20},                        /* the wooded coast */
    {140, 160, 256, 0},                         /* the painted desert: open, dry */
    {200, 200, 300, 10},                        /* the autumn road: gentle */
    {320, 300, 440, 40},                        /* the lowlands: humid, a shimmer off the water */
    {460, 300, 256, 70},                        /* the redwoods: tall, a cathedral */
    {280, 440, 420, 50},                        /* the aurora road: cold, clear, the sound carrying a long way */
    {300, 240, 300, 40},                        /* the storm plains: the air heavy, the thunder rolling round */
    {180, 200, 256, 0},                         /* the tulip fields: open, flat, bright */
    {420, 380, 256, 60}};                       /* the refinery: hard surfaces, the hum giving it back */
enum { LP_OFF, LP_ARMED, LP_REC, LP_LOOP };
static uint32_t lp_st, lp_t0, lp_cyc, lp_j, lp_last, lp_noff;
static int32_t lp_shift;
static frag_t lp_frag;
static struct { uint32_t t; uint8_t n; } lp_off[16];

static void apply_mutes(void)
{
    uint32_t t, off = 0, m = mix_off | (lp_st >= LP_REC ? 1u << PT_LEAD : 0u), want = gmode == G_DRIVE || tape_on ? mix_off : 0x100u;
    if (tape_on || tape_drive) off = tp_mute_mask();   /* (the tape: four tracks) */
    else if (gmode == G_DRIVE && cur_def)
        for (t = 0; t < cur_def->ntr; t++) { uint32_t r = t < 6u ? CM_ROLE[cur_st % NCM][t] : 9u; if (r < 5u && ((m >> r) & 1u)) off |= 1u << t; }
    eng_trk_off = off;
    if (tape_on || tape_drive) { tp_btn_leds(); mix_led = 0xFFFFu; return; }   /* (the tape's own buttons) */
    if (mix_led != want) {                      /* the buttons' LEDs: lit = playing */
        for (t = 0; t < 5u; t++) fm1_led_key(MIX_BTN[t], (gmode == G_DRIVE || tape_on) && !((mix_off >> t) & 1u) && !(tape_on && t == PT_RHYTHM));
        fm1_led_key(BTN_FX, gmode == G_DRIVE && ((mix_off >> PT_LEAD) & 1u));   /* (FX lit: the lead is yours) */
        mix_led = want;
    }
}
static void groove_fx(void)                     /* the knobs and the road's space, into the engine */
{
    const int16_t *f = ENV_FX[(gmode == G_DRIVE || gmode == G_CARD) ? env_cur % NENV : 1u];
    eng_filter = djf; eng_drive = drv;
    eng_rev = f[0] * echo >> 7; eng_dly = f[1] * echo >> 7; eng_cho = f[2]; eng_rev_floor = f[3] * echo >> 7;
}
static void lp_release(void)
{
    uint32_t i;
    for (i = 0; i < lp_noff; i++) eng_live(keys_trk(), lp_off[i].n, 0);
    lp_noff = 0;
}
static uint32_t lp_st_get(void) { return lp_st; }
static void lp_stop(void) { lp_release(); lp_st = LP_OFF; apply_mutes(); fm1_led_key(BTN_REC, 0); dash_dirty = 1; }
static void lp_rec_button(void)
{
    int32_t b;
    if (lp_st != LP_OFF) { lp_stop(); return; }
    (void)b;
    lp_t0 = (eng_tick / BAR + 2u) * BAR;        /* from the bar after next: a bar (four beats) to count in */
    lp_st = LP_ARMED; lp_last = eng_tick;
    fm1_led_key(BTN_REC, 1); dash_dirty = 1;
}
static void keys_release(void)
{
    uint32_t k;
    for (k = 0; k < 27u; k++) if ((sg.held >> k) & 1u) eng_live(keys_trk(), sg.note_of[k], 0);
    sg.held = 0;
}
static uint32_t zone_act;                       /* how much you've been playing lately (each key 256, fading over seconds) */
static uint32_t key_count;                      /* every key you've played (for the tape: notes over each station) */
static rec_t imp[96];                           /* what you've played on this stretch (its busiest four bars kept at the end) */
static uint32_t nimp;
static int key_shared(uint32_t k, uint32_t held)  /* another held key sounds the same note */
{
    uint32_t j;
    for (j = 0; j < 27u; j++) if (j != k && ((held >> j) & 1u) && sg.note_of[j] == sg.note_of[k]) return 1;
    return 0;
}
static void keys_free(void)                     /* the keys play the song's lead, in key, while you drive */
{
    uint32_t now_keys = keys_down(), pressed = key_edges() | (now_keys & ~sg.held), released = sg.held & ~now_keys, k;
    const bar_t *b = bar_now();
    released &= ~pressed;
    for (k = 0; k < 27u; k++) if ((released >> k) & 1u) {
        uint32_t j;
        if (!key_shared(k, sg.held & ~released)) eng_live(keys_trk(), sg.note_of[k], 0);
        for (j = nimp; j-- > 0;) if (imp[j].p == sg.note_of[k] && !imp[j].t1) { imp[j].t1 = eng_tick; break; }
        for (j = nrec; j-- > 0;) if (rec[j].p == sg.note_of[k] && !rec[j].t1) { rec[j].t1 = eng_tick; break; }
    }
    sg.held &= ~released;
    for (k = 0; k < 27u; k++) if ((pressed >> k) & 1u) {
        int32_t p = opt_lock ? sing_pitch(k, b) : KEY_LO + (int32_t)k + 12 * sg.oct;   /* (note lock off: the keys as they are) */
        if (((sg.held >> k) & 1u) && !key_shared(k, sg.held)) eng_live(keys_trk(), sg.note_of[k], 0);
        sg.note_of[k] = (uint8_t)p;
        eng_live(keys_trk(), p, 100);
        zone_act += 256u;
        key_count++;
        if (nimp >= 96u) { uint32_t q; for (q = 0; q < 48u; q++) imp[q] = imp[q + 48u]; nimp = 48u; }   /* (full: the older half goes) */
        imp[nimp].t0 = eng_tick; imp[nimp].t1 = 0; imp[nimp].p = (uint8_t)p; imp[nimp].vel = 100; nimp++;
        if (lp_st == LP_REC && nrec < 64u) { rec[nrec].t0 = eng_tick; rec[nrec].t1 = 0; rec[nrec].p = (uint8_t)p; rec[nrec].vel = 100; nrec++; }
        sg.held |= 1u << k;
    }
}
static void lp_poll(void)                       /* the looper: four bars recorded, then played round, in key */
{
    uint32_t t = eng_tick, i;
    if (lp_st == LP_OFF) return;
    if (t < lp_last || t > lp_last + BAR) {     /* a new song, or a jump: the loop finds its place again */
        int32_t b = bar_at(cur_meta, t);
        lp_release();
        if (lp_st == LP_ARMED) { lp_t0 = (t / BAR + 2u) * BAR; lp_last = t; return; }   /* (still waiting: counting in again) */
        if (lp_st != LP_LOOP) { lp_stop(); lp_last = t; return; }
        lp_cyc = b >= 0 ? cur_meta->bars[b].tick : t; lp_j = 0;
        while (lp_j < lp_frag.n && lp_cyc + lp_frag.nt[lp_j].st * G16 < t) lp_j++;
    }
    lp_last = t;
    if (lp_st == LP_ARMED && t >= lp_t0) { lp_st = LP_REC; nrec = 0; apply_mutes(); dash_dirty = 1; }
    if (lp_st == LP_REC && t >= lp_t0 + 4u * BAR) {
        int32_t b = bar_at(cur_meta, lp_t0);
        for (i = 0; i < nrec; i++) if (!rec[i].t1) rec[i].t1 = t;
        frag_from(rec, nrec, lp_t0, &cur_meta->bars[b < 0 ? 0 : b], station, 1);
        if (!frag.n) { lp_stop(); return; }
        lp_frag = frag; frag_push();            /* into the musical memory, like a sing-along */
        lp_st = LP_LOOP; lp_cyc = lp_t0 + 4u * BAR; lp_j = 0; dash_dirty = 1;
    }
    if (lp_st != LP_LOOP) return;
    for (i = 0; i < lp_noff;) {                 /* notes ending */
        if (lp_off[i].t <= t) { eng_live(keys_trk(), lp_off[i].n, 0); lp_off[i] = lp_off[--lp_noff]; }
        else i++;
    }
    while (lp_j < lp_frag.n && lp_cyc + lp_frag.nt[lp_j].st * G16 <= t) {   /* notes starting */
        const fnote_t *f = &lp_frag.nt[lp_j];
        const bar_t *br = bar_now();
        int32_t p;
        if (lp_j == 0) {                        /* each time round: the phrase's octave, in this key */
            int32_t sum = 0, mid = (cur_meta->lo + cur_meta->hi) / 2;
            for (i = 0; i < lp_frag.n; i++) sum += from_deg(lp_frag.nt[i].deg, lp_frag.nt[i].acc, br->key, br->scale);
            sum /= (int32_t)lp_frag.n; lp_shift = 0;
            while (sum + lp_shift < mid - 6) lp_shift += 12;
            while (sum + lp_shift > mid + 6) lp_shift -= 12;
        }
        p = from_deg(f->deg, f->acc, br->key, br->scale) + lp_shift;
        if ((f->st & 3u) == 0) p = snap_chord(p, br->mask, 0, br->root);
        eng_live(keys_trk(), p, f->vel ? f->vel : 100);
        if (lp_noff < 16u) { lp_off[lp_noff].t = lp_cyc + (f->st + f->len) * G16 - 12u; lp_off[lp_noff].n = (uint8_t)p; lp_noff++; }
        lp_j++;
    }
    if (lp_j >= lp_frag.n && t >= lp_cyc + 4u * BAR) { lp_cyc += 4u * BAR; lp_j = 0; }
}
/* each piece's level, so the stations sound about as loud as each other: measured over 32 s of each (tools/station_levels.py),
 * on the full range, what a small speaker plays (above 300 Hz) and the upper mids (above 1 kHz), averaged; 256 = as made */
static const uint16_t CM_LVL[NCM] = {165, 278, 386, 209, 150, 256, 256, 220, 407, 590, 256, 256, 349, 256, 256, 340, 256};
static void play_song_after(uint32_t st)
{
    cur_st = st;
    au_lvl = CM_LVL[st % NCM];
    eng_keys_trk = keys_trk();
    sg.oct = fdiv((cur_meta->lo + cur_meta->hi) / 2 - 66 + 6, 12);
    apply_mutes();
}
static void land_on_chorus(void)                /* a new stretch of road: the song jumps to its next chorus or drop */
{
    int32_t b;
    if (sg.armed || sg.on || lp_st == LP_REC || lp_st == LP_ARMED || !cur_meta || cur_phrase == PH_TAPE) return;
    for (b = bar_at(cur_meta, eng_tick) + 2; b >= 2 && b < (int32_t)cur_meta->nbars; b++)
        if (cur_meta->bars[b].lift) { eng_seek_tick = (int32_t)cur_meta->bars[b].tick; return; }
}



static int32_t steer_drawn;                     /* the wheel's turn as last drawn (degrees, + = right) */
static int32_t steer_deg(void) { return curve_px / 3; }
static void wheel_mark(int32_t oy)              /* the wheel (the cab's arc: centre 57,272, radii 77 x 58, 7 thick) */
{
    int32_t d, r;
    steer_drawn = steer_deg();
    for (d = -14; d <= 14; d++) {               /* a band of the rim, 7 degrees wide, at 12 o'clock + the turn */
        uint32_t ph = (uint32_t)(270 * 2 + steer_drawn * 2 + d / 2) * (0xFFFFFFFFu / 720u);   /* (half degrees) */
        int32_t c = sine(ph + 0x40000000u), sn = sine(ph);
        for (r = 0; r < 7; r++) {
            int32_t x = 57 + (77 - r) * c / 32767, y = 272 + (58 - r) * sn / 32767;
            cv_rect(x, y + oy, 1, 1, (d < -12 || d > 12) ? RGB(120, 34, 34) : RGB(200, 54, 54));
        }
    }
}
static void chord_name(const bar_t *b, char *o)   /* the bar's chord as it would be written: "Am7", "Fmaj7", "Gsus4" */
{
    static const char *const NOTE[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    static const struct { uint16_t m; const char *q; } Q[] = {
        {0x895, "M9"}, {0x48D, "m9"}, {0x495, "9"}, {0x891, "M7"}, {0x489, "m7"}, {0x491, "7"}, {0x095, "+9"},
        {0x4A1, "7s4"}, {0x085, "s2"}, {0x0A1, "s4"}, {0x089, "m"}, {0x091, ""}};   /* (short: M7 major seventh, s4 suspended fourth, +9 added ninth) */
    uint32_t rel = 0, i, r = b->root % 12u;
    for (i = 0; i < 12u; i++) if ((b->mask >> ((r + i) % 12u)) & 1u) rel |= 1u << i;
    o = put_s(o, NOTE[r]);
    for (i = 0; i < sizeof Q / sizeof Q[0]; i++) if (rel == Q[i].m) { put_s(o, Q[i].q); return; }
    put_s(o, (rel & 8u) && !(rel & 16u) ? "m" : "");   /* (else: minor or major, by the third) */
}
static void dash_live(uint32_t y0)              /* the dashboard's displays, into a full-width strip at y0 */
{
    int32_t oy = -(int32_t)y0, k;
    char b[8];
    if (y0 + 20u > 210u) wheel_mark(oy);
    if (lp_st == LP_ARMED && eng_tick + BAR >= lp_t0 && eng_tick < lp_t0) {   /* REC's count-in: the radio's face pulses on each of the four beats */
        uint32_t ph = (eng_tick + BAR - lp_t0) % (BAR / 4u), lit = 256u - ph * 256u / (BAR / 4u);
        cv_rect(107, 177 + oy, opt_chord ? 125 : 100, 27, mix565(RGB(8, 8, 8), RGB(60, 150, 140), (int32_t)(lit * lit / 256u)));
    }
    for (k = 0; k < 16; k++)                     /* speedometer */
        if ((uint32_t)k < spd * 16u / 82u) cv_rect(CAB_SEG[k][0] - 1, CAB_SEG[k][1] - 1 + oy, 4, 4, C_VFD);
    b[0] = (char)(spd >= 10u ? '0' + spd / 10u % 10u : ' '); b[1] = (char)('0' + spd % 10u); b[2] = 0;
    seven(40, 188 + oy, 14, b, C_VFD);
    for (k = 0; k < 6; k++)                      /* fuel */
        if (k < ss.num[NV_FUEL] * 6 / 4 + (ss.num[NV_FUEL] > 0)) cv_rect(76 + k * 32 / 10, 200 + oy, 3, 5, RGB(240, 170, 60));
    if (vfd_kind) {                              /* the radio's display: a message, or the station */
        cv_text(111, 178 + oy, &FONT_S, vfd_msg, C_VFD);
        if (vfd_kind == 1u && (sg.on || sg.armed)) {   /* the sing-along: a box per bar */
            int32_t b0 = bar_at(cur_meta, eng_tick) - (int32_t)sg.b0;
            for (k = 0; k < (int32_t)sg.nbars; k++) {
                if (sg.on && k <= b0) cv_rect(112 + k * 11, 197 + oy, 8, 5, C_VFD);
                else { cv_rect(112 + k * 11, 197 + oy, 8, 1, C_VFD); cv_rect(112 + k * 11, 201 + oy, 8, 1, C_VFD); }
            }
        } else if (vfd_kind == 3u || vfd_kind == 4u) {   /* the looper: four boxes */
            for (k = 0; k < 4; k++) {
                if ((uint32_t)k < vfd_val) cv_rect(150 + k * 14, 182 + oy, 10, 6, C_VFD);
                else { cv_rect(150 + k * 14, 182 + oy, 10, 1, C_VFD); cv_rect(150 + k * 14, 187 + oy, 10, 1, C_VFD); }
            }
            if (vfd_kind == 3u) cv_rect(112, 197 + oy, 6, 6, RGB(255, 70, 70));   /* recording */
        } else if (vfd_kind == 5u) {             /* a knob: its setting */
            cv_rect(112, 199 + oy, 90, 1, RGB(40, 90, 90));
            if (knob_k == 1u) {                  /* the filter: from the middle */
                int32_t c = 157, x = 112 + (int32_t)vfd_val * 90 / 100;
                cv_rect(c, 196 + oy, 1, 7, C_VFD);
                cv_rect(x < c ? x : c, 197 + oy, x < c ? c - x : x - c + 1, 5, C_VFD);
            } else cv_rect(112, 197 + oy, (int32_t)vfd_val * 90 / 100 + 1, 5, C_VFD);
        }
    } else if (tape_drive) {
        tp_dash(oy);
    } else {
        cv_text(111, 178 + oy, &FONT_S, ST_NAME[station], C_VFD);
        seven(160, 195 + oy, 9, ST_FREQ[station], C_VFD);
        if (!((mix_off >> PT_LEAD) & 1u) && lp_st_get() < LP_REC)   /* the lights: the song's lead playing (all lit) or not (none) - */
            for (k = 0; k < 5; k++) cv_rect(112 + k * 8, 197 + oy, 6, 5, C_VFD);   /* (the other parts: the device's own button lights) */
    }
    {   /* the presets: a button per station (drawn over the cab's five), the one playing lit */
        int32_t q;
        cv_rect(108, 207 + oy, 100, 7, CAB_PAL[6]);
        if (!tape_drive) for (q = 0; q < (int32_t)NSTATIONS; q++) if ((st_mask >> q) & 1u) cv_rect(109 + q * 10, 208 + oy, 8, 5, q == (int32_t)station ? C_VFD : CAB_PAL[8]);   /* (ten across the display) */
    }
    if (opt_chord && cur_meta) {                 /* the chord, by the radio's display (EDIT: CHORD) */
        char cn[12];
        chord_name(bar_now(), cn);
        const uint16_t AMBER = RGB(255, 178, 70);
        int32_t rn = cn[1] == '#' || cn[1] == 'b' ? 2 : 1;
        char rt[3];
        rt[0] = cn[0]; rt[1] = rn == 2 ? cn[1] : 0; rt[2] = 0;
        cv_rect(206, 172 + oy, 30, 54, RGB(32, 32, 41));        /* the radio, wider: its body carried on over the vent */
        cv_rect(206, 172 + oy, 32, 1, RGB(49, 52, 57));         /* (its light top edge, its right edge, its foot, moved out) */
        cv_rect(236, 172 + oy, 2, 55, RGB(49, 52, 57));
        cv_rect(206, 226 + oy, 32, 1, RGB(49, 52, 57));
        cv_rect(200, 177 + oy, 32, 27, RGB(8, 8, 8));           /* the face, wider */
        cv_rect(206, 207 + oy, 26, 7, CAB_PAL[6]);              /* the preset strip, under it all */
        cv_text(203, 179 + oy, &FONT_S, rt, AMBER);             /* the chord: right after the radio's own words */
        cv_text(203, 193 + oy, &FONT_S, cn + rn, AMBER);
    }
    if (nfrag) {                                 /* the demo tape, in the deck */
        cv_rect(126, 213 + oy, 69, 5, RGB(236, 228, 206)); cv_rect(126, 217 + oy, 69, 1, RGB(200, 190, 170));
        cv_rect(132, 214 + oy, 30, 1, RGB(60, 70, 120));
    }
    if (bit_get(ss.unl, UN_MOTEL_KEY)) {         /* the motel key */
        cv_rect(100, 214 + oy, 1, 6, RGB(200, 196, 180)); cv_rect(97, 220 + oy, 7, 7, RGB(196, 52, 52));
    }
}

static void dim_box(int32_t x, int32_t y, int32_t w, int32_t h, int32_t keep)   /* darken a box of the canvas (its coordinates) */
{
    int32_t i, j;
    for (j = y < 0 ? 0 : y; j < y + h && j < (int32_t)cv_h; j++)
        for (i = x < 0 ? 0 : x; i < x + w && i < (int32_t)cv_w; i++) {
            uint16_t *q = &cv_px[j * (int32_t)cv_w + i];
            *q = swap16(mix565(0, swap16(*q), keep));
        }
}
static void sub_text(uint32_t y0, int32_t x0)   /* subtitles: a band across the top of the glass, the mirror darker under it;
                                                 * the speaker small and red, the line in the serif, the choices below */
{
    uint32_t i, nname = 0, nrow = 0;
    int32_t ox = -x0, oy = -(int32_t)y0, y, h, keep;
    for (i = 0; i < ntl; i++) if (tl[i].page == page_now) { if (tl[i].col == 1u && !tl[i].num) nname++; else nrow++; }
    h = 10 + (int32_t)nname * 12 + (int32_t)nrow * (FONT_N.h + 1);   /* (the story font's own line height) */
    if (h < CAB_MY1 + 2) h = CAB_MY1 + 2;
    if (y0 >= (uint32_t)(3 + h)) return;
    {   /* the band: darker over a light sky */
        uint16_t c = swap16(pal_now[bg_idx[(uint32_t)(VIEW_DY + 10) * 240u + 40u]]);
        int32_t lum = ((c >> 11) * 8 * 3 + ((c >> 5) & 63) * 4 * 6 + (c & 31) * 8) / 10;
        keep = lum > 170 ? 56 : lum > 120 ? 80 : 110;
    }
    dim_box(ox, 3 + oy, 240, h, keep);
    dim_box(CAB_MX0 + ox, CAB_MY0 + oy, CAB_MX1 - CAB_MX0, CAB_MY1 - CAB_MY0, 90);
    c_road_shadow = RGB(0, 0, 0);
    y = 8;
    for (i = 0; i < ntl; i++) {
        const tline_t *t = &tl[i];
        int32_t w;
        if (t->page != page_now) continue;
        if (t->col == 1u && !t->num) {          /* who's speaking */
            tfont = &FONT_S; w = tw_n(t->s, t->n);
            text_n((240 - w) / 2 + ox, y + oy, t->s, t->n, RGB(236, 92, 74));
            y += 12;
        } else if (t->num) {                    /* a choice */
            uint32_t sel = t->num - 1u == ch_sel;
            tfont = mixfont = &FONT_N; w = tw_n(t->s, t->n);
            if (t->first && sel) cv_text_mix((240 - w) / 2 - 12 + ox, y + oy, ">", 1, C_PICK);
            cv_text_mix((240 - w) / 2 + ox, y + oy, t->s, t->n, sel ? C_PICK : RGB(176, 170, 164));
            y += FONT_N.h + 1;
        } else {                                /* the line */
            tfont = mixfont = &FONT_N; w = tw_n(t->s, t->n);
            cv_text_mix((240 - w) / 2 + ox, y + oy, t->s, t->n, RGB(250, 244, 230));
            y += FONT_N.h + 1;
        }
    }
}
static void sky_text(uint32_t y0, int32_t x0)   /* the story, set into the windscreen's sky */
{
    uint32_t i, r = 0;
    int32_t y, x = txt_x - x0;
    uint32_t src = 0, all = 1;
    if (sub_on && !intro_on) { sub_text(y0, x0); return; }
    for (i = 0; i < ntl; i++) {
        const tline_t *t = &tl[i];
        if (t->page != page_now) continue;
        if (t->first) src++;
        if (intro_on && src > intro_show) { all = 0; continue; }   /* (not yet) */
        y = txt_y + (int32_t)r * (FONT_N.h + 1) - (int32_t)y0;
        r++;
        if (y <= -18 || y >= 20) continue;
        if (intro_on) {                          /* the newest line fading up; all of them fading out as the road comes up */
            uint32_t e = fm1_ms - intro_line_t, f = src == intro_show && e < 900u ? e * 256u / 900u : 256u;
            if (intro_fade_t) { uint32_t g = (fm1_ms - intro_fade_t) * 256u / 2400u; f = g >= 256u ? 0u : f * (256u - g) / 256u; }
            mixfont = &FONT_N;
            cv_text_mix1(x + 1, y + 1, t->s, t->n, RGB(0, 0, 0), (int32_t)(f * 150u / 256u));
            cv_text_mix1(x, y, t->s, t->n, RGB(250, 244, 230), (int32_t)f);
            continue;
        }
        mixfont = &FONT_N;
        if (t->num) {
            uint32_t sel = t->num - 1u == ch_sel;
            if (t->first && sel) cv_text_mix(x, y, ">", 1, c_road_txt);
            cv_text_mix(x + 14, y, t->s, t->n, sel ? c_road_txt : c_road_dim);
        } else cv_text_mix(x, y, t->s, t->n, t->col == 1u ? RGB(236, 128, 146) : c_road_txt);
    }
    y = txt_y + (int32_t)r * (FONT_N.h + 1) - (int32_t)y0;  /* more to read */
    mixfont = &FONT_N;
    if (y > -18 && y < 20 && all && !intro_fade_t && (page_now < npage || !sc_nch)) cv_text_mix(x, y, ">", 1, c_road_dim);
}
static void road_text_colours(int light)         /* dark text on a light sky, light on a dark one (-1: look) */
{
    uint16_t s = swap16(pal_now[bg_idx[(uint32_t)(txt_y + (cab_on ? VIEW_DY : 0) + 4) * 240u + (uint32_t)txt_x + 20u]]);
    int32_t lum = ((s >> 11) * 8 * 3 + ((s >> 5) & 63) * 4 * 6 + (s & 31) * 8) / 10;
    if (light < 0) light = lum <= 130;
    c_road_txt = light ? RGB(250, 244, 230) : RGB(28, 24, 28);
    c_road_dim = mix565(c_road_txt, s, 90);
    c_road_shadow = light ? RGB(0, 0, 0) : RGB(255, 252, 244);
}

#if defined(DINGHY_HOST) && defined(SE_COUNT)
unsigned long long se_old, se_new, se_px, se_fr, se_ns;
#include <time.h>
static unsigned long long se_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (unsigned long long)t.tv_sec * 1000000000ull + (unsigned long long)t.tv_nsec; }
static void se_count_report(void)
{
    double fr = (double)(se_fr ? se_fr : 1);
    printf("rect checks: before %llu, now %llu (%.1fx fewer)\n", se_old, se_new, (double)se_old / (double)(se_new ? se_new : 1));
    printf("driving frames %llu: %.0f px sent a frame (%.1f%% of the screen), %.1f us drawing a frame (PC)\n", se_fr,
           (double)se_px / fr, 100.0 * (double)se_px / fr / 57600.0, (double)se_ns / 1000.0 / fr);
}
#endif
static int32_t crv_drawn, crv_prev, sky_drawn, cam_drawn = -1;
static uint32_t crv_moved, sky_moved, cam_moved, steer_chg;
static void keep_draw(uint32_t y0, int32_t ox);
static void cover_draw(uint32_t y0, int32_t ox);
static void shelf_draw(uint32_t y0, int32_t ox);
static void tape_draw(uint32_t y0, int32_t ox);
static void trink_draw(uint32_t y0, int32_t ox);
static void gcard_draw(uint32_t y0, int32_t ox);
static uint32_t gcard_on;
static void pol_draw(uint32_t y0, int32_t ox);
static uint32_t pol_on;                         /* (a story's last page: a Polaroid of the road) */                       /* (a story card up: the journey's, made from its title and keepsake) */
static uint32_t trink_on, trink_sel;            /* (the trinkets up; the one highlighted) */
static uint32_t shelf_on, shelf_cov;            /* (the shelf up; a run's cover up from it) */
static uint32_t cover_on, cover_t0;
static void rep_draw(uint32_t y0, int32_t ox);
static uint32_t cov_t0, cov_tip, cov_rep, cov_rsel, cov_saved_t;   /* (the album's cover: when it came; the knobs' note (1 up, 2 done);
                                                 * the shelf full - which to replace; saved - when) */
static int32_t cov_knob;                        /* (knobs turned choosing which to replace) */            /* (the album's cover: up; when it appeared) */
static void flip_draw(uint32_t y0, int32_t ox);
static uint32_t flip_on;                        /* the cassette card is up */
static void keep_view_draw(uint32_t y0, int32_t ox);
static uint32_t draw_frame(void)                /* returns the pixels sent */
{
    static uint32_t ovl_was = 240, cab_was;
    uint32_t road_text = band_on && ((cab_on && on_road) || intro_on || (!cab_on && bg_id < BG_ENV0 && ARTS[bg_id].tw) || (pol_on && !cab_on));
    static uint16_t sr[NRECT];
    uint32_t nsr;
    uint32_t y0, y, k, sent = 0, hud_dirty, ovl_y0 = (band_on && !road_text) ? BAND_Y : (!cab_on && (sg.armed || sg.on)) ? 200u : 240u;
    int32_t x;
    uint8_t row[240];
    if (ovl_y0 != ovl_was || cab_on != cab_was) { full_redraw = 1; ovl_was = ovl_y0; cab_was = cab_on; }   /* the band, the keys or the cab came or went */
    if (road_text && band_dirty) full_redraw = 1;
    view_dy = cab_on ? VIEW_DY : 0u;
    crv_prev = crv_drawn; crv_moved = curve_px != crv_drawn; crv_drawn = curve_px;   /* (a bend coming or going: the ground moves) */
    cam_moved = cam != cam_drawn || full_redraw; cam_drawn = cam;
    steer_chg = steer_deg() != steer_drawn;      /* (the wheel turned: both its strips) */   /* (the road moved: the dashes and the mirror) */
    sky_moved = sky_px != sky_drawn; sky_drawn = sky_px;       /* (going round: the sky slides) */
    if (bg_live) build_rects(); else { nrects = 0; if (bg_id < BG_ENV0) anim_rects(bg_id); }   /* a picture's moving part */
    hud_dirty = full_redraw || !eng_streq(hud_line, hud_shown);
    for (y0 = 0; y0 < 240u; y0 += 20u) {
        int32_t x0 = 240, x1 = -1, w, yb = (int32_t)y0 + 19;
        if (y0 >= ovl_y0) {                     /* the story band or the instrument */
            if (!(full_redraw || (band_on ? band_dirty : keys_dirty))) continue;
            if (band_on) band_strip(y0); else keys_strip(y0);
            cv_blit(0, y0);
            sent += 240u * 20u;
            continue;
        }
        if (cab_on && y0 >= CAB_DASH_Y) {       /* the dashboard: only when something on it changes */
            if (!(full_redraw || dash_dirty || (y0 + 20u > 210u && steer_chg))) continue;
            cv_begin(240, 20, C_BLACK);
            for (y = y0; y < y0 + 20u; y++) {
                uint16_t *d = cv_px + (y - y0) * 240u;
                for (k = CAB_OFF[y]; k < CAB_OFF[y + 1]; k += 3u) {
                    uint32_t a = CAB_RUNS[k], n = CAB_RUNS[k + 1], c = cab_sw[CAB_RUNS[k + 2]];
                    while (n--) d[a++] = (uint16_t)c;
                }
            }
            dash_live(y0);
            keep_draw(y0, 0);
            zone_strip(y0, 0);
            scr_dim_strip();
            if (keep_view) keep_view_draw(y0, 0);
            cv_blit(0, y0);
            sent += 240u * 20u;
            continue;
        }
        /* What changed in this strip, in 8-pixel columns: what moved (where it is and where it was; a rectangle
         * that hasn't moved is skipped), the dashes and the mirror if the road moved, and every row whose bend
         * shift changed. Then each run of changed columns is drawn and sent by itself (a gap under 24 pixels is
         * sent too: a send costs more than a few pixels), so the road between two moving verges stays put. */
        {
            uint8_t col[30];
            int32_t c, run0, nruns = 0, rx0[8], rx1[8];
            uint32_t all = full_redraw || ((perf_on || batt_low) && y0 == 0u) || ((gmode == G_TITLE ? y0 == HUD_TITLE_Y0 || y0 == HUD_TITLE_Y0 + 20u : y0 == 0u) && hud_dirty) || (sky_moved && bg_live && (int32_t)y0 + (int32_t)view_dy <= HZ);
            memset(col, 0, sizeof col);
#define COLS(a, b) do { int32_t a_ = (a) < 0 ? 0 : (a), b_ = (b) > 239 ? 239 : (b), q_; for (q_ = a_ >> 3; q_ <= b_ >> 3 && a_ <= b_; q_++) col[q_] = 1; } while (0)
            if (!all && crv_moved && bg_live && yb + (int32_t)view_dy > HZ) {   /* the bend eased: only rows whose shift moved */
                int32_t yyb;
                for (yyb = (int32_t)y0; yyb <= yb && !all; yyb++) {
                    int32_t gg = yyb + (int32_t)view_dy - HZ;
                    if (gg > 0 && crv_gc(curve_px, gg) != crv_gc(crv_prev, gg)) all = 1;
                }
            }
            if (all) COLS(0, 239);
            else if (bg_live || nrects || nprev) {
                int32_t gb = bg_live ? yb + (int32_t)view_dy - HZ : 0;
                for (k = 0; k < nrects; k++)
                    if (rects[k].y1 >= (int32_t)y0 && rects[k].y0 <= yb) {
                        if (k < nprev && rects[k].x0 == prev_rects[k].x0 && rects[k].x1 == prev_rects[k].x1 && rects[k].y0 == prev_rects[k].y0
                            && rects[k].y1 == prev_rects[k].y1 && rects[k].c == prev_rects[k].c) continue;   /* (still) */
                        COLS(rects[k].x0, rects[k].x1);
                    }
                for (k = 0; k < nprev; k++)
                    if (prev_rects[k].y1 >= (int32_t)y0 && prev_rects[k].y0 <= yb) {
                        if (k < nrects && rects[k].x0 == prev_rects[k].x0 && rects[k].x1 == prev_rects[k].x1 && rects[k].y0 == prev_rects[k].y0
                            && rects[k].y1 == prev_rects[k].y1 && rects[k].c == prev_rects[k].c) continue;
                        COLS(prev_rects[k].x0, prev_rects[k].x1);
                    }
                if (gb > 0 && cam_moved) {          /* the dashes, at their widest in this strip; the bend from its top row to its bottom */
                    int32_t gt = gb - 19 < 1 ? 1 : gb - 19;
                    int32_t hw = ((((24 * 256) / 10) * gb) / GROUND + 128) >> 8, cx = 0;
                    int32_t sha = (cab_on ? LANE * gb / GROUND : 0) - crv_g(gb), shb = (cab_on ? LANE * gt / GROUND : 0) - crv_g(gt);
                    if (env->lanes > 1u) cx = (256 + 118 * 256 * gb / GROUND) * (int32_t)env->width_q8 >> 17;
                    COLS(VX - imax(sha, shb) - cx - hw, VX - imin(sha, shb) + cx + hw);
                }
                if (cab_on && cam_moved && (int32_t)y0 < CAB_MY1 && yb >= CAB_MY0) COLS(CAB_MX0, CAB_MX1 - 1);   /* the mirror moves too */
            }
#undef COLS
            for (c = 0; c < 30; ) {                 /* the runs, small gaps bridged */
                int32_t e;
                if (!col[c]) { c++; continue; }
                run0 = c; e = c;
                while (c < 30) {
                    if (col[c]) { e = c; c++; continue; }
                    if (c + 2 < 30 && (col[c + 1] || col[c + 2])) { c++; continue; }
                    if (c + 1 < 30 && col[c + 1]) { c++; continue; }
                    break;
                }
                if (nruns < 8) { rx0[nruns] = run0 * 8; rx1[nruns] = e * 8 + 7; nruns++; }
                else rx1[nruns - 1] = e * 8 + 7;
            }
            for (c = 0; c < nruns; c++) {
                x0 = rx0[c]; x1 = rx1[c];
        nsr = 0;                                /* this run's rectangles (rows look only at these) */
        for (k = 0; k < nrects; k++) if (rects[k].y1 >= (int32_t)y0 && rects[k].y0 <= yb && rects[k].x1 >= x0 && rects[k].x0 <= x1) sr[nsr++] = (uint16_t)k;
#if defined(DINGHY_HOST) && defined(SE_COUNT)
        { extern unsigned long long se_old, se_new; se_old += 20ull * nrects; se_new += nrects + 20ull * nsr; }
#endif
        w = x1 - x0 + 1;
        cv_begin((uint32_t)w, 20, C_BLACK);     /* (waits for the last strip to finish going out) */
        for (y = y0; y < y0 + 20u; y++) {
            uint16_t *d = cv_px + (y - y0) * (uint32_t)w;
            uint32_t yy = y + view_dy > 239u ? 239u : y + view_dy;
            int32_t g = (int32_t)yy - HZ, sh = g > 0 && bg_live ? (cab_on ? LANE * g / GROUND : 0) - crv_g(g) : 0;   /* (a picture: no bend) */
            const uint8_t *bgr = bg_idx + yy * 240u;
            if (g <= 0 && sky_px && bg_live && env_cur != ENV_CANYON && env_cur != ENV_TUNNEL) {   /* the sky, slid round by the bend (mirrored past its edge: no seam;
                                                 * not in the canyon, whose walls are near) */
                int32_t m = (x0 + sky_px) % 480;
                for (x = x0; x <= x1; x++) { row[x] = bgr[m < 240 ? m : 479 - m]; if (++m == 480) m = 0; }
            } else for (x = x0; x <= x1; x++) { int32_t sx = x + sh; row[x] = bgr[sx > 239 ? 239 : sx < 0 ? 0 : sx]; }   /* (the right-hand lane; the bend) */
            if (bg_live && g > 0) {             /* the dashes, moving toward us (two lanes in the city) */
                int32_t v = ((row_z[yy] + cam) >> 1) & 255;
                if (v < 115 && g * 100 > 3 * GROUND) {
                    int32_t hw = ((((24 * 256) / 10) * g) / GROUND + 128) >> 8, l, cx;
                    for (l = 0; l < (int32_t)env->lanes; l++) {
                        cx = env->lanes == 1u ? VX : VX + (l ? 1 : -1) * ((256 + 118 * 256 * g / GROUND) * (int32_t)env->width_q8 >> 17);
                        cx -= sh;
                        for (x = cx - hw; x <= cx + hw; x++) if (x >= x0 && x <= x1) row[x] = env->lanes == 1u ? env->dash : env->white;
                    }
                }
            }
            for (k = 0; k < nsr; k++) {         /* the roadside, far to near */
                const rect_t *r = &rects[sr[k]];
                if ((int32_t)y >= r->y0 && (int32_t)y <= r->y1) {
                    int32_t a = r->x0 < x0 ? x0 : r->x0, b = r->x1 > x1 ? x1 : r->x1;
                    for (x = a; x <= b; x++) row[x] = r->c;
                }
            }
            if (bg_npal > 1u) {                 /* a road: some colours are drawn as two, in dots or lines */
                for (x = x0; x <= x1; x++) {
                    uint32_t m = row[x], k = pat_k[m];
                    if (k) {
                        uint32_t on = k == 1u ? ((x & 3) == 1 && (y & 3) == 1) || ((x & 3) == 3 && (y & 3) == 3)
                                    : k == 2u ? ((x + (int32_t)y) & 3) == 0 : ((x & 3) == 1 && (y & 7) == 1);
                        if (!on) m = pat_b[m];
                    }
                    d[x - x0] = pal_now[m];
                }
            } else for (x = x0; x <= x1; x++) d[x - x0] = pal_now[row[x]];
            if (cab_on) {                       /* the mirror, then the frame around the glass */
                if ((int32_t)y >= CAB_MY0 && (int32_t)y < CAB_MY1)
                    for (x = x0 > CAB_MX0 ? x0 : CAB_MX0; x <= x1 && x < CAB_MX1; x++) d[x - x0] = mirror_px(x, (int32_t)y);
                for (k = CAB_OFF[y]; k < CAB_OFF[y + 1]; k += 3u) {
                    int32_t a = CAB_RUNS[k], b = a + CAB_RUNS[k + 1] - 1;
                    uint16_t c = cab_sw[CAB_RUNS[k + 2]];
                    if (a < x0) a = x0;
                    if (b > x1) b = x1;
                    for (x = a; x <= b; x++) d[x - x0] = c;
                }
            }
        }
        if ((gmode == G_TITLE ? y0 == HUD_TITLE_Y0 || y0 == HUD_TITLE_Y0 + 20u : y0 == 0u) && hud_on) hud_draw(x0, y0);
        if (cab_on) keep_draw(y0, -x0);         /* (their tops, over the glass) */
        zone_strip(y0, x0);
        scr_dim_strip();
        if (flip_on) flip_draw(y0, -x0);
        if (cover_on && cov_rep) rep_draw(y0, -x0);
        else if (cover_on || (shelf_on && shelf_cov)) cover_draw(y0, -x0);
        else if (gcard_on) gcard_draw(y0, -x0);
        else if (pol_on) pol_draw(y0, -x0);
        else if (tape_on) tape_draw(y0, -x0);
        else if (title_pop && gmode == G_TITLE) title_pop_draw(y0, -x0);
        else if (shelf_on && trink_on) trink_draw(y0, -x0);
        else if (shelf_on) shelf_draw(y0, -x0);
        if (keep_view) keep_view_draw(y0, -x0);
        if (road_text) sky_text(y0, x0);
        if (pop_on) pop_draw(y0, x0);
        perf_draw(y0);
        batt_draw(y0);
        cv_blit((uint32_t)x0, y0);
        sent += (uint32_t)w * 20u;
            }
        }
    }
    for (k = 0; k < nrects; k++) prev_rects[k] = rects[k];
    nprev = nrects;
    if (hud_dirty) { char *a = hud_shown; const char *b = hud_line; while ((*a++ = *b++) != 0) {} }
    full_redraw = 0; band_dirty = 0; keys_dirty = 0; dash_dirty = 0;
    return sent;
}

/* ======================================================================== the journey */
/* v1's road (the design doc's journey): six places, five legs between them. Each leg has its environments by
 * time and its events; each place its picture (a still road picture until its own is drawn), its music and its
 * scenes. The story itself is the script kit's. */
enum { A_NONE, A_ARRIVE, A_ROAD, A_TITLE, A_SLEEVE, A_CARD, A_BACK, A_FORK, A_FINALE, A_ALBUM, A_FREE, A_INTRO2, A_FLIP };
static uint32_t flip_side, flip_clunked, flip_next;   /* the record card (half way): which side shows, the turn begun, then where */
enum { V_PHONE = 1, V_JAM, V_SCENE, V_BCAST };
enum { M_RADIO, M_NIGHT, M_TAPE, M_REPRISE };   /* what plays at a place */
typedef struct { uint16_t at; uint8_t env; } seg_t;
typedef struct { uint16_t at; uint8_t kind; uint16_t scene; } lev_t;   /* at: seconds driven, and 10 s after the last */
typedef struct { uint16_t at; uint8_t kind; } lmk_t;   /* a landmark: seconds driven, what */
typedef struct { seg_t seg[3]; uint8_t nseg; lev_t ev[3]; uint8_t nev; uint16_t arrive; lmk_t lm[2]; uint8_t nlm; } leg_t;
typedef struct { uint8_t bg, music; uint16_t sc[3]; uint8_t nsc; } place_t;
#define NPLACE 6u
static const place_t PLACES[NPLACE] = {
    {ART_SUBURBIA, M_RADIO, {SC_INTRO}, 1},
    {ART_DUST, M_RADIO, {SC_DUST_CREEK}, 1},
    {ART_NIGHT, M_NIGHT, {SC_DESERT_NIGHT}, 1},
    {ART_CITY, M_RADIO, {SC_BIG_CITY, SC_RECORD_SHOP, SC_FORTUNE_TELLER}, 3},
    {ART_FLATS, M_TAPE, {SC_THE_DESERT}, 1},
    {ART_COAST, M_REPRISE, {SC_THE_COAST}, 1},
};
static const leg_t LEGS[NPLACE - 1u] = {
    {{{0, ENV_TOWN}, {35, ENV_PLAINS}, {95, ENV_DESERT}}, 3, {{12, V_PHONE, 0}, {10, V_JAM, 0}, {100, V_SCENE, SC_HITCHHIKER}}, 3, 150, {{70, LM_BBSKY}}, 1},
    {{{0, ENV_DESERT}, {110, ENV_SALTFLATS}}, 2, {{3, V_BCAST, SC_FIRST_ECHO}, {25, V_SCENE, SC_WORLDS_LARGEST_CASSETTE}, {80, V_SCENE, SC_OUT_OF_GAS}}, 3, 160, {{50, LM_SPHERE}, {118, LM_MOON}}, 2},
    {{{0, ENV_DESERT}, {30, ENV_MOUNTAINS}, {110, ENV_CITY}}, 3, {{50, V_JAM, 0}}, 1, 165, {{14, LM_STAIRS}, {80, LM_ARCH}}, 2},
    {{{0, ENV_CITY}, {40, ENV_DESERT}}, 2, {{60, V_SCENE, SC_WEDDING}, {115, V_SCENE, SC_MOTEL}}, 2, 165, {{50, LM_BBMOON}, {96, LM_DOOR}}, 2},
    {{{0, ENV_SALTFLATS}, {30, ENV_COAST}}, 2, {{20, V_BCAST, SC_WEDDING_DEDICATION}}, 1, 110, {{8, LM_OBELISK}, {36, LM_MOON}}, 2},
};

static uint32_t place, place_sc, moving = 1, drive_ms, booth_st, pull;
/* ---- the two ways to play. STORY: a run of ten stretches of road, each one song long, two to a chapter; at the end of
 * each, the car slows as the song closes, there's a story, and the road forks: two roads to choose from, mostly where
 * the map would take you, sometimes not. The run ends at the sea with the tape (buried, or sent), and the album it made.
 * FREE DRIVE: any road (ALGORITHM), any station (SELECT), no story, no encounters; EDIT goes back to the title. */
enum { MODE_STORY, MODE_FREE };
enum { RP_NONE, RP_PROLOGUE, RP_FORK, RP_DRIVE, RP_AFTER, RP_FINALE, RP_ALBUM };
#define RUN_LEN 8u
static const uint8_t RUN_CHAPTER[RUN_LEN] = {0, 1, 1, 2, 2, 3, 3, 4};   /* each stretch's chapter: Departure .. Somewhere Else */
static uint32_t play_mode, run_phase, run_k, run_env = ENV_SUBURBS, next_env, fork_opt[2], fork_sel, fork_dirty, title_sel, mid_done;
static uint32_t fork_away;
static int32_t fork_knob, shelf_knob;           /* (the knobs turned at the fork, on the shelf) */                      /* a road taken: when (the other fading away), 0 while choosing */
typedef struct {                                /* a track on the tape: the road, the station it ended on, its song's seed; and
                                                 * how it was heard - the share of the song on each station (%), the notes you
                                                 * played over each */
    uint8_t env, station, pad[2]; uint32_t seed;
    uint8_t pct[NSTATIONS], pad2;
    uint16_t notes[NSTATIONS];
} tape_t;
static uint32_t heard_ticks[NSTATIONS], heard_notes[NSTATIONS], heard_last, heard_kc;   /* (this stretch, as it goes) */
static tape_t album[RUN_LEN];
static uint32_t album_n, album_i, finale_sea;
static const char *const ROAD_NAME[NENV] = {"Desert", "Plains", "Coast", "Mountains", "Town", "City", "Salt flats", "Canyon", "Lake",
    "Bridge", "Suburbs", "Forest", "Rain", "Tunnel", "Wind farm", "Night highway", "Wheat fields", "Snow", "Harbor", "Rocky coast",
    "Painted desert", "Autumn road", "Lowlands", "Redwoods", "Aurora road", "Storm plains", "Tulip fields", "Refinery"};
#define RB(e) (1u << (e))
static const uint32_t ROAD_NEAR[NENV] = {       /* where each road naturally leads */
    RB(ENV_CANYON) | RB(ENV_SALTFLATS) | RB(ENV_WINDFARM) | RB(ENV_TOWN) | RB(ENV_PAINTEDDESERT),   /* desert */
    RB(ENV_WHEAT) | RB(ENV_WINDFARM) | RB(ENV_SUBURBS) | RB(ENV_TOWN) | RB(ENV_RAIN) | RB(ENV_AUTUMN) | RB(ENV_STORM) | RB(ENV_TULIPS),   /* plains */
    RB(ENV_ROCKCOAST) | RB(ENV_HARBOUR) | RB(ENV_SUBURBS) | RB(ENV_BRIDGE),                     /* coast */
    RB(ENV_CANYON) | RB(ENV_FOREST) | RB(ENV_SNOW) | RB(ENV_TUNNEL) | RB(ENV_LAKE) | RB(ENV_AURORA),   /* mountains */
    RB(ENV_SUBURBS) | RB(ENV_PLAINS) | RB(ENV_DESERT) | RB(ENV_WHEAT) | RB(ENV_AUTUMN),         /* town */
    RB(ENV_SUBURBS) | RB(ENV_TUNNEL) | RB(ENV_HARBOUR) | RB(ENV_BRIDGE) | RB(ENV_RAIN) | RB(ENV_REFINERY),   /* city */
    RB(ENV_DESERT) | RB(ENV_CANYON),                                                            /* salt flats */
    RB(ENV_DESERT) | RB(ENV_MOUNTAINS) | RB(ENV_SALTFLATS) | RB(ENV_PAINTEDDESERT),             /* canyon */
    RB(ENV_FOREST) | RB(ENV_MOUNTAINS) | RB(ENV_SUBURBS) | RB(ENV_ROCKCOAST) | RB(ENV_LOWLANDS) | RB(ENV_AUTUMN),   /* lake */
    RB(ENV_CITY) | RB(ENV_HARBOUR) | RB(ENV_COAST) | RB(ENV_LAKE),                              /* bridge */
    RB(ENV_TOWN) | RB(ENV_CITY) | RB(ENV_PLAINS) | RB(ENV_COAST),                               /* suburbs */
    RB(ENV_MOUNTAINS) | RB(ENV_LAKE) | RB(ENV_SNOW) | RB(ENV_ROCKCOAST) | RB(ENV_RAIN) | RB(ENV_REDWOODS) | RB(ENV_AUTUMN) | RB(ENV_AURORA),   /* forest */
    RB(ENV_FOREST) | RB(ENV_PLAINS) | RB(ENV_CITY) | RB(ENV_COAST) | RB(ENV_HARBOUR) | RB(ENV_LOWLANDS) | RB(ENV_STORM),   /* rain */
    RB(ENV_MOUNTAINS) | RB(ENV_CITY) | RB(ENV_SNOW),                                            /* tunnel */
    RB(ENV_PLAINS) | RB(ENV_DESERT) | RB(ENV_WHEAT) | RB(ENV_STORM) | RB(ENV_TULIPS),           /* wind farm */
    RB(ENV_DESERT) | RB(ENV_PLAINS) | RB(ENV_CITY) | RB(ENV_SALTFLATS) | RB(ENV_WINDFARM) | RB(ENV_REFINERY) | RB(ENV_AURORA),   /* night highway */
    RB(ENV_PLAINS) | RB(ENV_WINDFARM) | RB(ENV_TOWN) | RB(ENV_STORM) | RB(ENV_TULIPS),          /* wheat */
    RB(ENV_MOUNTAINS) | RB(ENV_FOREST) | RB(ENV_TUNNEL) | RB(ENV_AURORA),                       /* snow */
    RB(ENV_BRIDGE) | RB(ENV_CITY) | RB(ENV_COAST) | RB(ENV_REFINERY),                           /* harbour */
    RB(ENV_COAST) | RB(ENV_FOREST) | RB(ENV_LAKE) | RB(ENV_HARBOUR) | RB(ENV_REDWOODS),         /* rocky coast */
    RB(ENV_DESERT) | RB(ENV_CANYON) | RB(ENV_SALTFLATS) | RB(ENV_WINDFARM),                     /* painted desert */
    RB(ENV_PLAINS) | RB(ENV_TOWN) | RB(ENV_FOREST) | RB(ENV_LAKE) | RB(ENV_WHEAT),              /* autumn road */
    RB(ENV_LAKE) | RB(ENV_RAIN) | RB(ENV_FOREST) | RB(ENV_BRIDGE),                              /* lowlands */
    RB(ENV_FOREST) | RB(ENV_ROCKCOAST) | RB(ENV_MOUNTAINS) | RB(ENV_COAST),                     /* redwoods */
    RB(ENV_SNOW) | RB(ENV_MOUNTAINS) | RB(ENV_FOREST) | RB(ENV_LAKE) | RB(ENV_NIGHTHWY),        /* aurora road */
    RB(ENV_PLAINS) | RB(ENV_WHEAT) | RB(ENV_WINDFARM) | RB(ENV_RAIN) | RB(ENV_TOWN),            /* storm plains */
    RB(ENV_PLAINS) | RB(ENV_WINDFARM) | RB(ENV_WHEAT) | RB(ENV_LOWLANDS) | RB(ENV_AUTUMN),      /* tulip fields */
    RB(ENV_CITY) | RB(ENV_HARBOUR) | RB(ENV_NIGHTHWY) | RB(ENV_BRIDGE) | RB(ENV_TUNNEL)};       /* refinery */
static uint32_t ev_i, ev_on, ev_done_ms, jam_st, seg_i, frag_heard;
static uint32_t sc_first, mel_before, phrase_heard, fade_ph, fade_t0, fade_act, grade_from = 1, grade_t0, grading;
static uint32_t wash_ph, wash_t0, wash_env, saved_place, music = M_RADIO;
static uint32_t lm_spawned;                     /* the leg's landmarks that have appeared (bits) */
static int32_t lm_u[2];                         /* where they stand on the road (camera units) */   /* music: what plays here now */
static int32_t cam_u, booth_u;
#define STOP_Z 640                              /* where the car stops for the telephone */

/* ---- saving: at each place (a flash write stops the sound for a moment, so never on the road) */
typedef struct {
    uint32_t magic, ver;
    uint8_t place, station, nfrag, pad;
    st_state_t ss;
    frag_t frags[NFRAG];
} save_t;
#define SAVE_MAGIC 0x53455631u                  /* "SEV1" */
static save_t sv;
static void game_save(uint32_t at_place)
{
    sv.magic = at_place < NPLACE ? SAVE_MAGIC : 0u; sv.ver = 1;
    sv.place = (uint8_t)at_place; sv.station = (uint8_t)station; sv.nfrag = (uint8_t)nfrag;
    sv.ss = ss;
    memcpy(sv.frags, frags, sizeof frags);
    au_hold();
    (void)blob_save(1, &sv, sizeof sv);
    au_mute = 0;
}
static int game_load(void)                      /* -> 1 if a journey can go on */
{
    if (blob_load(1, &sv, sizeof sv) != 0 || sv.magic != SAVE_MAGIC || sv.ver != 1u || sv.place >= NPLACE || sv.place == 0) return 0;
    return 1;
}

#if defined(DINGHY_HOST) && defined(SE_SHOTS)
/* the PC's compilation: a named screen at each moment worth seeing (taken a moment later, once it has settled) */
static char shot_tag[16][48];
static uint32_t shot_at[16], shot_n, shot_seen[320], shot_nseen;
static void shot_later(const char *tag, uint32_t ms)
{
    uint32_t h = 5381u, i;
    const char *q = tag;
    while (*q) h = h * 33u + (uint8_t)*q++;
    for (i = 0; i < shot_nseen; i++) if (shot_seen[i] == h) return;      /* each moment once */
    if (shot_nseen < 320u) shot_seen[shot_nseen++] = h;
    for (i = 0; i < 16u; i++) if (!shot_tag[i][0]) { put_s(shot_tag[i], tag); shot_at[i] = fm1_ms + ms; return; }
}
static void shot_poll(void)
{
    char name[96], *p;
    uint32_t i;
    for (i = 0; i < 16u; i++) {
        if (!shot_tag[i][0] || (int32_t)(fm1_ms - shot_at[i]) < 0) continue;
        p = put_s(name, "build/host/shots/"); p = put_u(p, 100u + shot_n++); p = put_s(p, "_"); p = put_s(p, shot_tag[i]); put_s(p, ".ppm");
        write_ppm_as(name);
        shot_tag[i][0] = 0;
        return;                                  /* (one a frame: each the screen as it was then) */
    }
}
#define SHOT(tag, ms) shot_later(tag, ms)
#else
#define SHOT(tag, ms) ((void)0)
#endif

static uint32_t cu_on;                          /* a close-up is showing (instead of the road or the place) */
static uint32_t sfx_sc = 0xFFFFu, sfx_song, sfx_t0, sfx_loop0;   /* the scene whose sound is on; it changed the song; since; a loop */
static int32_t sfx_filter = 999, sfx_gain = -1, sfx_rev = 256;    /* (999 / -1: no override) */
static void scene_sound(uint32_t sc)            /* entering a scene (0xFFFF: leaving them): its room tone and music */
{
    if (sc == sfx_sc) return;
    amb = AMB_NONE; sfx_filter = 999; sfx_gain = -1; sfx_rev = 256;
    if (sfx_song) { sfx_song = 0; play_song(ST_CM(station), PH_NONE); }    /* the radio back */
    sfx_sc = sc; sfx_t0 = fm1_ms;
    switch (sc) {
    case SC_DUST_CREEK_DINER: amb = AMB_DINER; play_song(CM_LOUNGE, PH_NONE); sfx_song = 1; sfx_gain = 200; break;   /* crockery, quiet Rhodes */
    case SC_PAYPHONE_ANSWER: amb = AMB_HUM; ring_vol = 0; break;                                                    /* the line's hum */
    case SC_RECORD_SHOP_INSIDE: sfx_loop0 = eng_tick / BAR * BAR; sfx_filter = -60; sfx_gain = 220; break;          /* a filtered loop */
    case SC_WEDDING_STAY: sfx_filter = -104; sfx_rev = 640; sfx_gain = 210; break;                                  /* distant, muffled */
    case SC_MOTEL_ROOM: amb = AMB_AC; play_song(CM_NIGHT, PH_NONE); sfx_song = 1; sfx_gain = 160; break;            /* AC, soft pads */
    case SC_THE_DESERT_TAPE: break;                                                                                  /* the tape, wearing out */
    }
}
static void scene_sound_tick(void)              /* (each pass, after the groovebox has set its own) */
{
    uint32_t e = fm1_ms - sfx_t0;
    if (sfx_sc == 0xFFFFu) return;
    if (sfx_filter != 999) eng_filter = sfx_filter;
    if (sfx_rev != 256) eng_rev = sfx_rev;
    if (sfx_sc == SC_RECORD_SHOP_INSIDE && eng_tick >= sfx_loop0 + 4u * BAR && eng_seek_tick < 0) eng_seek_tick = (int32_t)sfx_loop0;
    if (sfx_sc == SC_THE_DESERT_TAPE) {          /* the motif deteriorating: wow growing, the top closing, dropouts */
        int32_t depth = e / 40u > 700u ? 700 : (int32_t)(e / 40u);
        eng_pitch = asin_(ph_ms(1900u), depth) + asin_(ph_ms(530u), depth / 4);
        eng_filter = -(e / 260u > 112u ? 112 : (int32_t)(e / 260u));
        sfx_gain = (hash2(fm1_ms / 110u, 7u) % 19u == 0u && e > 6000u) ? 60 : 230;
    }
    if (sfx_gain >= 0) au_gain = sfx_gain;
}
static uint32_t closeup_for(uint32_t sc)
{
    switch (sc) {
    case SC_PAYPHONE_ANSWER: return ART_CU_RECEIVER;
    case SC_DUST_CREEK_DINER: return ART_CU_COFFEE;
    case SC_THE_COAST_LAST: return ART_CU_PHOTO;
    case SC_THE_DESERT_TAPE: return ART_CU_TAPE;
    case SC_MOTEL_ROOM: return ART_CU_KEY;
    case SC_HITCHHIKER_RIDE: return ART_CU_MAP;
    case SC_RECORD_SHOP_INSIDE: return ART_CU_RECORD;
    case SC_FORTUNE_TELLER_READING: return ART_CU_CARDS;
    case SC_OUT_OF_GAS: return ART_CU_GAUGE;
    case SC_WEDDING_STAY: return ART_CU_CAKE;
    }
    return 0xFFu;
}
static void scene_go(uint32_t id, uint32_t road)
{
#ifdef DINGHY_HOST
    printf("%6u ms  %s scene %s\n", (unsigned)fm1_ms, road ? "road" : "place", st_str(ST_SCENE[id].id));
#endif
    if (!band_on) sc_first = id;
    on_road = road;
    ss.tone = ST_TONE[station % NSTATIONS];
    mel_before = (uint32_t)ss.num[NV_MELODIES];
    {   /* a close-up, or back from one */
        uint32_t cu = closeup_for(id);
        if (cu != 0xFFu) { if (bg_id != cu) load_bg(cu); cab_on = 0; cu_on = 1; full_redraw = 1; }
        else if (cu_on) {
            cu_on = 0;
            if (road) { load_bg(BG_ENV0 + env_cur); cab_on = 1; dash_dirty = 1; } else load_bg(PLACES[place].bg);
            full_redraw = 1;
        }
    }
    if (id == SC_INTRO) {                        /* the open road, unlit for now: a still */
        load_bg(BG_ENV0 + ENV_DESERT); bg_live = 0; cab_on = 0;
        intro_on = 1; intro_show = 0; intro_fade_t = 0; intro_line_t = intro_page_t = fm1_ms;
    } else if (intro_on) { intro_on = 0; if (!road) load_bg(PLACES[place].bg); full_redraw = 1; }
    scene_sound(id);
    st_enter(id);
    SHOT(st_str(ST_SCENE[id].id), 1200u);
#if defined(DINGHY_HOST) && defined(SE_SHOTS)
    if (bg_id == ART_CU_CAKE) {                  /* frames of the lights */
        uint32_t k;
        for (k = 0; k < 8u; k++) { static char t[8][40]; char *q = put_s(t[k], "anim_"); q = put_s(q, st_str(ST_SCENE[id].id)); q = put_s(q, "_"); put_u(q, k); SHOT(t[k], 1300u + k * 180u); }
    }
#endif
    sub_on = 0;
    if (intro_on) { band_lines = 6u; band_w = 212; txt_x = 14; txt_y = 92; c_road_dim = RGB(150, 146, 140); }   /* the intro: centred, in the dark */
    else if (cab_on && road) { band_lines = 3u; band_w = 220; txt_x = 10; txt_y = 8; sub_on = 1; }   /* subtitles, across the top */
    else if (!cab_on && bg_id < BG_ENV0 && ARTS[bg_id].tw) {                    /* in the picture (a place, a close-up) */
        const art_t *A = &ARTS[bg_id];
        band_lines = A->tlines; band_w = A->tw; txt_x = A->tx; txt_y = A->ty; road_text_colours(A->tlight);
    } else { band_lines = 6u; band_w = 224; }                                    /* the band (a picture with no room) */
    band_build();
    band_on = 1; full_redraw = 1;
    if (gmode != G_DRIVE) gmode = G_SCENE;
}
static void fade_to(uint32_t act) { fade_ph = 1; fade_t0 = fm1_ms; fade_act = act; }
static void intro_end(void) { intro_on = 0; intro_fade_t = 0; scr_dim = 256; band_on = 0; full_redraw = 1; tut_t = fm1_ms; }   /* the drive alone */
static uint32_t intro_lines(void)               /* the lines on this page of the intro */
{
    uint32_t i, n = 0;
    for (i = 0; i < ntl; i++) if (tl[i].page == page_now && tl[i].first) n++;
    return n;
}
static uint32_t card_t0, card_scene, card_art;  /* a chapter sleeve or a story's title page, and what follows it */
static uint32_t card_for(uint32_t sc)           /* the encounters that open like a short story */
{
    switch (sc) {
    case SC_PAYPHONE: return ART_C_PAYPHONE;
    case SC_HITCHHIKER: return ART_C_HITCH;
    case SC_WORLDS_LARGEST_CASSETTE: return ART_C_CASSETTE;
    case SC_OUT_OF_GAS: return ART_C_EMPTY;
    case SC_WEDDING: return ART_C_WEDDING;
    case SC_MOTEL: return ART_C_MOTEL;
    }
    return 0xFFu;
}
static void road_scene(uint32_t sc)             /* an encounter on the road: its title page first, if it has one */
{
    card_art = card_for(sc);
    if (card_art == 0xFFu) { scene_go(sc, 1); return; }
    card_scene = sc;
    fade_to(A_CARD);
}

static void leg_start(void)
{
    const leg_t *L = &LEGS[place];
    drive_ms = 0; cam_u = 0; booth_st = 0; booth_z = 0; pull = 0; moving = 1;
    ev_i = 0; ev_on = 0; ev_done_ms = 0; jam_st = 0; seg_i = 1;
    lm_on[0] = lm_on[1] = 0; lm_spawned = 0; moon_on = 0; cu_on = 0;
    load_bg(BG_ENV0 + L->seg[0].env);
    bg_id = BG_ENV0 + L->seg[0].env;
    st_apply(ST_ON_ROAD);
    gmode = G_DRIVE;
#if defined(DINGHY_HOST) && defined(SE_SHOTS)
    if (place) { station = place % NSTATIONS; grade_from = station + 1u; }   /* (the compilation: a station a leg) */
#endif
    cab_on = 1; dash_dirty = 1; spd = 0;
    cam_tick = eng_tick; cam_acc = 0;
    au_gain = 256;
    phrase_heard = 0;
    if (nfrag > frag_heard) { frag_heard = nfrag; phrase_heard = 1u << station; play_song(ST_CM(station), PH_MELODY); }   /* your tune comes back */
    else if (music != M_RADIO) play_song(ST_CM(station), PH_NONE);
    music = M_RADIO;
}
static void arrive(void)                        /* at PLACES[place]: picture, music, save, the first scene */
{
    const place_t *P = &PLACES[place];
#ifdef DINGHY_HOST
    printf("%6u ms  ARRIVE at place %u (phrases kept: %u)\n", (unsigned)fm1_ms, (unsigned)place, (unsigned)nfrag);
#endif
    load_bg(P->bg);
    cu_on = 0; paused = 0; enc_hold = 0;
    if (lp_st) lp_stop();
    keys_release();
    cab_on = 0;                                 /* out of the car */
    booth_z = 0; ring_vol = 0;
    gmode = G_SCENE;
    apply_mutes();
    if (place && play_mode != MODE_STORY) game_save(place);
    au_gain = 150;
    music = nfrag ? P->music : M_RADIO;
    if (music == M_NIGHT) { au_gain = 230; play_song(CM_NIGHT, PH_TAPE); }
    else if (music == M_TAPE) { au_gain = 230; play_song(3, PH_TAPE); }   /* the tape, on a guitar backing */
    else if (music == M_REPRISE) { au_gain = 230; play_song(CM_NIGHT, PH_FIRST); }   /* the first phrase, again, gently */
    place_sc = 0;
    scene_go(P->sc[0], 0);
}


/* ---- the run ------------------------------------------------------------------------------------------------------- */
/* where in a journey each place can come (ROAD_ALLOW: bits, road 1 .. road 8) and how many times (ROAD_MAXV, 1-3): set in the
 * encounter editor ("Comes as road", "Max visits per journey"), written by tools/road_rules.py. Road 1 is always the Edge of
 * Town; still at most once in each third of a journey. */
#include "road_rules.h"
#include "road_balance.h"                       /* (ROAD_BAL: each place's weight at a fork, so they come up evenly) */
static uint32_t road_group(uint32_t n) { return n <= 3u ? 0u : n <= 6u ? 1u : 2u; }   /* road n (1..8): its third of the journey */
static uint32_t road_ok(uint32_t k, uint32_t n, uint32_t level)   /* can road k be road n of a story run? level 0: every rule; 1: not
                                                 * the once-a-third rule; 2: only its visits; 3: anything */
{
    uint32_t j, seen = 0;
    if (level >= 3u) return 1;
    for (j = 0; j < album_n && j + 1u < n; j++)
        if (album[j].env == k) {
            if (++seen >= ROAD_MAXV[k]) return 0;                       /* (its visits used up: not offered again) */
            if (level == 0u && road_group(j + 1u) == road_group(n)) return 0;   /* (already in this third) */
        }
    if (level >= 2u) return 1;
    if (k == ENV_SUBURBS && n != 1u) return 0;
    if (n < 1u || n > RUN_LEN || !((ROAD_ALLOW[k] >> (n - 1u)) & 1u)) return 0;
    return 1;
}
static uint32_t road_kind(uint32_t from, uint32_t to)   /* 0 natural, 1 unexpected but plausible, 2 surreal */
{
    uint32_t near = ROAD_NEAR[from], k, two = 0;   /* (the night highway was natural from everywhere: it came up in 7 runs in 10) */
    if ((near >> to) & 1u) return 0;
    for (k = 0; k < NENV; k++) if ((near >> k) & 1u) two |= ROAD_NEAR[k];   /* two roads away */
    return ((two >> to) & 1u) ? 1u : 2u;
}
static uint32_t trinkets_found(void);           /* (the keepsakes ever found: the shelf, below) */
static uint32_t road_pick(uint32_t from, uint32_t not_this, uint32_t h)   /* weighted: plausible mostly, stranger later */
{
    uint32_t want, nat = 80u - 4u * run_k, sur = 5u + 5u * run_k / 2u, r = h % 100u, k, n = 0, cand[NENV], j;
    want = r < nat ? 0u : r < 100u - sur ? 1u : 2u;
    uint32_t story = play_mode == MODE_STORY, rn = run_k + 1u, pass;   /* (rn: the road being chosen, 1..8) */
    uint32_t moment = story && (rn == 2u || rn == 5u || rn == 8u);   /* (a story moment: its three places, each as likely) */
    for (pass = 0; pass < 4u && !n; pass++)     /* (if nothing fits: let the once-a-third rule go, then the journey's places, then the visits) */
        for (j = 0, want = r < nat ? 0u : r < 100u - sur ? 1u : 2u; j < 3u && !n; j++, want = (want + 1u) % 3u)   /* (none of that kind: the next) */
            for (k = 0; k < NENV; k++)
                if (k != from && k != not_this && k != ENV_SUBURBS && (road_kind(from, k) == want || moment)
                    && (!story || road_ok(k, rn, pass))) cand[n++] = k;   /* (the suburbs: only the first road) */
    if (!n) return (from + 1u) % NENV == ENV_SUBURBS ? (from + 2u) % NENV : (from + 1u) % NENV;
    if (moment) return cand[(h >> 8) % n];      /* (a story moment: its places each as likely) */
    {   /* the roads: weighted so they come up about as often as each other (ROAD_BAL: tuned by running the journey many times,
         * tools/run_odds.py --tune); a place whose keepsake you haven't found yet, a little likelier again */
        uint32_t w[NENV], tot = 0, pick;
        for (j = 0; j < n; j++) {
            w[j] = (uint32_t)ROAD_BAL[cand[j]] * (((trinkets_found() >> cand[j]) & 1u) ? 2u : 3u);
            tot += w[j];
        }
        pick = (h >> 8) % tot;
        for (j = 0; j < n - 1u && pick >= w[j]; j++) pick -= w[j];
        return cand[j];
    }
}
static uint32_t strange_lvl(void) { return play_mode == MODE_STORY ? run_k : RUN_LEN - 1u; }   /* 0 .. 7: how far into the run */
static void fork_make(void)
{
    uint32_t h = hash2(run_salt * 31u + run_k, 0x5EEDu);
    fork_opt[0] = road_pick(run_env, 99u, h);
    fork_opt[1] = road_pick(run_env, fork_opt[0], hash2(h, 77u));
    fork_sel = 0; fork_dirty = 1;
}

typedef struct {
    uint32_t magic, ver;
    uint8_t run_k, env, station, album_n;
    uint32_t salt;
    tape_t album[RUN_LEN];
    st_state_t ss;
} runsave_t;
#define RUN_MAGIC 0x53455232u                   /* "SER2": a run, at a fork */
static runsave_t rsv;
static void run_save(uint32_t on)               /* at each fork (a flash write: the sound stops for a moment) */
{
    rsv.magic = on ? RUN_MAGIC : 0u; rsv.ver = 4;
    rsv.run_k = (uint8_t)run_k; rsv.env = (uint8_t)run_env; rsv.station = (uint8_t)station; rsv.album_n = (uint8_t)album_n;
    rsv.salt = run_salt; memcpy(rsv.album, album, sizeof album); rsv.ss = ss;
    au_hold();
    (void)blob_save(3, &rsv, sizeof rsv);
    au_mute = 0;
}
static int run_load(void)
{
    return blob_load(3, &rsv, sizeof rsv) == 0 && rsv.magic == RUN_MAGIC && rsv.ver == 4u && rsv.run_k < RUN_LEN;
}
static uint32_t arc_for_song(void)              /* the journey's stage for the song about to play (0: none) */
{
    return play_mode == MODE_STORY && run_phase == RP_DRIVE ? run_k % RUN_LEN + 1u : run_phase == RP_ALBUM ? album_i % RUN_LEN + 1u : 0u;
}
/* ---- the keepsakes: one from each road driven, along the top of the dashboard (a stone from the desert, a shell from
 * the coast, a ticket stub from the city...). Each a few rectangles in a 14 x 14 box, resting on its bottom row. */
typedef struct { uint8_t k, dx, dy, w, h, c; } ks_t;
static const uint16_t KS_PAL[61] = {RGB(150, 140, 130), RGB(176, 166, 154), RGB(100, 92, 86), RGB(230, 226, 214), RGB(160, 150, 140), RGB(244, 206, 180), RGB(214, 164, 140), RGB(90, 130, 80), RGB(240, 240, 236), RGB(230, 200, 90), RGB(196, 60, 48), RGB(236, 226, 200), RGB(60, 40, 36), RGB(236, 214, 150), RGB(200, 170, 110), RGB(120, 90, 60), RGB(246, 246, 250), RGB(220, 224, 236), RGB(196, 200, 214), RGB(176, 84, 56), RGB(196, 104, 72), RGB(120, 56, 40), RGB(60, 60, 60), RGB(214, 52, 44), RGB(200, 170, 90), RGB(220, 190, 110), RGB(120, 100, 50), RGB(120, 170, 190), RGB(244, 200, 120), RGB(120, 80, 50), RGB(150, 100, 60), RGB(80, 140, 80), RGB(60, 110, 60), RGB(180, 210, 230), RGB(60, 110, 180), RGB(190, 190, 196), RGB(90, 150, 220), RGB(160, 110, 70), RGB(200, 200, 200), RGB(214, 180, 100), RGB(230, 196, 110), RGB(120, 80, 60), RGB(200, 220, 240), RGB(60, 110, 80), RGB(70, 80, 90), RGB(110, 190, 170), RGB(150, 214, 196), RGB(220, 240, 236), RGB(60, 50, 46), RGB(236, 92, 74),
    RGB(214, 150, 160), RGB(150, 96, 140), RGB(236, 190, 150), RGB(110, 70, 40), RGB(90, 60, 36), RGB(200, 150, 80),
    RGB(180, 214, 204), RGB(90, 90, 96), RGB(250, 236, 120), RGB(150, 70, 50), RGB(96, 42, 30)};
static const ks_t KS[] = {   /* (the keepsakes, as the story manager names them: redrawn when a name changes) */
    {0, 2, 9, 10, 4, 0}, {0, 3, 8, 8, 1, 1}, {0, 2, 12, 10, 1, 2}, {1, 3, 12, 2, 1, 3},
    {1, 4, 11, 2, 1, 3}, {1, 5, 10, 2, 1, 3}, {1, 6, 9, 2, 1, 3}, {1, 7, 8, 2, 1, 3},
    {1, 8, 7, 2, 1, 3}, {1, 9, 6, 2, 1, 3}, {1, 10, 5, 2, 1, 3}, {1, 11, 4, 2, 1, 3},
    {1, 2, 12, 2, 1, 4}, {1, 4, 11, 1, 1, 4}, {2, 2, 7, 10, 3, 1}, {2, 1, 8, 1, 1, 0},
    {2, 12, 7, 1, 2, 0}, {2, 3, 8, 8, 1, 0}, {2, 4, 6, 1, 1, 2}, {2, 9, 8, 1, 1, 2},
    {2, 8, 5, 2, 2, 1}, {2, 9, 4, 1, 1, 0}, {3, 6, 8, 1, 6, 7}, {3, 4, 5, 5, 3, 8},
    {3, 5, 4, 3, 5, 8}, {3, 6, 6, 1, 1, 9}, {4, 3, 7, 8, 6, 10}, {4, 3, 7, 8, 2, 11},
    {4, 3, 12, 8, 1, 12}, {5, 1, 8, 12, 5, 13}, {5, 9, 8, 1, 5, 14}, {5, 2, 10, 5, 1, 15},
    {6, 4, 7, 6, 6, 16}, {6, 5, 6, 6, 1, 17}, {6, 10, 7, 1, 6, 18}, {7, 2, 8, 10, 5, 19},
    {7, 3, 7, 7, 1, 20}, {7, 2, 12, 10, 1, 21}, {8, 6, 3, 2, 3, 22}, {8, 5, 6, 4, 3, 23},
    {8, 5, 9, 4, 3, 8}, {8, 6, 12, 2, 2, 22}, {9, 3, 9, 8, 4, 24}, {9, 4, 8, 6, 1, 25},
    {9, 6, 10, 2, 1, 26}, {10, 2, 4, 10, 10, 8}, {10, 3, 5, 8, 6, 27}, {10, 8, 6, 2, 2, 28},
    {11, 5, 5, 4, 8, 29}, {11, 4, 7, 6, 1, 30}, {11, 4, 9, 6, 1, 30}, {11, 4, 11, 6, 1, 30},
    {11, 6, 4, 2, 1, 29}, {12, 5, 6, 2, 4, 8}, {12, 7, 4, 2, 6, 17}, {12, 2, 10, 10, 1, 8},
    {12, 3, 11, 8, 1, 18}, {12, 4, 12, 6, 1, 18}, {13, 5, 5, 4, 8, 34}, {13, 5, 4, 4, 1, 35},
    {13, 6, 3, 1, 1, 35}, {14, 6, 7, 1, 7, 38}, {14, 4, 2, 3, 3, 49}, {14, 7, 4, 3, 3, 36},
    {14, 5, 5, 3, 3, 9}, {15, 4, 6, 6, 7, 8}, {15, 3, 5, 8, 1, 48}, {15, 4, 8, 6, 3, 37},
    {15, 6, 2, 1, 2, 38}, {16, 6, 7, 1, 7, 39}, {16, 5, 2, 3, 5, 40}, {16, 4, 3, 1, 3, 40},
    {16, 8, 3, 1, 3, 40}, {17, 3, 11, 8, 3, 41}, {17, 4, 5, 6, 6, 42}, {17, 5, 4, 4, 1, 42},
    {17, 6, 8, 2, 3, 43}, {17, 5, 6, 1, 1, 8}, {17, 8, 7, 1, 1, 8}, {18, 3, 7, 8, 3, 8},
    {18, 3, 10, 8, 1, 34}, {18, 2, 11, 10, 2, 8}, {18, 6, 6, 2, 1, 34}, {19, 3, 8, 8, 5, 6},
    {19, 4, 7, 6, 1, 6}, {19, 5, 8, 1, 5, 5}, {19, 7, 8, 1, 5, 5}, {19, 9, 8, 1, 5, 5},
    {19, 6, 13, 2, 1, 5}, {20, 2, 8, 10, 5, 50}, {20, 3, 7, 8, 1, 50}, {20, 2, 9, 10, 1, 51},
    {20, 2, 11, 10, 1, 52}, {20, 2, 12, 10, 1, 51}, {21, 4, 5, 7, 3, 53}, {21, 7, 3, 1, 2, 54},
    {21, 5, 8, 5, 4, 55}, {21, 6, 12, 3, 1, 55}, {22, 4, 5, 6, 9, 56}, {22, 4, 3, 6, 2, 57},
    {22, 5, 7, 1, 1, 58}, {22, 8, 9, 1, 1, 58}, {22, 6, 11, 1, 1, 58}, {23, 3, 4, 8, 10, 59},
    {23, 5, 4, 1, 10, 60}, {23, 8, 5, 1, 9, 60}, {24, 4, 3, 6, 8, 23}, {24, 2, 6, 2, 3, 23},
    {24, 4, 7, 6, 1, 8}, {24, 4, 11, 6, 2, 8}, {25, 2, 6, 8, 3, 22}, {25, 3, 6, 1, 3, 57},
    {25, 5, 5, 2, 1, 23}, {25, 10, 5, 2, 5, 57}, {25, 12, 6, 1, 3, 58}, {25, 13, 5, 1, 5, 58},
    {26, 6, 7, 1, 6, 31}, {26, 7, 9, 2, 3, 32}, {26, 4, 10, 2, 2, 32}, {26, 4, 3, 5, 4, 23},
    {26, 4, 2, 1, 1, 23}, {26, 6, 2, 1, 1, 23}, {26, 8, 2, 1, 1, 23}, {26, 5, 3, 1, 3, 49},
    {27, 4, 5, 6, 1, 58}, {27, 3, 6, 8, 3, 58}, {27, 2, 9, 10, 1, 58}, {27, 6, 4, 2, 5, 9},
    {27, 1, 10, 12, 1, 9}
};
#define KEEP_Y 168                              /* (their bottom row: on the dash's top edge) */
static void keep_draw(uint32_t y0, int32_t ox)  /* the keepsakes, into this strip */
{
    uint32_t j, i;
    int32_t oy = -(int32_t)y0;
    if (play_mode != MODE_STORY || !album_n || y0 + 20u <= (uint32_t)(KEEP_Y - 14) || y0 > (uint32_t)KEEP_Y) return;
    for (j = 0; j < album_n && j < RUN_LEN; j++) {
        int32_t bx = 22 + (int32_t)j * 24, top = KEEP_Y - 13;
        for (i = 0; i < sizeof KS / sizeof KS[0]; i++)
            if (KS[i].k == album[j].env % NENV) cv_rect(bx + KS[i].dx + ox, top + KS[i].dy + oy, KS[i].w, KS[i].h, KS_PAL[KS[i].c]);
    }
}
static void fk_big(int32_t x, int32_t y, const char *str, uint16_t c, int32_t sc);
static uint32_t flip_t0;                        /* (when the record began to turn over) */
static void flip_draw(uint32_t y0, int32_t ox)  /* a record in the dark, side A up; it turns over, and side B comes round */
{
    int32_t oy = -(int32_t)y0, dy, k, s, cx = 120, cy = 118, R0 = 86;
    uint32_t e = fm1_ms - flip_t0, side = flip_side;
    const uint16_t VINYL = RGB(18, 18, 22), GROOVE = RGB(30, 30, 36), SHEEN = RGB(58, 58, 68);
    const uint16_t LABEL = side ? RGB(196, 62, 54) : RGB(232, 210, 168), LINK = side ? RGB(250, 226, 200) : RGB(40, 34, 32);
    if (y0 < 40u) {                             /* the album's name, above it (it crosses two strips) */
        mixfont = &FONT_S;
        cv_text_mix1(120 - (int32_t)text_w(&FONT_S, "SOMEWHERE ELSE") / 2 + ox, 12 + oy, "SOMEWHERE ELSE", 14, RGB(200, 190, 176), 230);
    }
    if (y0 >= 214u || y0 + 20u <= 22u) return;
    /* the turn: its width from full to an edge and back (256 = flat to us), over 0.7 s from the clunk; its label swaps half way */
    s = 256;
    if (flip_t0 && e < 700u) { s = (int32_t)e * 512 / 700 - 256; if (s < 0) s = -s; if (s < 10) s = 10; }
    if (flip_t0) side = e >= 350u || flip_side;   /* (the other side comes round half way through the turn) */
    for (k = 0; k < 9; k++) {                   /* the grooves: rings, a shade apart */
        int32_t r = R0 - k * 7;
        uint16_t c = k == 0 ? VINYL : (k & 1) ? GROOVE : VINYL;
        if (r <= 30) break;
        for (dy = -r; dy <= r; dy++) {
            int32_t hw = (int32_t)isqrt32((uint32_t)(r * r - dy * dy)) * s / 256;
            cv_rect(cx - hw + ox, cy + dy + oy, 2 * hw + 1, 1, c);
        }
    }
    for (dy = -R0 + 10; dy < -R0 + 34; dy++) {   /* a little light on it, top left */
        int32_t hw = (int32_t)isqrt32((uint32_t)(R0 * R0 - dy * dy)) * s / 256;
        cv_rect(cx - hw + 6 * s / 256 + ox, cy + dy + oy, hw / 3, 1, SHEEN);
    }
    for (dy = -32; dy <= 32; dy++) {            /* the label */
        int32_t hw = (int32_t)isqrt32((uint32_t)(32 * 32 - dy * dy)) * s / 256;
        cv_rect(cx - hw + ox, cy + dy + oy, 2 * hw + 1, 1, LABEL);
    }
    {   cv_rect(cx - 2 * s / 256 - 1 + ox, cy - 2 + oy, 4 * s / 256 + 3, 5, VINYL);   /* the spindle hole */
        if (s > 200) {                          /* its words, once it faces us */
            const char *t = side ? "SIDE B" : "SIDE A";
            mixfont = &FONT_S;
            cv_text_mix1(cx - (int32_t)text_w(&FONT_S, t) / 2 + ox, cy - 19 + oy, t, 6, side ? LINK : RGB(40, 34, 32), 256);
            cv_rect(cx - 10 + ox, cy + 10 + oy, 20, 1, side ? LINK : RGB(40, 34, 32));   /* (a rule under it, as on a label) */
        }
    }
}
/* (KS_NAME: each keepsake's name, from the story manager - firmware/gen/journey.h) */
static void keep_view_draw(uint32_t y0, int32_t ox)   /* the dashboard up close: each keepsake three times over, its name; the
                                                       * places still to come, faint outlines (eight in a journey) */
{
    int32_t oy = -(int32_t)y0, j;
    uint32_t i;
    const uint16_t DASH = RGB(30, 28, 34), LIP = RGB(46, 44, 52), INK = RGB(236, 228, 210), DIM = RGB(132, 126, 122), SLOT = RGB(58, 56, 64);
    cv_rect(ox, oy, 240, 240, DASH);                        /* (fills this strip; the rest is clipped) */
    cv_rect(ox, 30 + oy, 240, 2, LIP);
    cv_rect(ox, 114 + oy, 240, 2, LIP);
    cv_rect(ox, 198 + oy, 240, 2, LIP);
    cv_text(12 + ox, 10 + oy, &FONT_S, "KEEPSAKES", INK);
    cv_rect(12 + ox, 22 + oy, 14, 2, RGB(196, 60, 48));
    {   char t[24], *q = put_u(t, album_n); q = put_s(q, " / "); put_u(q, RUN_LEN);
        cv_text(228 - (int32_t)text_w(&FONT_S, t) + ox, 10 + oy, &FONT_S, t, DIM); }
    for (j = 0; j < (int32_t)RUN_LEN; j++) {
        int32_t cx = 4 + (j % 4) * 58, cy = j < 4 ? 40 : 124, sx = cx + 8, sy = cy + 2;
        if ((uint32_t)j < album_n) {
            uint32_t k = album[j].env % NENV;
            const char *nm = KS_NAME[k % NENV];
            for (i = 0; i < sizeof KS / sizeof KS[0]; i++)
                if (KS[i].k == k) cv_rect(sx + KS[i].dx * 3 + ox, sy + KS[i].dy * 3 + oy, KS[i].w * 3, KS[i].h * 3, KS_PAL[KS[i].c]);
            tfont = &FONT_T;
            cv_text(cx + 29 - tw_n(nm, 99) / 2 + ox, cy + 47 + oy, &FONT_T, nm, INK);
        } else {                                            /* still to come */
            cv_rect(sx + 6 + ox, sy + 12 + oy, 30, 1, SLOT); cv_rect(sx + 6 + ox, sy + 41 + oy, 30, 1, SLOT);
            cv_rect(sx + 6 + ox, sy + 12 + oy, 1, 30, SLOT); cv_rect(sx + 35 + ox, sy + 12 + oy, 1, 30, SLOT);
        }
    }
    cv_text(12 + ox, 214 + oy, &FONT_S, "PLAY TO CLOSE", DIM);
}
static void st_mask_set(void)                   /* AFTERGLOW, VELOUR, PORCH LIGHT, TIDELINE, DAYDREAM to start; RIVIERA from
                                                 * track 3, UNDERPASS from 4, OBSERVATORY from 5, FAR FIELD from 6, PARALLAX from 7 */
{
    st_mask = (1u << NSTATIONS) - 1u;
    if (play_mode != MODE_STORY) return;
    st_mask = (1u << 0) | (1u << 1) | (1u << 3) | (1u << 4) | (1u << 7);
    if (run_k >= 2u) st_mask |= 1u << 5;
    if (run_k >= 3u) st_mask |= 1u << 2;        /* (UNDERPASS: track 4) */
    if (run_k >= 4u) st_mask |= 1u << 8;
    if (run_k >= 5u) st_mask |= 1u << 6;
    if (run_k >= 6u) st_mask |= 1u << 9;
    if (!((st_mask >> station) & 1u)) station = 0;
}
/* ---- the album's cover, made from the run: a slice of each road on the tape, in the order driven, all on one
 * horizon - its sky, its land, its silhouette - the seams dithered from one to the next; one sun setting over the
 * middle, one road running in through all of them; the title, and where the journey went. */
typedef struct { uint16_t sky, land, sil; uint8_t kind; } cvr_t;
enum { CK_FLAT, CK_MESA, CK_ROWS, CK_WAVES, CK_PEAKS, CK_BLOCKS, CK_TOWERS, CK_BRIDGE, CK_HOUSES, CK_PINES, CK_TURBINES, CK_CRANE, CK_ROCKS,
       CK_ROUND, CK_CYPRESS, CK_TRUNKS };
static const cvr_t CVR[NENV] = {
    {RGB(244, 140, 60), RGB(200, 90, 50), RGB(120, 46, 32), CK_MESA},        /* desert */
    {RGB(150, 200, 230), RGB(236, 200, 80), RGB(190, 150, 50), CK_ROWS},     /* plains */
    {RGB(250, 214, 170), RGB(40, 110, 160), RGB(30, 80, 140), CK_WAVES},     /* coast */
    {RGB(150, 176, 228), RGB(70, 90, 120), RGB(40, 56, 100), CK_PEAKS},      /* mountains */
    {RGB(250, 190, 140), RGB(170, 110, 80), RGB(120, 64, 50), CK_BLOCKS},    /* town */
    {RGB(36, 36, 86), RGB(30, 30, 50), RGB(14, 14, 40), CK_TOWERS},          /* city */
    {RGB(226, 236, 248), RGB(250, 250, 252), RGB(200, 206, 220), CK_FLAT},   /* salt flats */
    {RGB(250, 190, 120), RGB(190, 70, 40), RGB(150, 50, 30), CK_MESA},       /* canyon */
    {RGB(170, 210, 230), RGB(60, 120, 160), RGB(50, 70, 100), CK_PEAKS},     /* lake */
    {RGB(240, 110, 90), RGB(30, 80, 120), RGB(150, 36, 30), CK_BRIDGE},      /* bridge */
    {RGB(250, 214, 140), RGB(140, 186, 104), RGB(90, 120, 70), CK_HOUSES},   /* suburbs */
    {RGB(210, 232, 206), RGB(36, 86, 58), RGB(24, 70, 44), CK_PINES},        /* forest */
    {RGB(130, 140, 150), RGB(84, 94, 106), RGB(60, 66, 76), CK_FLAT},        /* rain */
    {RGB(30, 26, 32), RGB(60, 52, 52), RGB(16, 12, 16), CK_FLAT},            /* tunnel */
    {RGB(140, 206, 240), RGB(110, 170, 96), RGB(250, 250, 250), CK_TURBINES},/* wind farm */
    {RGB(18, 18, 48), RGB(26, 26, 40), RGB(10, 10, 24), CK_FLAT},            /* night highway */
    {RGB(250, 190, 90), RGB(226, 164, 56), RGB(200, 140, 40), CK_ROWS},      /* wheat */
    {RGB(196, 212, 240), RGB(246, 248, 252), RGB(30, 60, 70), CK_PINES},     /* snow */
    {RGB(250, 150, 104), RGB(36, 76, 128), RGB(40, 40, 50), CK_CRANE},       /* harbour */
    {RGB(110, 170, 190), RGB(56, 66, 78), RGB(40, 46, 56), CK_ROCKS},        /* rocky coast */
    {RGB(250, 196, 150), RGB(220, 160, 140), RGB(176, 88, 96), CK_MESA},     /* painted desert */
    {RGB(250, 214, 160), RGB(150, 156, 84), RGB(204, 70, 44), CK_ROUND},     /* autumn road */
    {RGB(212, 214, 186), RGB(52, 62, 56), RGB(58, 66, 52), CK_CYPRESS},      /* lowlands */
    {RGB(228, 232, 206), RGB(92, 70, 54), RGB(140, 70, 50), CK_TRUNKS},      /* redwoods */
    {RGB(40, 120, 110), RGB(206, 218, 236), RGB(20, 32, 48), CK_PEAKS},      /* aurora road: green light over the fells, snow */
    {RGB(80, 92, 96), RGB(120, 128, 62), RGB(36, 44, 50), CK_FLAT},          /* storm plains: the dark sky, the grass */
    {RGB(130, 184, 236), RGB(226, 52, 60), RGB(250, 210, 40), CK_ROWS},      /* tulip fields: rows of red and yellow */
    {RGB(44, 30, 50), RGB(26, 24, 30), RGB(20, 18, 26), CK_TOWERS},          /* refinery: towers against the glow */
};
/* (cover_on: declared with the drawing's forward declarations) */
#define CV_HZ 104                               /* the one horizon */
#define CV_FOOT 172                             /* the picture's foot (the title below) */
static void cv_tri(int32_t cx, int32_t top, int32_t h, int32_t base, uint16_t c, int32_t oy)
{
    int32_t y;
    for (y = 0; y < h; y++) { int32_t hw = base * (y + 1) / (2 * h); cv_rect(cx - hw, top + y + oy, 2 * hw + 1, 1, c); }
}
static void cv_disc(int32_t cx, int32_t cy, int32_t r, int32_t ylim, uint16_t c, int32_t oy)   /* (rows above ylim only) */
{
    int32_t dy;
    for (dy = -r; dy <= r && cy + dy < ylim; dy++) { int32_t hw = (int32_t)isqrt32((uint32_t)(r * r - dy * dy)); cv_rect(cx - hw, cy + dy + oy, 2 * hw + 1, 1, c); }
}
static void cover_sil(uint32_t kind, int32_t x0, int32_t w, uint16_t c, uint16_t land, int32_t oy)   /* a road's silhouette on the horizon */
{
    const int32_t hz = CV_HZ;
    int32_t i;
    switch (kind) {
    case CK_MESA: cv_rect(x0 + 2, hz - 14 + oy, w - 10, 14, c); cv_rect(x0 + 6, hz - 20 + oy, w - 20 > 4 ? w - 20 : 4, 6, c); break;
    case CK_PEAKS: cv_tri(x0 + w / 2, hz - 30, 30, w + 8, c, oy); cv_tri(x0 + w / 2, hz - 30, 7, 12, RGB(250, 250, 250), oy); break;
    case CK_PINES: for (i = 0; i * 10 < w; i++) cv_tri(x0 + i * 10 + 5, hz - 22 + (i & 1) * 6, 22 - (i & 1) * 6, 10, c, oy); break;
    case CK_HOUSES: for (i = 0; i * 14 + 12 <= w; i++) { cv_rect(x0 + 2 + i * 14, hz - 8 + oy, 11, 8, c); cv_tri(x0 + 7 + i * 14, hz - 14, 6, 13, c, oy); } break;
    case CK_BLOCKS: cv_rect(x0, hz - 18 + oy, 9, 18, c); cv_rect(x0 + 10, hz - 10 + oy, 9, 10, c); cv_rect(x0 + 20, hz - 24 + oy, w - 20, 24, c);
        for (i = 0; i < 3; i++) cv_rect(x0 + 2, hz - 15 + i * 4 + oy, 2, 1, RGB(255, 220, 140));
        break;
    case CK_TOWERS: { static const uint8_t TH[3] = {34, 22, 44};
        for (i = 0; i < 3; i++) { int32_t j; cv_rect(x0 + i * 10, hz - TH[i] + oy, 9, TH[i], c);
            for (j = 4; j < TH[i] - 2; j += 6) cv_rect(x0 + i * 10 + 3, hz - TH[i] + j + oy, 1, 1, RGB(255, 200, 110)); } break; }
    case CK_TURBINES: cv_rect(x0 + 14, hz - 30 + oy, 2, 30, c); for (i = 0; i < 10; i++) cv_rect(x0 + 15 - i, hz - 30 - i / 3 + oy, 1, 1, c);
        for (i = 0; i < 8; i++) cv_rect(x0 + 15 + i, hz - 30 + i + oy, 1, 1, c);
        break;
    case CK_CRANE: cv_rect(x0 + 6, hz - 32 + oy, 3, 32, c); cv_rect(x0 + 6, hz - 32 + oy, w - 6, 3, c); break;
    case CK_ROCKS: cv_disc(x0 + 6, hz, 10, hz + 11, c, oy); cv_disc(x0 + 21, hz + 3, 9, hz + 13, c, oy); break;
    case CK_BRIDGE: cv_rect(x0, hz - 6 + oy, w, 2, c); cv_rect(x0 + 12, hz - 30 + oy, 4, 30, c); break;
    case CK_ROUND: for (i = 0; i * 14 < w; i++) { cv_rect(x0 + i * 14 + 6, hz - 10 + oy, 2, 10, RGB(96, 64, 48));
            cv_disc(x0 + i * 14 + 7, hz - 16 - (i & 1) * 4, 8, hz, i % 3 == 1 ? RGB(234, 128, 50) : i % 3 == 2 ? RGB(244, 186, 72) : c, oy); } break;
    case CK_CYPRESS: for (i = 0; i * 16 < w; i++) { cv_rect(x0 + i * 16 + 6, hz - 26 + oy, 3, 26, c); cv_rect(x0 + i * 16 + 4, hz - 3 + oy, 7, 3, c);
            cv_rect(x0 + i * 16, hz - 30 + oy, 15, 4, c); cv_rect(x0 + i * 16 + 2, hz - 33 + oy, 11, 3, c);
            cv_rect(x0 + i * 16 + 1, hz - 26 + oy, 1, 7, RGB(150, 160, 120)); cv_rect(x0 + i * 16 + 12, hz - 26 + oy, 1, 9, RGB(150, 160, 120)); } break;
    case CK_TRUNKS: for (i = 0; i * 10 < w; i++) { cv_rect(x0 + i * 10 + 2, hz - 70 + oy, 5, 70, c); cv_rect(x0 + i * 10 + 3, hz - 70 + oy, 1, 70, mix565(c, RGB(0, 0, 0), 80));
            cv_rect(x0 + i * 10, hz - 64 + (i & 1) * 10 + oy, 9, 3, RGB(46, 76, 54)); } break;
    case CK_WAVES: for (i = 0; i < 4; i++) cv_rect(x0, hz + 8 + i * 14 + oy, w, 2, mix565(land, RGB(255, 252, 240), 90)); break;
    case CK_ROWS: for (i = 0; i < 5; i++) cv_rect(x0, hz + 6 + i * 13 + oy, w, 3, mix565(land, RGB(0, 0, 0), 40)); break;
    }
}
/* ---- the cover's look, made yours on the album screen: K1 the colour, K2 the light (warm - cool), K3 its age (faded,
 * grained), K4 the sleeve it's in (ten). Kept with the run on the shelf. */
static int32_t cv_sat, cv_warm, cv_age, cv_sleeve;   /* (-8..8, -8..8, 0..10, 0..9: all 0 as it was made) */
static uint32_t cv_lbl_t, cv_lbl_k;             /* (a knob turned: which, when - its label up a moment) */
#define CV_SLEEVES 10
typedef struct { int16_t x0, y0, x1, y1, dy; uint16_t bg; } slv_t;   /* the window the picture shows through, its shift down, the sleeve */
static const slv_t SLV[CV_SLEEVES] = {
    {0, 0, 240, 172, 0, RGB(24, 26, 40)},       /* 0 as made: the picture, the dark blue band, the title */
    {14, 58, 226, 226, 54, RGB(24, 26, 40)},    /* 1 STEREO: dark, framed, the title top left */
    {22, 46, 218, 206, 42, RGB(240, 228, 204)}, /* 2 cream, a tall title, framed, three circles */
    {0, 0, 240, 240, 34, RGB(20, 20, 30)},      /* 3 haze: full bleed, softened, a thin title */
    {16, 74, 232, 232, 60, RGB(240, 228, 204)}, /* 4 cream, the picture in a quarter circle */
    {20, 72, 220, 222, 54, RGB(46, 40, 70)},    /* 5 dusk: plum, a moon, a spaced title */
    {12, 52, 228, 228, 52, RGB(24, 26, 40)},    /* 6 shrink-wrapped: a sticker, a sheen */
    {14, 14, 226, 186, 10, RGB(246, 244, 236)}, /* 7 a polaroid */
    {0, 0, 240, 172, 0, RGB(24, 26, 40)},       /* 8 as made, ring-worn */
    {0, 0, 240, 150, -10, RGB(240, 228, 204)},  /* 9 a cassette's card: stripes, the title */
};
static const char *const SLV_NAME[CV_SLEEVES] = {"AS MADE", "STEREO", "CREAM", "HAZE", "QUARTER", "DUSK", "SHRINK-WRAP", "POLAROID", "RING WEAR", "CASSETTE"};
static void cover_art(int32_t ay0, int32_t ox, uint32_t w)   /* the picture: art rows ay0..ay0+19 into the strip */
{
    int32_t oy = -ay0, x, y, n = (int32_t)(album_n ? album_n : 1u), sw = 240 / n, i;
    /* sky and land, column by column: each slice its road's colours, its last few columns dithered into the next */
    for (y = ay0; y < ay0 + 20; y++) {
        uint16_t *d = cv_px + (uint32_t)(y - ay0) * w;
        for (x = 0; x < (int32_t)w; x++) {
            int32_t ax = x - ox, s = ax / sw, f, o;
            const cvr_t *C;
            if (s >= n) s = n - 1;
            f = ax - s * sw; o = s;
            {   /* (the seam: an even ordered dither, 4 columns either side, half way at the join) */
                static const uint8_t BAY[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
                uint32_t th = BAY[y & 3][ax & 3];
                if (f >= sw - 4 && s + 1 < n) { if (th < (uint32_t)(f - (sw - 4) + 1) * 2u) o = s + 1; }
                else if (f < 4 && s > 0) { if (th < (uint32_t)(4 - f) * 2u - 1u) o = s - 1; }
            }
            C = &CVR[album[o].env % NENV];
            d[x] = swap16(y < CV_HZ ? C->sky : C->land);   /* (past the foot: the land goes on) */
        }
    }
    if (ay0 < CV_FOOT && ay0 + 20 > CV_HZ - 50) {
        cv_disc(120 + ox, CV_HZ + 10, 34, CV_HZ, RGB(255, 226, 170), oy);   /* the one sun, setting */
        for (i = 0; i < n; i++) { const cvr_t *C = &CVR[album[i].env % NENV]; cover_sil(C->kind, i * sw + ox, sw, C->sil, C->land, oy); }
        cv_rect(ox, CV_HZ + oy, 240, 1, RGB(24, 22, 28));               /* the horizon */
        for (y = CV_HZ + 1; y < CV_FOOT; y++) {                        /* the one road, running in */
            int32_t hw = 1 + (y - CV_HZ) * 40 / (CV_FOOT - CV_HZ);
            cv_rect(120 - hw + ox, y + oy, 2 * hw + 1, 1, RGB(44, 40, 46));
            if (((y - CV_HZ) / 5) % 2 == 0 && y - CV_HZ > 6) cv_rect(119 + ox, y + oy, 3, 1, RGB(255, 226, 170));
        }
    }
    if (ay0 + 20 > CV_FOOT) {                   /* (below the foot: the road runs on to the edge) */
        for (y = CV_FOOT; y < ay0 + 20; y++) {
            int32_t hw = 1 + (y - CV_HZ) * 40 / (CV_FOOT - CV_HZ);
            cv_rect(120 - hw + ox, y + oy, 2 * hw + 1, 1, RGB(44, 40, 46));
            if (((y - CV_HZ) / 5) % 2 == 0) cv_rect(119 + ox, y + oy, 3, 1, RGB(255, 226, 170));
        }
    }
}
static uint32_t cv_in(const slv_t *S, uint32_t k, int32_t x, int32_t y)   /* is this point the picture (not the sleeve)? */
{
    if (x < S->x0 || x >= S->x1 || y < S->y0 || y >= S->y1) return 0;
    if (k == 4u) { int32_t dx = x - 240, dy = y - 298; return dx * dx + dy * dy <= 224 * 224; }   /* (the quarter circle) */
    return 1;
}
static void cv_tmix(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c, int32_t a)   /* text, blended (over anything) */
{
    mixfont = f;
    cv_text_mix1(x, y, s, 99, c, a);
}
static void cv_spaced(int32_t x, int32_t y, const felucca_font_t *f, const char *s, int32_t sp, uint16_t c, int32_t a)   /* letter-spaced */
{
    char t[2] = {0, 0};
    for (; *s; s++) { t[0] = *s; cv_tmix(x, y, f, t, c, a); x += f->adv[glyph(f, (uint8_t)*s)] + sp; }
}
static int32_t cv_spaced_w(const felucca_font_t *f, const char *s, int32_t sp)
{
    int32_t w = 0, n = 0;
    for (; *s; s++, n++) w += f->adv[glyph(f, (uint8_t)*s)];
    return w + (n ? (n - 1) * sp : 0);
}
static void cover_draw(uint32_t y0, int32_t ox)   /* the cover, into this strip (ox: the strip's x, negated) */
{
    const uint32_t k = (uint32_t)cv_sleeve % CV_SLEEVES;
    const slv_t *S = &SLV[k];
    const uint16_t CREAM = RGB(252, 246, 232), INK = RGB(22, 26, 46), RED = RGB(214, 52, 44);
    int32_t oy = -(int32_t)y0, x, y, r;
    uint32_t w = cv_w, e = fm1_ms - cover_t0;
    int32_t a = e < 1500u ? 0 : e >= 4000u ? 256 : (int32_t)((e - 1500u) * 256u / 2500u);   /* (the title: none at first; then it fades in) */
    cover_art((int32_t)y0 - S->dy, ox, w);
    for (r = 0; r < 20; r++) {                  /* the sleeve around the window; the haze softened */
        uint16_t *d = cv_px + (uint32_t)r * w;
        y = (int32_t)y0 + r;
        if (k == 3u) {                          /* (haze: a wide soft blur along the row, a little darker) */
            static uint16_t tmp[240];
            int32_t s0 = 0, s1 = 0, s2 = 0, j;
            for (x = 0; x < (int32_t)w && x < 240; x++) tmp[x] = swap16(d[x]);
            for (x = 0; x < (int32_t)w && x < 240; x++) {
                s0 = s1 = s2 = 0;
                for (j = -6; j <= 6; j++) {
                    int32_t xx = x + j * 2; uint16_t c;
                    if (xx < 0) xx = 0;
                    if (xx >= (int32_t)w) xx = (int32_t)w - 1;
                    c = tmp[xx]; s0 += c >> 11; s1 += (c >> 5) & 63; s2 += c & 31;
                }
                d[x] = swap16(mix565((uint16_t)(((s0 / 13) << 11) | ((s1 / 13) << 5) | (s2 / 13)), RGB(20, 20, 30), 46));
            }
            continue;
        }
        for (x = 0; x < (int32_t)w; x++) if (!cv_in(S, k, x - ox, y)) d[x] = swap16(S->bg);
    }
    switch (k) {                                /* the sleeve's words, and its marks */
    case 0: case 8:
        if (a) { cv_tmix(12 + ox, 179 + oy, &FONT_R, "SOMEWHERE ELSE", CREAM, a); cv_rect(12 + ox, 220 + oy, 20, 3, mix565(S->bg, RED, a)); }
        break;
    case 1:
        if (a) {
            cv_tmix(14 + ox, 16 + oy, &FONT_Q, "SOMEWHERE ELSE", CREAM, a);
            cv_rect(14 + ox, 40 + oy, 16, 2, mix565(S->bg, RED, a));
            cv_tmix(226 - text_w(&FONT_S, "STEREO") + ox, 14 + oy, &FONT_S, "STEREO", CREAM, a * 3 / 4);
            cv_tmix(226 - text_w(&FONT_S, "FM-0827") + ox, 26 + oy, &FONT_S, "FM-0827", CREAM, a * 3 / 4);
        }
        break;
    case 2: {
        int32_t tw = cv_spaced_w(&FONT_Q, "SOMEWHERE ELSE", 3);
        static const uint16_t DOT[3] = {RGB(240, 160, 130), RGB(214, 72, 56), RGB(214, 52, 44)};
        if (a) cv_spaced(120 - tw / 2 + ox, 16 + oy, &FONT_Q, "SOMEWHERE ELSE", 3, INK, a);
        for (x = 0; x < 3; x++) cv_disc(111 + x * 10 + ox, 222, 5, 240, DOT[x], oy);
        break; }
    case 3:
        if (a) cv_tmix(228 - text_w(&FONT_T, "SOMEWHERE ELSE") + ox, 16 + oy, &FONT_T, "SOMEWHERE ELSE", CREAM, a);
        break;
    case 4:
        if (a) {
            cv_tmix(14 + ox, 12 + oy, &FONT_P, "SOMEWHERE", INK, a); cv_tmix(14 + ox, 36 + oy, &FONT_P, "ELSE", INK, a);
            cv_rect(14 + ox, 64 + oy, 20, 3, mix565(S->bg, RED, a));
        }
        break;
    case 5:
        cv_disc(206 + ox, 24, 10, 240, RGB(240, 228, 204), oy);
        if (a) cv_spaced(20 + ox, 48 + oy, &FONT_N, "SOMEWHERE ELSE", 2, CREAM, a);
        break;
    case 6: {
        static const char *const ST[2] = {"8", "TRACKS"};
        if (a) { cv_tmix(12 + ox, 16 + oy, &FONT_Q, "SOMEWHERE ELSE", CREAM, a); cv_rect(12 + ox, 40 + oy, 16, 2, mix565(S->bg, RED, a)); }
        cv_disc(206 + ox, 32, 28, 240, RGB(234, 110, 80), oy);
        for (x = 0; x < 2; x++) cv_tmix(206 - text_w(&FONT_S, ST[x]) / 2 + ox, 18 + x * 12 + oy, &FONT_S, ST[x], INK, 256);
        break; }
    case 7:
        if (a) cv_tmix(18 + ox, 200 + oy, &FONT_N, "somewhere else", RGB(60, 64, 90), a);
        break;
    case 9: {
        static const uint16_t STRIPE[4] = {RGB(244, 180, 70), RGB(236, 120, 50), RGB(214, 52, 44), RGB(120, 40, 60)};
        for (x = 0; x < 4; x++) cv_rect(ox, 154 + x * 6 + oy, 240, 4, STRIPE[x]);
        if (a) { cv_tmix(12 + ox, 186 + oy, &FONT_P, "SOMEWHERE ELSE", INK, a); cv_tmix(12 + ox, 216 + oy, &FONT_S, "SIDE A  /  SIDE B", RGB(90, 84, 90), a); }
        break; }
    }
    /* the look: colour, light, age - over all of it (the sleeve is printed too) */
    if (cv_sat || cv_warm || cv_age || k == 6u || k == 8u) {
        int32_t sat = 256 + cv_sat * 32, wm = cv_warm * 5, fade = cv_age * 14, gr = cv_age * 3;
        for (r = 0; r < 20; r++) {
            uint16_t *d = cv_px + (uint32_t)r * w;
            y = (int32_t)y0 + r;
            for (x = 0; x < (int32_t)w; x++) {
                uint16_t c = swap16(d[x]);
                int32_t ax = x - ox, R = (c >> 11) << 3, G = ((c >> 5) & 63) << 2, B = (c & 31) << 3, l;
                l = (R * 77 + G * 150 + B * 29) >> 8;
                R = l + (R - l) * sat / 256; G = l + (G - l) * sat / 256; B = l + (B - l) * sat / 256;
                R += wm; G += wm / 3; B -= wm;
                if (k == 6u && ax + y * 130 / 240 > 150 && ax + y * 130 / 240 < 190) { R += 26; G += 26; B += 26; }   /* (the wrap's sheen) */
                if (k == 8u) {                  /* (ring wear: the record's circle, the corners rubbed) */
                    int32_t dx = ax - 120, dy = y - 120, q = dx * dx + dy * dy;
                    uint32_t h = (uint32_t)(ax * 7919 + y * 104729) * 2654435761u >> 27;
                    if (q > 98 * 98 && q < 106 * 106 && h > 10u) { R += 22; G += 20; B += 16; }
                    if ((ax < 8 || ax > 231) && (y < 8 || y > 231) && h > 8u) { R += 40; G += 36; B += 30; }
                }
                if (fade) { R += (240 - R) * fade / 256; G += (228 - G) * fade / 256; B += (204 - B) * fade / 256; }
                if (gr) { int32_t h = (int32_t)((uint32_t)(ax * 374761393 + y * 668265263) * 2246822519u >> 26) - 32; R += h * gr / 32; G += h * gr / 32; B += h * gr / 32; }
                R = R < 0 ? 0 : R > 255 ? 255 : R; G = G < 0 ? 0 : G > 255 ? 255 : G; B = B < 0 ? 0 : B > 255 ? 255 : B;
                d[x] = swap16(RGB(R, G, B));
            }
        }
    }
    if (cover_on && run_phase == RP_ALBUM) {    /* the album's own cover: the knobs' note; PLAY to keep it */
        const uint16_t PAN = RGB(14, 14, 22), TX = RGB(236, 228, 214), AMB = RGB(214, 170, 90);
        if (cov_saved_t) {
            if (y0 < 24u) { cv_rect(6 + ox, 4 + oy, 172, 15, PAN); cv_tmix(10 + ox, 7 + oy, &FONT_S, "SAVED TO YOUR SHELF", AMB, 256); }
        } else if (cov_tip == 1u) {             /* (the note: what the knobs do) */
            cv_rect(16 + ox, 64 + oy, 208, 100, PAN);
            cv_rect(16 + ox, 64 + oy, 208, 1, AMB);
            cv_tmix(26 + ox, 72 + oy, &FONT_T, "Make the cover yours", TX, 256);
            cv_tmix(26 + ox, 98 + oy, &FONT_S, "K1 COLOR", TX, 256); cv_tmix(124 + ox, 98 + oy, &FONT_S, "K2 LIGHT", TX, 256);
            cv_tmix(26 + ox, 114 + oy, &FONT_S, "K3 AGE", TX, 256); cv_tmix(124 + ox, 114 + oy, &FONT_S, "K4 SLEEVE", TX, 256);
            cv_tmix(26 + ox, 140 + oy, &FONT_S, "PLAY: SAVE TO YOUR SHELF", AMB, 256);
        } else if (cov_tip == 2u && !(cv_lbl_t && fm1_ms - cv_lbl_t < 1600u) && y0 < 24u) {   /* (editing: the way out, small) */
            cv_rect(6 + ox, 4 + oy, 120, 15, PAN); cv_tmix(10 + ox, 7 + oy, &FONT_S, "PLAY: SAVE", AMB, 256);
        }
    }
    if (cv_lbl_t && fm1_ms - cv_lbl_t < 1600u && y0 < 24u) {   /* a knob turned: what it is now */
        char t[32], *q = t;
        int32_t v = cv_lbl_k == 0u ? cv_sat : cv_lbl_k == 1u ? cv_warm : cv_age, j;
        static const char *const KN[4] = {"COLOR", "LIGHT", "AGE", "SLEEVE"};
        cv_rect(6 + ox, 4 + oy, 160, 15, RGB(14, 14, 22));
        cv_tmix(10 + ox, 7 + oy, &FONT_S, KN[cv_lbl_k & 3u], RGB(236, 228, 214), 256);
        if (cv_lbl_k == 3u) { q = put_u(t, (uint32_t)cv_sleeve + 1u); q = put_s(q, " "); put_s(q, SLV_NAME[k]); cv_tmix(76 + ox, 7 + oy, &FONT_S, t, RGB(214, 170, 90), 256); }
        else {                                  /* (a little meter: the middle as made) */
            int32_t lo = cv_lbl_k == 2u ? 0 : -8, hi = cv_lbl_k == 2u ? 10 : 8;
            for (j = lo; j <= hi; j++) cv_rect(76 + (j - lo) * 5 + ox, 8 + oy, 3, 7, j == v ? RGB(214, 170, 90) : (j == 0 ? RGB(90, 88, 100) : RGB(48, 48, 62)));
        }
    }
}
static void cover_turn(uint32_t kn, int32_t d)   /* a knob turned on the cover */
{
    if (!d) return;
    if (cover_on && run_phase == RP_ALBUM && cov_tip != 2u) cov_tip = 2u;   /* (they've found the knobs: the note goes) */
    if (kn == 0u) { cv_sat += d; if (cv_sat < -8) cv_sat = -8; if (cv_sat > 8) cv_sat = 8; }
    else if (kn == 1u) { cv_warm += d; if (cv_warm < -8) cv_warm = -8; if (cv_warm > 8) cv_warm = 8; }
    else if (kn == 2u) { cv_age += d; if (cv_age < 0) cv_age = 0; if (cv_age > 10) cv_age = 10; }
    else cv_sleeve = (cv_sleeve + CV_SLEEVES * 4 + d) % CV_SLEEVES;
    cv_lbl_t = fm1_ms ? fm1_ms : 1u; cv_lbl_k = kn; full_redraw = 1;
    cover_t0 = fm1_ms - 4000u;                  /* (the title in at once while you work) */
}
/* ---- the shelf: every finished run's album kept (the ten latest) - its roads in order (its cover), how long it was on
 * each station, the notes you played. Saved at the album, in blob 4. */
#define SHELF_N 10u
#define SHELF_MAGIC 0x53484C46u                 /* "SHLF" */
typedef struct { uint8_t n, sleeve; uint16_t notes; uint8_t env[RUN_LEN], pct[NSTATIONS]; int8_t look[3]; } shelf_run_t;   /* (look: colour, light, age - 0 as made) */
typedef struct { uint32_t magic, ver, n, trinkets; shelf_run_t r[SHELF_N]; } shelf_t;   /* (trinkets: a bit for each road's keepsake, ever collected) */
static uint32_t shelf_dirty;                    /* (a new trinket: the shelf saved at the next fork) */
static shelf_t shelf;
static uint32_t trinkets_found(void) { return shelf.trinkets; }
static uint32_t shelf_sel;                      /* (the one chosen on the shelf) */
typedef struct { uint8_t n, sleeve; uint16_t notes; uint8_t env[RUN_LEN], pct[9]; int8_t look[3]; } shelf_run9_t;   /* (ver 2: nine stations) */
typedef struct { uint32_t magic, ver, n, trinkets; shelf_run9_t r[SHELF_N]; } shelf9_t;
static void shelf_load(void)
{
    static shelf9_t o;
    uint32_t i;
    if (blob_load(4, &shelf, sizeof shelf) == 0 && shelf.magic == SHELF_MAGIC && shelf.ver == 3u && shelf.n <= SHELF_N) return;
    memset(&shelf, 0, sizeof shelf); shelf.magic = SHELF_MAGIC; shelf.ver = 3u;
    if (blob_load(4, &o, sizeof o) == 0 && o.magic == SHELF_MAGIC && o.ver == 2u && o.n <= SHELF_N) {   /* (the old shelf, brought over) */
        shelf.n = o.n; shelf.trinkets = o.trinkets;
        for (i = 0; i < SHELF_N; i++) {
            shelf_run_t *r = &shelf.r[i];
            const shelf_run9_t *q = &o.r[i];
            r->n = q->n; r->sleeve = q->sleeve; r->notes = q->notes;
            memcpy(r->env, q->env, sizeof r->env); memcpy(r->pct, q->pct, sizeof q->pct); memcpy(r->look, q->look, sizeof r->look);
        }
        shelf_dirty = 1;
    }
}
static void shelf_add(uint32_t drop)            /* the run just finished, onto the shelf (newest first; a full shelf: drop, replaced) */
{
    shelf_run_t r;
    uint32_t t, k, notes = 0;
    if (!album_n) return;
    memset(&r, 0, sizeof r);
    r.n = (uint8_t)album_n;
    for (t = 0; t < album_n && t < RUN_LEN; t++) {
        r.env[t] = album[t].env;
        for (k = 0; k < NSTATIONS; k++) notes += album[t].notes[k];
    }
    for (k = 0; k < NSTATIONS; k++) {           /* its share of the run, averaged over the tracks */
        uint32_t s = 0;
        for (t = 0; t < album_n && t < RUN_LEN; t++) s += album[t].pct[k];
        r.pct[k] = (uint8_t)(s / album_n);
    }
    r.notes = (uint16_t)(notes > 65535u ? 65535u : notes);
    r.sleeve = (uint8_t)cv_sleeve; r.look[0] = (int8_t)cv_sat; r.look[1] = (int8_t)cv_warm; r.look[2] = (int8_t)cv_age;   /* (its cover, as you made it) */
    for (t = (shelf.n < SHELF_N ? shelf.n : (drop < SHELF_N ? drop : SHELF_N - 1u)); t > 0u; t--) shelf.r[t] = shelf.r[t - 1u];
    shelf.r[0] = r;
    if (shelf.n < SHELF_N) shelf.n++;
    au_hold();
    (void)blob_save(4, &shelf, sizeof shelf);
    au_mute = 0;
    shelf_dirty = 0;
#ifdef DINGHY_HOST
    printf("%6u ms  onto the shelf (%u kept): %u roads, %u notes\n", (unsigned)fm1_ms, (unsigned)shelf.n, (unsigned)r.n, (unsigned)r.notes);
#endif
}
static void cover_keep(uint32_t i)               /* the cover's look, onto the run on the shelf (saved if changed) */
{
    shelf_run_t *r;
    if (i >= shelf.n) return;
    r = &shelf.r[i];
    if (r->sleeve == (uint8_t)cv_sleeve && r->look[0] == cv_sat && r->look[1] == cv_warm && r->look[2] == cv_age) return;
    r->sleeve = (uint8_t)cv_sleeve; r->look[0] = (int8_t)cv_sat; r->look[1] = (int8_t)cv_warm; r->look[2] = (int8_t)cv_age;
    au_hold();
    (void)blob_save(4, &shelf, sizeof shelf);
    au_mute = 0;
#ifdef DINGHY_HOST
    printf("%6u ms  cover look kept: sleeve %u, colour %d, light %d, age %d\n", (unsigned)fm1_ms, (unsigned)cv_sleeve, (int)cv_sat, (int)cv_warm, (int)cv_age);
#endif
}
static void shelf_mini(const shelf_run_t *r, int32_t x0, int32_t y0, int32_t sz, int32_t ox, int32_t oy)   /* a run's cover, small */
{
    int32_t x, hz = y0 + sz * 3 / 5, n = r->n ? r->n : 1;
    for (x = 0; x < sz; x++) {
        const cvr_t *C = &CVR[r->env[x * n / sz] % NENV];
        cv_rect(x0 + x + ox, y0 + oy, 1, hz - y0, C->sky);
        cv_rect(x0 + x + ox, hz + oy, 1, y0 + sz - hz, C->land);
    }
    cv_rect(x0 + ox, hz + oy, sz, 1, RGB(24, 22, 28));
    for (x = 0; x < y0 + sz - hz - 1; x++) {    /* the road */
        int32_t hw = x * sz / 5 / (y0 + sz - hz);
        cv_rect(x0 + sz / 2 - hw + ox, hz + 1 + x + oy, 2 * hw + 1, 1, RGB(44, 40, 46));
    }
}
static const char *const ROAD_NICE[NENV];
static void ks_sprite(uint32_t k, int32_t x, int32_t y, int32_t sc, int32_t ox, int32_t oy, uint32_t found)   /* a keepsake, sc times */
{
    uint32_t i;
    if (!found) {                               /* (not yet: an empty place) */
        cv_rect(x + ox, y + 13 * sc + oy, 14 * sc, 1, RGB(58, 60, 80));
        return;
    }
    for (i = 0; i < sizeof KS / sizeof KS[0]; i++)
        if (KS[i].k == k) cv_rect(x + KS[i].dx * sc + ox, y + KS[i].dy * sc + oy, KS[i].w * sc, KS[i].h * sc, KS_PAL[KS[i].c]);
}
static void trink_draw(uint32_t y0, int32_t ox)  /* every road's keepsake, in its place once found; the one highlighted, told */
{
    int32_t oy = -(int32_t)y0, j;
    uint32_t c = 0, k;
    char t[40], *q;
    const uint16_t INK = RGB(236, 228, 214), DIM = RGB(140, 136, 146);
    for (k = 0; k < NENV; k++) c += (shelf.trinkets >> k) & 1u;
    cv_rect(ox, oy, 240, 240, RGB(24, 26, 40));
    cv_text(10 + ox, 6 + oy, &FONT_P, "TRINKETS", RGB(252, 246, 232));
    cv_rect(10 + ox, 32 + oy, 16, 2, RGB(214, 52, 44));
    q = put_u(t, c * 100u / NENV); put_s(q, "%");
    cv_text(228 - (int32_t)text_w(&FONT_P, t) + ox, 6 + oy, &FONT_P, t, RGB(252, 246, 232));
    for (j = 0; j < (int32_t)NENV; j++) {        /* the places: seven across, four down */
        int32_t x = 8 + (j % 7) * 33, y = 42 + (j / 7) * 34;
        uint32_t f = (shelf.trinkets >> j) & 1u;
        if (f && (uint32_t)j == trink_sel) cv_rect(x - 2 + ox, y - 3 + oy, 32, 34, RGB(58, 62, 86));
        ks_sprite((uint32_t)j, x, y, 2, ox, oy, f);
    }
    if ((shelf.trinkets >> trink_sel) & 1u) {   /* what it is, and where it came from */
        cv_rect(ox, 184 + oy, 240, 1, RGB(58, 60, 80));
        mixfont = &FONT_T; c_road_shadow = RGB(0, 0, 0);
        cv_text(10 + ox, 192 + oy, &FONT_T, KS_NAME[trink_sel % NENV], INK);
        q = put_s(t, "Collected from "); put_s(q, ROAD_NICE[trink_sel % NENV]);
        cv_text(10 + ox, 212 + oy, &FONT_T, t, DIM);
    } else cv_text(10 + ox, 200 + oy, &FONT_S, c ? "" : "NONE FOUND YET", DIM);
}
static void trink_step(int32_t d)               /* the highlight: to the next one found */
{
    uint32_t k, s = trink_sel;
    if (!shelf.trinkets) return;
    for (k = 0; k < NENV; k++) {
        s = (s + NENV + (d > 0 ? 1u : NENV - 1u)) % NENV;
        if ((shelf.trinkets >> s) & 1u) { trink_sel = s; return; }
    }
}
static void rep_draw(uint32_t y0, int32_t ox)   /* the shelf full: which album this one replaces */
{
    int32_t oy = -(int32_t)y0, i;
    const uint16_t INK = RGB(236, 228, 214), DIM = RGB(140, 136, 146), AMB = RGB(214, 170, 90);
    cv_rect(ox, oy, 240, 240, RGB(24, 26, 40));
    cv_tmix(10 + ox, 6 + oy, &FONT_P, "THE SHELF IS FULL", RGB(252, 246, 232), 256);
    cv_rect(10 + ox, 32 + oy, 16, 2, RGB(214, 52, 44));
    cv_tmix(10 + ox, 40 + oy, &FONT_S, "THIS ALBUM REPLACES...", DIM, 256);
    for (i = 0; i < (int32_t)shelf.n; i++) {
        int32_t x = 10 + (i % 5) * 45, y = 58 + (i / 5) * 44;
        if ((uint32_t)i == cov_rsel) cv_rect(x - 2 + ox, y - 2 + oy, 42, 42, INK);
        shelf_mini(&shelf.r[i], x, y, 38, ox, oy);
    }
    if (cov_rsel < shelf.n) {                   /* (the one chosen: how it went) */
        char t[32], *q;
        q = put_s(t, "NOTES PLAYED  "); put_u(q, shelf.r[cov_rsel].notes);
        cv_tmix(10 + ox, 158 + oy, &FONT_S, t, DIM, 256);
    }
    if (cov_rsel >= shelf.n) cv_rect(8 + ox, 176 + oy, 132, 16, INK);
    cv_tmix(12 + ox, 179 + oy, &FONT_S, "DON'T KEEP IT", cov_rsel >= shelf.n ? RGB(24, 26, 40) : DIM, 256);
    cv_tmix(10 + ox, 220 + oy, &FONT_S, cov_rsel >= shelf.n ? "PLAY: CHOOSE   HOME: BACK" : "PLAY: REPLACE   HOME: BACK", AMB, 256);
}
static void shelf_draw(uint32_t y0, int32_t ox)  /* the shelf: the covers; the one chosen, framed; what it was */
{
    int32_t oy = -(int32_t)y0, i;
    const uint16_t INK = RGB(236, 228, 214), DIM = RGB(140, 136, 146);
    cv_rect(ox, oy, 240, 240, RGB(24, 26, 40));
    cv_text(10 + ox, 6 + oy, &FONT_P, "THE SHELF", RGB(252, 246, 232));
    cv_rect(10 + ox, 32 + oy, 16, 2, RGB(214, 52, 44));
    for (i = 0; i <= (int32_t)shelf.n; i++) {    /* the covers, then the trinkets */
        int32_t x = 10 + (i % 5) * 45, y = 42 + (i / 5) * 44;
        if ((uint32_t)i == shelf_sel) cv_rect(x - 2 + ox, y - 2 + oy, 42, 42, INK);
        if (i < (int32_t)shelf.n) shelf_mini(&shelf.r[i], x, y, 38, ox, oy);
        else {                                  /* the trinkets: a box, one of them in it */
            uint32_t j, k = 11u;
            cv_rect(x + ox, y + oy, 38, 38, RGB(40, 42, 60));
            for (j = 0; j < NENV; j++) if ((shelf.trinkets >> j) & 1u) { k = j; break; }
            ks_sprite(k, x + 5, y + 5, 2, ox, oy, (shelf.trinkets >> k) & 1u);
        }
    }
    if (shelf_sel >= shelf.n) {                 /* the trinkets chosen */
        char t[24], *q;
        uint32_t c = 0, j;
        for (j = 0; j < NENV; j++) c += (shelf.trinkets >> j) & 1u;
        cv_text(10 + ox, 182 + oy, &FONT_S, "TRINKETS", INK);
        q = put_u(t, c * 100u / NENV); put_s(q, "% FOUND");
        cv_text(10 + ox, 198 + oy, &FONT_S, t, DIM);
        cv_text(10 + ox, 224 + oy, &FONT_S, "PLAY: OPEN", DIM);
    } else if (shelf.n) {                       /* the one chosen: the stations it was on, the notes */
        const shelf_run_t *r = &shelf.r[shelf_sel % shelf.n];
        uint32_t used = 0, row, k, best;
        char t[32], *q;
        q = put_s(t, "NOTES PLAYED  "); put_u(q, r->notes);
        cv_text(10 + ox, 178 + oy, &FONT_S, t, INK);
        for (row = 0; row < 3u; row++) {
            best = NSTATIONS;
            for (k = 0; k < NSTATIONS; k++) if (!((used >> k) & 1u) && r->pct[k] && (best == NSTATIONS || r->pct[k] > r->pct[best])) best = k;
            if (best == NSTATIONS) break;
            used |= 1u << best;
            cv_text(10 + ox, 192 + (int32_t)row * 12 + oy, &FONT_S, ST_NAME[best], DIM);
            cv_rect(112 + ox, 195 + (int32_t)row * 12 + oy, r->pct[best] * 90 / 100 + 1, 5, RGB(214, 52, 44));
            q = put_u(t, r->pct[best]); put_s(q, "%");
            cv_text(206 + ox, 192 + (int32_t)row * 12 + oy, &FONT_S, t, DIM);
        }
        cv_text(10 + ox, 228 + oy, &FONT_S, "PLAY: ITS COVER", DIM);
    }
}
#include "fourtrack.c"

static void title_pop_draw(uint32_t y0, int32_t ox)
{
    static const char *const O[2] = {"CONTINUE", "NEW STORY"};
    int32_t oy = -(int32_t)y0, k;
    const uint16_t SEA = RGB(30, 84, 92), CREAM = RGB(240, 228, 204);
    if (y0 + 20u <= 72u || y0 >= 172u) return;
    cv_rect(48 + ox, 74 + oy, 144, 96, CREAM);
    cv_rect(50 + ox, 76 + oy, 140, 92, SEA);
    cv_tmix(120 - (int32_t)text_w(&FONT_T, "Your journey") / 2 + ox, 82 + oy, &FONT_T, "Your journey", RGB(150, 196, 196), 256);
    for (k = 0; k < 2; k++) {
        int32_t w = (int32_t)text_w(&FONT_Q, O[k]), x = 120 - w / 2, y = 106 + k * 28;
        if ((uint32_t)k == title_pop_sel) { cv_rect(x - 6 + ox, y - 2 + oy, w + 12, 24, CREAM); cv_tmix(x + ox, y + oy, &FONT_Q, O[k], SEA, 256); }
        else cv_tmix(x + ox, y + oy, &FONT_Q, O[k], CREAM, 256);
    }
}

static uint32_t title_opts(uint8_t *ids)        /* the title's options: CONT. (a run saved), STORY, DRIVE, SHELF (always: the trinkets
                                                 * are there from the start, the albums as runs are kept), GROOVE (FOUR TRACK) */
{
    uint32_t n = 0;
    ids[n++] = 1; ids[n++] = 2;                 /* (a journey to go back to: STORY asks - continue, or a new one) */
    ids[n++] = 3; ids[n++] = 4;
    return n;
}
static void run_new(void)
{
    st_reset(); nfrag = 0; frag_heard = 0; place = 0; echo_on = 0; nimp = 0; tut_i = 0; tut_off = 0; pop_on = 0;
    play_mode = MODE_STORY; run_phase = RP_PROLOGUE; station = 0; found_st = 0xFFu; run_k = 0; album_n = 0; run_env = ENV_SUBURBS;
    run_salt = fm1_ms * 2654435761u + 0x9E37u;
    cm_home = (run_salt >> 11) % 12u;            /* the journey's home key */
}
static void run_continue(void)
{
    ss = rsv.ss; station = rsv.station % NSTATIONS; run_k = rsv.run_k; run_env = rsv.env % NENV; album_n = rsv.album_n;
    run_salt = rsv.salt; memcpy(album, rsv.album, sizeof album);
    play_mode = MODE_STORY; st_mask_set();
    cm_home = (run_salt >> 11) % 12u;
    play_mode = MODE_STORY; nfrag = 0; frag_heard = 0;
}
static uint32_t road_mq;                        /* (this road's distance: mph x ms; 110000 to a story mile, half a mile a second at 55) */
static void drive_begin(uint32_t env)           /* onto a road: the car rolling, the radio on */
{
    road_mq = 0; fin_t0 = 0; brake0 = 0; brake_k = 256;
    drive_ms = 0; cam_u = 0; booth_st = 0; booth_z = 0; pull = 0; moving = 1; ev_on = 0; jam_st = 0;
    lm_on[0] = lm_on[1] = 0; moon_on = 0; cu_on = 0; paused = 0; enc_hold = 0; mid_done = 0;
    memset(pr_on, 0, sizeof pr_on);
    load_bg(BG_ENV0 + env);
    gmode = G_DRIVE; cab_on = 1; dash_dirty = 1; spd = 0; full_redraw = 1;
    cam_tick = eng_tick; cam_acc = 0;
    au_gain = 256; music = M_RADIO;
    if (tape_drive) tp_play();                   /* (FOUR TRACK: the tape instead of the radio) */
    else play_song(ST_CM(station), echo_on ? PH_ECHO : PH_NONE);
}
static void stretch_start(uint32_t env)         /* one stretch of the run: a road, a song */
{
    run_env = env;
    st_apply(ST_ON_ROAD);                       /* the script kit's leg of road: legs +1, the time, the weather... */
    ss.en[EN_ROAD] = (uint8_t)env;
    ss.num[NV_ACT] = (int16_t)(RUN_CHAPTER[run_k % RUN_LEN] + 1u);   /* the chapter */
    if (env == ENV_RAIN || env == ENV_STORM) ss.en[EN_WEATHER] = EV_WEATHER_RAIN;
    if (env == ENV_SNOW) ss.en[EN_WEATHER] = EV_WEATHER_SNOW;
    if (env == ENV_NIGHTHWY || env == ENV_AURORA || env == ENV_REFINERY) ss.en[EN_TIME] = EV_TIME_MIDNIGHT;
    run_phase = RP_DRIVE;
    memset(heard_ticks, 0, sizeof heard_ticks); memset(heard_notes, 0, sizeof heard_notes); heard_last = 0; nimp = 0;
    {   uint32_t was = st_mask, k;            /* a new frequency, found at the start of this road */
        st_mask_set();
        found_st = 0xFFu;
        for (k = 0; k < NSTATIONS; k++) if (((st_mask & ~was) >> k) & 1u) found_st = k;
        found_t = fm1_ms;
    }
    echo_on = 0;
    if (nfrag >= 2u && run_k >= 2u) {           /* an echo: something you played a while ago (not the last road's) */
        uint32_t h = hash2(run_salt, run_k * 31u + 9u);
        if (h % 100u < 12u + 5u * run_k || run_k + 1u == RUN_LEN) { echo_on = 1; echo_idx = (h >> 8) % (nfrag - 1u); }
    }
    echo_final = run_k + 1u == RUN_LEN && nfrag;   /* the last road: the first melody, then something you played */
    if (echo_final) echo_on = 1;
#ifdef DINGHY_HOST
    if (echo_on && !echo_final) printf("%6u ms  ECHO: phrase %u of %u comes back on this road\n", (unsigned)fm1_ms, (unsigned)(echo_idx + 1u), (unsigned)nfrag);
    if (echo_final) printf("%6u ms  LAST ROAD: home key, the first melody and your last phrase come back (%u kept)\n", (unsigned)fm1_ms, (unsigned)nfrag);
#endif
#ifdef DINGHY_HOST
    printf("%6u ms  STRETCH %u: %s on %s\n", (unsigned)fm1_ms, (unsigned)(run_k + 1u), ROAD_NAME[env], ST_NAME[station]);
#endif
    drive_begin(env);
}
/* ---- the journey (the story manager): at the end of tracks 2, 5 and 8, the place's story card - cream, its title in a
 * serif, the miles come, its keepsake on the ground line - then its encounter, a line at a time; the other tracks, on. */
#define JE_SCENE 0xFFFEu                        /* (card_scene: the journey's encounter follows the card) */
#define JE_CARD 0xFEu                           /* (card_art: the journey's card, drawn, not a picture) */
static uint32_t je_on, je_i, je_br;             /* (a story on: which; the branch chosen) */
static void cv_tmix(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c, int32_t a);
static uint32_t je_road;                        /* (this text: a road place's or the Edge of Town's - subtitles, no card) */
static uint32_t je_find(uint32_t env, uint32_t track)   /* this place's text, if it has one for this track */
{
    uint32_t j;
    for (j = 0; j < JE_N; j++)
        if (JE[j].env == env && (JE[j].ni || JE[j].no)
            && (JE[j].track == track || (JE[j].track == 0u && (track == 3u || track == 4u || track == 6u || track == 7u)))) return j;
    return JE_N;
}
static uint32_t run_miles(void)                 /* the miles this journey has come (each finished road's, kept on the tape) */
{
    uint32_t i, m = 0;
    for (i = 0; i < album_n && i < RUN_LEN; i++) m += (uint32_t)album[i].pad[0] | ((uint32_t)album[i].pad[1] << 8);
    return m;
}
static void gcard_draw(uint32_t y0, int32_t ox) /* the story card */
{
    const je_t *J = &JE[je_i % JE_N];
    const uint16_t PAPER = RGB(244, 240, 230), INK = RGB(40, 34, 30), MUTE = RGB(110, 100, 90), RULE = RGB(196, 188, 172);
    int32_t oy = -(int32_t)y0, w, i, x0, minx = 14, maxx = 0, bot = 0, S = 4, base = 200;
    char t[64], *q = t;
    const char *s;
    uint32_t k = J->env % NENV;
    cv_rect(ox, oy, 240, 240, PAPER);
    for (s = JE_STR[J->title]; *s && q < t + 60; s++) { *q++ = *s; if (*s == ' ' && q < t + 60) *q++ = ' '; }   /* (the title, its words spaced) */
    *q = 0;
    w = text_w(&FONT_G, t);
    if (w > 228) { q = put_s(t, JE_STR[J->title]); w = text_w(&FONT_G, t); }   /* (too long spaced: plainly) */
    cv_tmix(120 - w / 2 + ox, 44 + oy, &FONT_G, t, INK, 256);
    cv_rect(112 + ox, 66 + oy, 16, 1, INK);
    q = put_s(t, "a story from mile "); put_u(q, J->mile ? J->mile : run_miles());   /* (the mile set in the story, or the journey's) */
    cv_tmix(120 - text_w(&FONT_I, t) / 2 + ox, 72 + oy, &FONT_I, t, MUTE, 256);
    for (i = 0; i < (int32_t)(sizeof KS / sizeof KS[0]); i++) if (KS[i].k == k) {   /* the keepsake's size, to stand it centred */
        if (KS[i].dx < minx) minx = KS[i].dx;
        if (KS[i].dx + KS[i].w > maxx) maxx = KS[i].dx + KS[i].w;
        if (KS[i].dy + KS[i].h > bot) bot = KS[i].dy + KS[i].h;
    }
    x0 = 120 - (maxx - minx) * S / 2 - minx * S;
    for (i = 0; i < (int32_t)(sizeof KS / sizeof KS[0]); i++) if (KS[i].k == k) {   /* its long shadow: a low sun on the left */
        int32_t yy;
        for (yy = KS[i].dy; yy < KS[i].dy + KS[i].h; yy++) {
            int32_t hh = (bot - yy) * S;
            cv_rect(x0 + KS[i].dx * S + hh * 8 / 5 + ox, base - 2 + hh / 16 + oy, KS[i].w * S, 2, RULE);
        }
    }
    for (i = 0; i < (int32_t)(sizeof KS / sizeof KS[0]); i++) if (KS[i].k == k) {
        uint16_t c = KS_PAL[KS[i].c];
        if ((c >> 11) > 25u && ((c >> 5) & 63u) > 50u && (c & 31u) > 25u) c = mix565(c, RGB(120, 108, 96), 150);   /* (too pale for the cream: deepened) */
        cv_rect(x0 + KS[i].dx * S + ox, base - (bot - KS[i].dy) * S + oy, KS[i].w * S, KS[i].h * S, c);
    }
    cv_rect(ox, base + oy, 240, 1, RULE);
}
/* the story place's close-up (the thematic page): its opening lines set into the dark at the top */
static const uint8_t TH_FOR[NENV] = {[ENV_PLAINS] = ART_TH_PLAINS, [ENV_TOWN] = ART_TH_TOWN, [ENV_WHEAT] = ART_TH_WHEAT,
    [ENV_MOUNTAINS] = ART_TH_MOUNTAINS, [ENV_CITY] = ART_TH_CITY, [ENV_PAINTEDDESERT] = ART_TH_PAINTED,
    [ENV_DESERT] = ART_TH_DESERT, [ENV_COAST] = ART_TH_COAST, [ENV_LAKE] = ART_TH_LAKE, [ENV_ROCKCOAST] = ART_TH_COAST,
    [ENV_REDWOODS] = ART_TH_REDWOODS};   /* (the Rocky Coast borrows the coast's) */
static uint32_t je_seg;                         /* (0: the close-up's page, 1: the Polaroid's) */
static void je_part(uint32_t seg, uint32_t *n0, uint32_t *nn, uint32_t *chooses)   /* which lines a page tells */
{
    const je_t *J = &JE[je_i % JE_N];
    uint32_t h = je_road ? J->ni : J->ni <= 1u ? J->ni : (J->ni + 1u) / 2u;   /* (on the road: no pages to share them between) */
    if (J->no) { *chooses = !seg; *n0 = seg ? J->bi[je_br & 3u] : J->li; *nn = seg ? J->bn[je_br & 3u] : J->ni; }   /* the opening and its choice; then the branch */
    else { *chooses = 0; *n0 = J->li + (seg ? h : 0u); *nn = seg ? J->ni - h : h; }                                /* (no choice: the lines shared) */
}
static void pol_draw(uint32_t y0, int32_t ox)  /* the Polaroid: the road, small, in a white frame on a dark table; the place's name */
{
    const je_t *J = &JE[je_i % JE_N];
    const uint16_t TABLE = RGB(46, 36, 32), GRAIN = RGB(52, 41, 36), FRAME = RGB(244, 242, 236), INK = RGB(60, 56, 70);
    int32_t oy = -(int32_t)y0, r, x;
    const int32_t fx = 50, fy = 8, fw = 140, fh = 138, px = 60, py = 18, pw = 120, ph = 98;   /* (smaller than it was: room for three lines under it) */
    cv_rect(ox, oy, 240, 240, TABLE);
    for (r = 0; r < 240; r += 9) cv_rect(ox, r + oy, 240, 1, GRAIN);
    cv_rect(fx + 4 + ox, fy + 5 + oy, fw, fh, RGB(26, 20, 18));                 /* its shadow */
    cv_rect(fx + ox, fy + oy, fw, fh, FRAME);
    for (r = 0; r < ph; r++) {                  /* the road, from its picture: 240 x 200 of it into 120 x 98 */
        int32_t y = py + r, sy = 34 + r * 200 / ph, cy = y + oy;
        if (cy < 0 || cy >= (int32_t)cv_h) continue;
        for (x = 0; x < pw; x++) {
            int32_t cx = px + x + ox;
            if (cx < 0 || cx >= (int32_t)cv_w) continue;
            cv_px[(uint32_t)cy * cv_w + (uint32_t)cx] = pal_now[bg_idx[(uint32_t)sy * 240u + (uint32_t)(x * 240 / pw)]];
        }
    }
    {   const char *nm = ROAD_NICE[J->env % NENV];   /* its name, written in the margin */
        cv_tmix(120 - text_w(&FONT_I, nm) / 2 + ox, py + ph + 5 + oy, &FONT_I, nm, INK, 256); }
}
static void je_build(void)                      /* lay out a page: its lines a beat at a time (and its choice) */
{
    const je_t *J = &JE[je_i % JE_N];
    uint32_t rows = 0, i, k, need = 0, n0, nn, chooses;
    je_part(je_seg, &n0, &nn, &chooses);
    ntl = 0; npage = 0; page_now = 0; ch_sel = 0; sc_nch = 0;
    for (i = 0; i < nn; i++) {
        if (rows) { npage++; rows = 0; }
        wrap_count(JE_STR[n0 + i], band_w, 1, 0, 0, &rows);
    }
    if (chooses) {                              /* the choice, after the last line (on a page of its own if it won't fit) */
        for (k = 0; k < J->no; k++) need += wrap_count(JE_STR[J->oi + k], band_w - 20, 0, 0, 0, &rows);
        if (rows && rows + need > BAND_LINES) { npage++; rows = 0; }
        for (k = 0; k < J->no; k++) wrap_count(JE_STR[J->oi + k], band_w - 20, 1, 0, k + 1u, &rows);
        sc_nch = J->no;
    }
    if (!ntl) tl_push("", 0, 0, 0, 1, &rows);
    npage = tl[ntl - 1].page;
    band_dirty = 1;
}
static void je_show(void)                       /* a story's page: the place's close-up, or the Polaroid of its road */
{
    const je_t *J = &JE[je_i % JE_N];
    uint32_t th = TH_FOR[J->env % NENV];
    if (je_road) {                              /* a road place's text: subtitles over the stopped road, in the car */
        pol_on = 0; load_bg(BG_ENV0 + J->env % NENV); cab_on = 1; cu_on = 0; gmode = G_DRIVE; dash_dirty = 1;
        band_lines = 3u; band_w = 220; txt_x = 10; txt_y = 8; sub_on = 1; on_road = 1;
        je_build(); band_on = 1; full_redraw = 1;
        return;
    }
    cab_on = 0; cu_on = 0; gmode = G_SCENE; sub_on = 0; on_road = 0;
    if (!je_seg && th) {                        /* the close-up: the lines in its dark */
        const art_t *A;
        pol_on = 0; load_bg(th); A = &ARTS[bg_id];
        band_lines = A->tlines; band_w = A->tw; txt_x = A->tx; txt_y = A->ty; road_text_colours(A->tlight);
    } else {                                    /* the Polaroid: the lines under it */
        pol_on = 1; load_bg(BG_ENV0 + J->env % NENV);
        band_lines = 3u; band_w = 212; txt_x = 14; txt_y = 154;   /* (three lines of the 17 px serif and the "more" mark fit under it: it went off the foot at 182) */
        c_road_txt = RGB(250, 244, 230); c_road_dim = RGB(150, 140, 136);
    }
    je_build();
    band_on = 1; full_redraw = 1;
#ifdef DINGHY_HOST
    printf("%6u ms  STORY page %s\n", (unsigned)fm1_ms, pol_on ? "the Polaroid" : "the close-up");
#endif
}
static void je_begin(void)                      /* after the card: the story's two pages */
{
    je_on = 1; je_seg = 0; je_br = 0;
#ifdef DINGHY_HOST
    printf("%6u ms  STORY %s: %s\n", (unsigned)fm1_ms, ENVS[JE[je_i % JE_N].env % NENV].name, JE_STR[JE[je_i % JE_N].title]);
#endif
    je_show();
}
static void je_play(uint32_t sel)               /* a page's last line said (or its choice made): the next page, or on */
{
    const je_t *J = &JE[je_i % JE_N];
    if (!je_seg) {
        if (J->no) {
            je_br = sel < J->no ? sel : 0u;
#ifdef DINGHY_HOST
            printf("%6u ms  STORY choice: %s\n", (unsigned)fm1_ms, JE_STR[J->oi + je_br]);
#endif
        }
        je_seg = 1;
        if (!je_road || J->no) { je_show(); return; }   /* the Polaroid, always: the story's last page (on the road: the branch) */
    }
    je_on = 0; sc_nch = 0; band_on = 0; full_redraw = 1;
    if (run_k >= RUN_LEN) { run_save(0); fade_to(A_ALBUM); } else fade_to(A_FORK);   /* (the last: then the album) */
}
static void after_road(void)                    /* the song closed, the car stopped: the story */
{
    uint32_t id;
    if (album_n < RUN_LEN) {
        tape_t *tp = &album[album_n];
        uint32_t k, sum = 0;
        tp->env = (uint8_t)run_env; tp->station = (uint8_t)station; tp->seed = last_seed;
        {   uint32_t mi = road_mq / 110000u; if (mi > 65535u) mi = 65535u;   /* (this road's miles, for the cards) */
            tp->pad[0] = (uint8_t)mi; tp->pad[1] = (uint8_t)(mi >> 8); }
        if (!((shelf.trinkets >> (run_env % NENV)) & 1u)) {   /* its keepsake: a trinket, kept for good - saved now (the song has ended),
                                                 * so a journey left unfinished keeps it too */
            shelf.trinkets |= 1u << (run_env % NENV);
            au_hold(); (void)blob_save(4, &shelf, sizeof shelf); au_mute = 0; shelf_dirty = 0;
        }
        for (k = 0; k < NSTATIONS; k++) sum += heard_ticks[k];
        for (k = 0; k < NSTATIONS; k++) {       /* how it was heard: the share on each station, the notes over each */
            tp->pct[k] = (uint8_t)(sum ? (heard_ticks[k] * 100u + sum / 2u) / sum : (k == station ? 100u : 0u));
            tp->notes[k] = (uint16_t)(heard_notes[k] > 65535u ? 65535u : heard_notes[k]);
        }
#ifdef DINGHY_HOST
        printf("%6u ms  TRACK %u heard:", (unsigned)fm1_ms, (unsigned)(album_n + 1u));
        for (k = 0; k < NSTATIONS; k++) if (tp->pct[k] || tp->notes[k]) printf(" %s %u%% %u notes;", ST_NAME[k], (unsigned)tp->pct[k], (unsigned)tp->notes[k]);
        printf("\n");
#endif
        album_n++;
    }
    ss.num[NV_TAPE] = (int16_t)album_n;         /* each road writes a song onto your tape */
    if (nimp >= 6u && cur_meta && cur_meta->nbars >= 4u) {   /* what you played on this road: its busiest four bars, kept */
        const song_meta_t *m = cur_meta;
        uint32_t b, i, best = 0, bestn = 0;
        for (b = 0; b + 4u <= m->nbars; b++) {
            uint32_t w0 = m->bars[b].tick, c = 0;
            for (i = 0; i < nimp; i++) if (imp[i].t0 + G16 / 2u >= w0 && imp[i].t0 < w0 + 4u * BAR) c++;
            if (c > bestn) { bestn = c; best = b; }
        }
        if (bestn >= 4u) {
            for (i = 0; i < nimp; i++) if (!imp[i].t1) imp[i].t1 = imp[i].t0 + 2u * G16;
            frag_from(imp, nimp, m->bars[best].tick, &m->bars[best], station, 1);
            frag_push();
#ifdef DINGHY_HOST
            printf("%6u ms  KEPT a phrase of yours: %u notes (memory: %u)\n", (unsigned)fm1_ms, (unsigned)frag.n, (unsigned)nfrag);
#endif
        }
    }
    if (run_k == 0u && !nfrag) { frag_from_song(station, 0); frag.played = 0; frag_push(); }   /* (the journey's first melody, kept) */
    nimp = 0;
    run_k++;
    play_song(ST_CM(station), PH_NONE);         /* (the radio, low, while you're stopped) */
    if (play_mode == MODE_STORY) {              /* the journey: after tracks 2, 5, 8 a story (its card, two pages); else the place's text */
        uint32_t j = je_find(run_env, run_k);
        run_phase = RP_AFTER;
        if (j < JE_N && (JE[j].track == 2u || JE[j].track == 5u || JE[j].track == 8u)) {
            je_i = j; je_road = 0; card_scene = JE_SCENE; card_art = JE_CARD; fade_to(A_CARD); return;
        }
        if (j < JE_N) { je_i = j; je_road = 1; je_begin(); return; }   /* (on the road: straight into it) */
        if (run_k >= RUN_LEN) { run_save(0); fade_to(A_ALBUM); return; }   /* (the last road: the album) */
        fade_to(A_FORK); return;
    }
    if (run_k >= RUN_LEN) { run_phase = RP_FINALE; finale_sea = 0; fade_to(A_FINALE); return; }
    run_phase = RP_AFTER;
    id = st_pick((1u << STT_TOWN) | (1u << STT_ROAD) | (1u << STT_SPINE) | (1u << STT_ENDING), SC_JAM_BREAK);
#ifdef DINGHY_HOST
    printf("%6u ms  after the road: %s\n", (unsigned)fm1_ms, id == 0xFFFFu ? "(nothing)" : st_str(ST_SCENE[id].id));
#endif
    if (id == 0xFFFFu) { fade_to(A_FORK); return; }
    road_scene(id);
}
static void mid_road(void)                      /* half way along: perhaps something on the radio, or a jam */
{
    uint32_t id;
    mid_done = 1;
    if (hash2(run_salt, run_k * 13u + 5u) % 100u >= 55u) return;
    id = st_pick(1u << STT_BROADCAST, 0xFFFFu);
    if (id == 0xFFFFu && ST_SCENE[SC_JAM_BREAK].when && st_test(ST_SCENE[SC_JAM_BREAK].when) && !bit_get(ss.vis, SC_JAM_BREAK)) id = SC_JAM_BREAK;
    if (id == 0xFFFFu) return;
    if (id == SC_JAM_BREAK) jam_st = 1;
    ev_on = 1;
    scene_go(id, 1);
}
static char album_txt[RUN_LEN + 2u][48];        /* (each track, and the station it was heard on most) */
static void album_show(void)                    /* the tape, as an album: the roads you took, the songs they wrote */
{
    uint32_t i, rows = 0;
    char *q;
    load_bg(ART_SLEEVE8); cab_on = 0; cu_on = 0; gmode = G_SCENE; on_road = 0;
    if (ARTS[bg_id].tw) { band_lines = ARTS[bg_id].tlines; band_w = ARTS[bg_id].tw; txt_x = ARTS[bg_id].tx; txt_y = ARTS[bg_id].ty; road_text_colours(ARTS[bg_id].tlight); }
    else { band_lines = 6u; band_w = 224; }
    ntl = 0; npage = 0; page_now = 0; ch_sel = 0;
    put_s(album_txt[0], "Somewhere Else: the tape");
    wrap_count(album_txt[0], band_w, 1, 1, 0, &rows);
    for (i = 0; i < album_n; i++) {             /* each track, and the station it was heard on most - no more than that (the shelf keeps
                                                 * the notes and the breakdown) */
        const tape_t *tp = &album[i];
        uint32_t k, best = tp->station % NSTATIONS;
        for (k = 0; k < NSTATIONS; k++) if (tp->pct[k] > tp->pct[best]) best = k;
        q = put_u(album_txt[i + 1u], i + 1u); q = put_s(q, ". "); q = put_s(q, ROAD_NAME[tp->env % NENV]);
        q = put_s(q, ", "); put_s(q, ST_NAME[best]);
        wrap_count(album_txt[i + 1u], band_w, 1, 2, 0, &rows);
    }
    if (!ntl) tl_push("", 0, 0, 0, 1, &rows);
    npage = tl[ntl - 1].page;
    band_on = 0; cover_on = 1; cover_t0 = fm1_ms; band_dirty = 1; full_redraw = 1;   /* (the cover first; PLAY: the list) */
    cv_sat = cv_warm = cv_age = cv_sleeve = 0; cv_lbl_t = 0;   /* (as made: the knobs make it yours) */
    cov_t0 = fm1_ms; cov_tip = 0; cov_rep = 0; cov_rsel = 0; cov_saved_t = 0; cov_knob = 0;
    if (shelf_dirty) { au_hold(); (void)blob_save(4, &shelf, sizeof shelf); au_mute = 0; shelf_dirty = 0; }   /* (the last trinket, kept) */
    run_phase = RP_ALBUM; album_i = 0;
    SHOT("album", 1500u);
    if (album_n) { station = album[0].station % NSTATIONS; seed_force = album[0].seed; play_song(ST_CM(album[0].station), PH_NONE); au_gain = 220; }
}

/* ---- the fork, after the mockup: the windscreen split down the middle, each road in its own half (seen ahead, the
 * one not chosen in grey), its name large over it and a line under; the cab's frame, the mirror (split as well) and
 * its charm; below, the controls. Drawn half by half: each road unpacked in turn into the picture buffer. */
static int32_t fk_track = 1;                    /* (the space between letters, before scaling) */
static void fk_big(int32_t x, int32_t y, const char *str, uint16_t c, int32_t sc)   /* the dialogue face, sc times over, solid */
{
    const felucca_font_t *f = &FONT_T;
    for (; *str; str++) {
        uint32_t gi = glyph(f, (uint8_t)*str), gx, gy, w = f->bw[gi], bpr = (w + 1u) / 2u;
        const uint8_t *gd = f->data + f->off[gi];
        for (gy = 0; gy < f->h; gy++)
            for (gx = 0; gx < w; gx++) {
                uint32_t v = gd[gy * bpr + gx / 2u];
                v = (gx & 1u) ? (v & 15u) : (v >> 4);
                if (v >= 7u) cv_rect(x + ((int32_t)gx - f->pad) * sc, y + (int32_t)gy * sc, sc, sc, c);
            }
        x += (f->adv[gi] + fk_track) * sc;
    }
}
static int32_t fk_big_w(const char *str, int32_t sc)
{
    int32_t w = 0;
    for (; *str; str++) w += (FONT_T.adv[glyph(&FONT_T, (uint8_t)*str)] + fk_track) * sc;
    return w;
}
static uint16_t fk_grey(uint16_t c)             /* the road not (yet) taken */
{
    int32_t r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3, l = (r * 77 + g * 150 + b * 29) >> 8;
    l = 26 + l * 5 / 8;
    return RGB(l, l, l);
}
/* the fork as two posters, after the title screen and old national-park prints: each road its own flat, abstract
 * picture in three or four colours - no two alike - and its name in a band at the foot. The one selected framed in
 * cream; the other in grey, and when a road is taken, fading away. */
static const char *const ROAD_NICE[NENV] = {"The Open Desert", "The Great Plains", "The Coast Road", "The High Pass", "A Small Town",
    "Downtown", "The Salt Flats", "The Red Canyon", "The Still Lake", "The Long Bridge", "The Edge of Town", "The North Forest",
    "The Gray Road", "Underground", "The Wind Farm", "The Night Highway", "The Wheat Fields", "The White Road", "The Harbor",
    "The Rocky Coast", "The Painted Desert", "The Autumn Road", "The Lowlands", "The Redwoods", "The Aurora Road", "The Storm Plains",
    "The Tulip Fields", "The Refinery"};
static const uint16_t FK_BAND[NENV] = {RGB(120, 40, 30), RGB(60, 80, 40), RGB(20, 60, 90), RGB(30, 40, 70), RGB(90, 50, 40), RGB(14, 14, 40),
    RGB(170, 60, 50), RGB(90, 30, 20), RGB(20, 60, 80), RGB(150, 40, 30), RGB(70, 90, 50), RGB(16, 46, 30), RGB(50, 56, 64), RGB(20, 16, 20),
    RGB(30, 90, 130), RGB(10, 10, 30), RGB(140, 80, 20), RGB(40, 60, 100), RGB(20, 40, 80), RGB(30, 50, 60),
    RGB(130, 60, 90), RGB(150, 50, 30), RGB(40, 56, 44), RGB(90, 40, 30), RGB(16, 60, 56), RGB(50, 62, 52), RGB(150, 40, 50), RGB(70, 36, 22)};
static uint32_t fk_gone, fk_sel, fk_satw = 256, fk_dim = 256, fork_sel_t;   /* (this half: how far gone, chosen; its colour 0..256;
                                                 * the whole screen's light; when the choice last changed) */
static uint16_t fkc(uint16_t c)                 /* a colour as this half wears it */
{
    if (fk_satw < 256u) c = mix565(fk_grey(c), c, (int32_t)fk_satw);
    if (fk_gone) c = mix565(c, RGB(0, 0, 0), (int32_t)fk_gone);
    if (fk_dim < 256u) c = mix565(RGB(0, 0, 0), c, (int32_t)fk_dim);
    return c;
}
static int32_t fk_oy;                           /* (the strip being drawn) */
static void fk_disc(int32_t cx, int32_t cy, int32_t r, uint16_t c, int32_t oy)   /* (a plain disc: the band's ring) */
{
    int32_t dy;
    for (dy = -r; dy <= r; dy++) { int32_t hw = (int32_t)isqrt32((uint32_t)(r * r - dy * dy)); cv_rect(cx - hw, cy + dy + oy, 2 * hw + 1, 1, c); }
}
#define FK_TOP 18                               /* (the small line along the top) */
#define FK_DY 66                                /* (each picture drawn this far down; its background runs up to FK_TOP) */
static uint32_t fk_first;                       /* (the next rect is the picture's background) */
static void FR(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    y += FK_DY;
    if (fk_first) { h += y - FK_TOP; y = FK_TOP; fk_first = 0; }
    cv_rect(x, y + fk_oy, w, h, fkc(c));
}
static void FD(int32_t cx, int32_t cy, int32_t r, uint16_t c)          /* a disc */
{
    int32_t dy;
    for (dy = -r; dy <= r; dy++) { int32_t hw = (int32_t)isqrt32((uint32_t)(r * r - dy * dy)); FR(cx - hw, cy + dy, 2 * hw + 1, 1, c); }
}
static void FH(int32_t cx, int32_t cy, int32_t r, uint16_t c)          /* the top half of a disc (sitting on cy) */
{
    int32_t dy;
    for (dy = -r; dy <= 0; dy++) { int32_t hw = (int32_t)isqrt32((uint32_t)(r * r - dy * dy)); FR(cx - hw, cy + dy, 2 * hw + 1, 1, c); }
}
static void FT(int32_t cx, int32_t top, int32_t h, int32_t base, uint16_t c)   /* a triangle, point up */
{
    int32_t y;
    for (y = 0; y < h; y++) { int32_t hw = base * (y + 1) / (2 * h); FR(cx - hw, top + y, 2 * hw + 1, 1, c); }
}
static void FV(int32_t cx, int32_t top, int32_t h, int32_t base, uint16_t c)   /* a triangle, point down (a reflection) */
{
    int32_t y;
    for (y = 0; y < h; y++) { int32_t hw = base * (h - y) / (2 * h); FR(cx - hw, top + y, 2 * hw + 1, 1, c); }
}
static void fork_poster(uint32_t k, int32_t oy)
{
    int32_t i, j;
    fk_oy = oy; fk_first = 1;
    switch (fork_opt[k] % NENV) {
    case 0:     /* the open desert: a great sun, heat in bands, one saguaro */
        FR(0, 0, 120, 128, RGB(244, 136, 56)); FD(60, 58, 40, RGB(255, 226, 160));
        for (i = 0; i < 5; i++) FR(0, 90 + i * 8 - i * i / 2, 120, 7 - i, RGB(214, 96, 44));
        FR(0, 110, 120, 18, RGB(180, 70, 40));
        FR(88, 78, 6, 34, RGB(80, 34, 26)); FR(80, 88, 6, 4, RGB(80, 34, 26)); FR(80, 82, 3, 8, RGB(80, 34, 26)); FR(96, 92, 5, 4, RGB(80, 34, 26)); FR(99, 85, 3, 9, RGB(80, 34, 26));
        break;
    case 1:     /* the great plains: sky over a field, a fence running out, one red barn */
        FR(0, 0, 120, 70, RGB(150, 200, 230)); FR(0, 70, 120, 58, RGB(236, 200, 80));
        for (i = 0; i < 4; i++) FR(0, 82 + i * 12, 120, 2, RGB(200, 160, 50));
        for (i = 0; i < 9; i++) FR(6 + i * 13, 64, 2, 8, RGB(90, 70, 50));
        FR(0, 66, 120, 1, RGB(90, 70, 50));
        FR(80, 56, 16, 14, RGB(196, 60, 48)); FT(88, 46, 10, 20, RGB(160, 40, 36));
        FD(28, 26, 12, RGB(255, 248, 220));
        break;
    case 2:     /* the coast road: half a sun on the sea, the waves in rows of scallops */
        FR(0, 0, 120, 128, RGB(250, 214, 170)); FH(60, 70, 34, RGB(244, 110, 80));
        for (j = 0; j < 4; j++) for (i = -1; i < 7; i++) FH(i * 20 + (j & 1) * 10, 84 + j * 13, 11, j & 1 ? RGB(40, 120, 170) : RGB(30, 90, 150));
        FR(0, 70, 120, 3, RGB(30, 90, 150));
        break;
    case 3:     /* the high pass: ranges in three tones, snow on the near one */
        FR(0, 0, 120, 128, RGB(190, 214, 240)); FD(92, 30, 12, RGB(255, 250, 230));
        FT(30, 30, 70, 110, RGB(140, 160, 210)); FT(96, 44, 56, 110, RGB(110, 130, 190));
        FT(60, 50, 78, 150, RGB(40, 56, 100)); FT(60, 50, 18, 34, RGB(250, 250, 250));
        break;
    case 4:     /* a small town: blocks under a big moon, a water tower */
        FR(0, 0, 120, 128, RGB(250, 190, 140)); FD(80, 34, 20, RGB(255, 240, 210));
        FR(8, 70, 26, 58, RGB(150, 80, 60)); FR(36, 84, 30, 44, RGB(190, 110, 80)); FR(68, 76, 22, 52, RGB(120, 64, 50)); FR(92, 90, 24, 38, RGB(170, 96, 70));
        for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) FR(12 + i * 6, 76 + j * 10, 3, 4, RGB(255, 220, 140));
        FR(98, 56, 14, 12, RGB(90, 50, 40)); FR(100, 68, 2, 22, RGB(90, 50, 40)); FR(108, 68, 2, 22, RGB(90, 50, 40));
        break;
    case 5:     /* downtown: towers, lit windows, two searchlights */
        FR(0, 0, 120, 128, RGB(30, 30, 80));
        FT(30, 0, 128, 14, RGB(70, 60, 130)); FT(86, 0, 128, 14, RGB(70, 60, 130));
        for (i = 0; i < 6; i++) { int32_t h = 50 + (i * 29) % 46, x = 2 + i * 20;
            FR(x, 128 - h, 17, h, i & 1 ? RGB(14, 14, 40) : RGB(24, 22, 56));
            for (j = 6; j < h - 4; j += 7) FR(x + 4 + (j % 14 ? 6 : 0), 128 - h + j, 3, 3, RGB(255, 200, 110)); }
        FD(98, 22, 7, RGB(250, 110, 140));
        break;
    case 6:     /* the salt flats: white, white, a red sun and its reflection */
        FR(0, 0, 120, 74, RGB(226, 232, 244)); FR(0, 74, 120, 54, RGB(250, 250, 252));
        FD(60, 54, 16, RGB(234, 80, 64)); FD(60, 96, 16, RGB(246, 190, 180));
        FR(0, 74, 120, 1, RGB(200, 206, 220));
        break;
    case 7:     /* the red canyon: the walls close in, a slot of sky, the river */
        FR(0, 0, 120, 128, RGB(250, 200, 130)); FD(60, 30, 14, RGB(255, 244, 220));
        for (i = 0; i < 6; i++) { FR(0, i * 22, 28 + i * 6, 22, RGB(196, 76, 44)); FR(92 - i * 6, i * 22, 28 + i * 6, 22, RGB(170, 60, 36)); }
        FR(54, 100, 12, 28, RGB(60, 130, 170));
        break;
    case 8:     /* the still lake: a mountain and the mountain again, upside down */
        FR(0, 0, 120, 70, RGB(176, 214, 232)); FR(0, 70, 120, 58, RGB(60, 120, 160));
        FT(60, 22, 48, 100, RGB(50, 70, 100)); FV(60, 70, 48, 100, RGB(90, 140, 176));
        FT(60, 22, 12, 24, RGB(250, 250, 250)); FV(60, 106, 12, 24, RGB(200, 220, 236));
        for (i = 0; i < 4; i++) FR(10 + i * 8, 78 + i * 12, 100 - i * 16, 1, RGB(130, 176, 206));
        break;
    case 9:     /* the long bridge: two towers, the cables between, the water under */
        FR(0, 0, 120, 128, RGB(244, 110, 90)); FD(60, 44, 24, RGB(255, 220, 170));
        FR(0, 100, 120, 28, RGB(30, 80, 120));
        for (i = 0; i < 120; i++) { int32_t d = i < 60 ? i - 30 : i - 90, y = 24 + d * d / 30; FR(i, y, 1, 2, RGB(150, 36, 30)); }
        FR(26, 18, 8, 82, RGB(150, 36, 30)); FR(86, 18, 8, 82, RGB(150, 36, 30)); FR(0, 92, 120, 6, RGB(120, 30, 26));
        break;
    case 10:    /* the edge of town: the same house, again and again, going away */
        FR(0, 0, 120, 128, RGB(250, 214, 140)); FD(92, 30, 18, RGB(255, 240, 200));
        for (j = 0; j < 3; j++) { int32_t s = 22 - j * 6, y = 120 - j * 26;
            for (i = 0; i * (s + 4) < 124; i++) { FR(i * (s + 4), y - s * 2 / 3, s, s * 2 / 3, j == 0 ? RGB(110, 140, 80) : j == 1 ? RGB(140, 170, 100) : RGB(176, 196, 130));
                FT(i * (s + 4) + s / 2, y - s * 2 / 3 - s / 2, s / 2, s + 2, j == 0 ? RGB(80, 100, 60) : j == 1 ? RGB(110, 140, 80) : RGB(150, 176, 110)); } }
        break;
    case 11:    /* the north forest: pines in three greens, the sky a slit */
        FR(0, 0, 120, 128, RGB(220, 236, 214)); FD(60, 18, 10, RGB(255, 250, 230));
        for (j = 0; j < 3; j++) for (i = 0; i < 6; i++) FT(i * 22 + (j & 1) * 11, 30 + j * 26, 60, 26, j == 0 ? RGB(110, 160, 120) : j == 1 ? RGB(60, 116, 80) : RGB(24, 70, 44));
        break;
    case 12:    /* the grey road: a heavy sky, the rain in slants */
        FR(0, 0, 120, 128, RGB(150, 160, 170)); FD(30, 24, 22, RGB(110, 120, 132)); FD(70, 18, 26, RGB(96, 106, 118)); FD(104, 28, 20, RGB(110, 120, 132));
        for (i = 0; i < 40; i++) { int32_t x = (i * 37) % 130 - 5, y = 46 + (i * 23) % 76; FR(x, y, 1, 6, RGB(230, 236, 244)); FR(x - 1, y + 6, 1, 4, RGB(230, 236, 244)); }
        FR(0, 118, 120, 10, RGB(84, 94, 106));
        break;
    case 13:    /* underground: arches inside arches, the light at the end */
        FR(0, 0, 120, 128, RGB(20, 16, 20));
        for (i = 0; i < 5; i++) FH(60, 128, 60 - i * 11, i & 1 ? RGB(46, 40, 44) : RGB(70, 60, 62));
        FH(60, 128, 12, RGB(255, 210, 110));
        break;
    case 14:    /* the wind farm: a green rise, three white turbines */
        FR(0, 0, 120, 128, RGB(140, 204, 240)); FD(60, 190, 110, RGB(110, 170, 96));
        for (i = 0; i < 3; i++) { int32_t x = 24 + i * 36, top = 34 + i * 12, h = 70 - i * 10;
            FR(x, top, 3, h, RGB(252, 252, 252)); FR(x - 16, top - 2, 17, 3, RGB(252, 252, 252)); FR(x + 1, top - 20, 3, 20, RGB(252, 252, 252));
            for (j = 0; j < 12; j++) FR(x + 2 + j, top + 1 + j, 2, 2, RGB(252, 252, 252)); }
        break;
    case 15:    /* the night highway: a moon, the lights of the road going away */
        FR(0, 0, 120, 128, RGB(16, 16, 44)); FD(84, 34, 18, RGB(240, 230, 200)); FD(90, 30, 16, RGB(16, 16, 44));
        for (i = 0; i < 24; i++) FR((i * 41) % 120, (i * 17) % 70, 1 + (i % 5 == 0), 1 + (i % 5 == 0), RGB(240, 236, 220));
        FR(0, 96, 120, 32, RGB(26, 26, 40));
        for (i = 0; i < 9; i++) FR(8 + i * 11, 124 - i * 3, 4 - i / 3, 2, RGB(255, 196, 90));
        break;
    case 16:    /* the wheat fields: a sunburst, the rows */
        FR(0, 0, 120, 128, RGB(250, 196, 90));
        for (i = 5; i >= 0; i--) FH(60, 80, 14 + i * 14, i & 1 ? RGB(250, 180, 70) : RGB(252, 214, 120));
        FH(60, 80, 14, RGB(255, 240, 200));
        for (i = 0; i < 6; i++) FR(0, 82 + i * 8, 120, 5, i & 1 ? RGB(214, 150, 40) : RGB(230, 170, 56));
        break;
    case 17:    /* the white road: snow falling, one dark pine */
        FR(0, 0, 120, 80, RGB(190, 208, 238)); FR(0, 80, 120, 48, RGB(248, 250, 252));
        FT(80, 40, 60, 36, RGB(30, 60, 70)); FR(78, 100, 4, 8, RGB(60, 40, 30));
        for (i = 0; i < 36; i++) FR((i * 53) % 120, (i * 31) % 120, 2, 2, RGB(255, 255, 255));
        break;
    case 18:    /* the harbour: a crane, boxes stacked, a red sun on the water */
        FR(0, 0, 120, 128, RGB(250, 160, 110)); FD(30, 50, 16, RGB(234, 70, 50)); FR(0, 96, 120, 32, RGB(30, 70, 120));
        FR(60, 30, 4, 66, RGB(40, 40, 50)); FR(30, 30, 80, 4, RGB(40, 40, 50)); FR(100, 34, 1, 26, RGB(40, 40, 50));
        FR(70, 80, 20, 16, RGB(196, 60, 48)); FR(90, 80, 20, 16, RGB(40, 120, 160)); FR(80, 64, 20, 16, RGB(240, 180, 60));
        break;
    case 19:    /* the rocky coast: dark rocks, a striped lighthouse, the sea in bands */
        FR(0, 0, 120, 128, RGB(150, 200, 214)); for (i = 0; i < 3; i++) FR(0, 84 + i * 14, 120, 7, RGB(60, 120, 150));
        FD(20, 112, 30, RGB(50, 58, 70)); FD(58, 122, 22, RGB(40, 46, 56)); FD(104, 110, 28, RGB(56, 64, 76));
        for (i = 0; i < 6; i++) FR(80, 40 + i * 8, 10, 8, i & 1 ? RGB(250, 250, 246) : RGB(214, 52, 44));
        FR(78, 34, 14, 6, RGB(40, 46, 56)); FR(82, 30, 6, 4, RGB(255, 220, 120));
        break;
    case 20:    /* the painted desert: a striped mesa alone, its long shadow, the plain in bands of pink and violet */
        FR(0, 0, 120, 128, RGB(250, 204, 166)); FD(94, 28, 11, RGB(255, 240, 210));
        for (i = 0; i < 5; i++) FR(0, 84 + i * 9, 120, 9, i & 1 ? RGB(176, 120, 160) : RGB(224, 160, 146));
        FR(46, 86, 74, 7, RGB(120, 80, 116));
        FT(30, 70, 16, 70, RGB(200, 120, 116)); FR(12, 40, 36, 38, RGB(176, 80, 90)); FR(10, 38, 40, 4, RGB(150, 64, 76));
        for (i = 0; i < 3; i++) FR(12, 50 + i * 9, 36, 2, RGB(236, 180, 160));
        FR(84, 70, 16, 14, RGB(176, 80, 90)); FR(83, 68, 18, 3, RGB(150, 64, 76));
        break;
    case 21:    /* the autumn road: round trees in red, orange and gold, a lane between, leaves falling */
        FR(0, 0, 120, 128, RGB(250, 226, 180)); FR(0, 92, 120, 36, RGB(170, 160, 84));
        FT(60, 92, 36, 50, RGB(120, 100, 90));
        FR(22, 70, 4, 26, RGB(96, 64, 48)); FD(24, 58, 20, RGB(200, 64, 44));
        FR(92, 66, 4, 28, RGB(96, 64, 48)); FD(94, 52, 22, RGB(234, 128, 50));
        FR(58, 78, 3, 14, RGB(96, 64, 48)); FD(59, 72, 10, RGB(244, 186, 72));
        for (i = 0; i < 14; i++) FR((i * 37) % 116, 10 + (i * 23) % 100, 2, 2, i % 3 ? RGB(214, 80, 44) : RGB(244, 170, 60));
        break;
    case 22:    /* the lowlands: a cypress in still water, its moss hanging, its reflection, a pale sun */
        FR(0, 0, 120, 128, RGB(214, 220, 190)); FD(88, 36, 12, RGB(250, 240, 200)); FR(0, 88, 120, 40, RGB(52, 66, 60));
        FR(40, 40, 8, 48, RGB(40, 46, 38)); FR(34, 84, 20, 4, RGB(40, 46, 38));
        FR(18, 34, 52, 7, RGB(40, 46, 38)); FR(24, 28, 40, 6, RGB(40, 46, 38)); FR(30, 23, 28, 5, RGB(40, 46, 38));
        for (i = 0; i < 8; i++) FR(20 + i * 6, 41, 1, 6 + (i * 5) % 9, RGB(150, 160, 120));
        FV(44, 88, 30, 18, RGB(34, 44, 40));
        for (i = 0; i < 4; i++) FR(70 + i * 10, 98 + i * 7, 14, 1, RGB(140, 150, 130));
        break;
    case 23:    /* the redwoods: trunks to the sky on both sides, the road a sliver between */
        FR(0, 0, 120, 128, RGB(226, 230, 200)); FR(0, 108, 120, 20, RGB(92, 66, 50));
        FT(60, 96, 32, 36, RGB(70, 60, 56));
        FR(52, 0, 4, 100, RGB(160, 80, 60)); FR(64, 0, 4, 100, RGB(160, 80, 60));
        FR(34, 0, 10, 108, RGB(140, 64, 46)); FR(76, 0, 10, 108, RGB(140, 64, 46));
        FR(0, 0, 24, 128, RGB(120, 52, 38)); FR(96, 0, 24, 128, RGB(120, 52, 38));
        FR(6, 0, 2, 128, RGB(90, 38, 28)); FR(14, 0, 2, 128, RGB(90, 38, 28)); FR(104, 0, 2, 128, RGB(90, 38, 28)); FR(112, 0, 2, 128, RGB(90, 38, 28));
        for (i = 0; i < 6; i++) { FR(18 + (i & 1) * 2, 8 + i * 12, 22, 3, RGB(46, 76, 54)); FR(80 - (i & 1) * 2, 14 + i * 12, 22, 3, RGB(46, 76, 54)); }
        break;
    case 24:    /* the aurora road: the northern lights, rays standing up out of a bright lower edge, over dark fells and snow */
        FR(0, 0, 120, 128, RGB(6, 12, 30));
        for (i = 0; i < 26; i++) FR((i * 37) % 120, (i * 23) % 40, 1, 1, RGB(236, 240, 250));
        for (i = 0; i < 60; i++) {
            static const int8_t LO[12] = {0, 2, 4, 5, 5, 4, 2, 0, -2, -3, -3, -2};   /* (the curtain's fold) */
            static const uint8_t HT[12] = {18, 22, 26, 28, 27, 24, 20, 19, 23, 28, 30, 25};   /* (the curtain's height, rising and falling) */
            int32_t lo = 66 + LO[(i / 5) % 12] + (i % 3 == 1), h = HT[(i / 5) % 12] + (i & 1) * 3 - (i % 7 == 3) * 4;
            FR(i * 2, lo - h, 2, h, RGB(26, 104, 84)); FR(i * 2, lo - h / 2, 2, h / 2, RGB(60, 200, 130)); FR(i * 2, lo - 2, 2, 2, RGB(200, 255, 216));
        }
        FT(26, 66, 30, 70, RGB(16, 22, 36)); FT(84, 60, 36, 84, RGB(12, 18, 30)); FT(84, 60, 8, 16, RGB(110, 130, 160));
        FR(0, 90, 120, 38, RGB(58, 76, 104));
        FT(60, 90, 38, 30, RGB(36, 40, 52));
        for (i = 0; i < 4; i++) { FR(40 - i * 8, 96 + i * 8, 2, 5 + i, RGB(220, 220, 220)); FR(40 - i * 8, 96 + i * 8, 2, 2, RGB(200, 80, 50)); }
        break;
    case 25:    /* the storm plains: a dark sky pressing down, rain falling in a curtain, a fork of lightning, gold grass in a break of sun */
        FR(0, 0, 120, 128, RGB(58, 66, 74)); FR(0, 30, 120, 40, RGB(36, 42, 50));
        FR(0, 70, 120, 24, RGB(150, 168, 146));
        for (i = 0; i < 12; i++) FR(4 + i * 4, 66 + (i & 1) * 2, 1, 26, RGB(96, 108, 116));
        FR(86, 70, 2, 8, RGB(255, 255, 236)); FR(82, 78, 5, 2, RGB(255, 255, 236)); FR(82, 80, 2, 12, RGB(255, 255, 236));
        FR(0, 94, 120, 34, RGB(106, 116, 58)); FT(96, 94, 34, 70, RGB(214, 172, 82)); FR(60, 94, 60, 6, RGB(214, 172, 82));
        FR(0, 92, 120, 2, RGB(34, 44, 40));
        break;
    case 26:    /* the tulip fields: rows of red, yellow, pink and white running away to a windmill */
        FR(0, 0, 120, 128, RGB(150, 196, 236)); FD(30, 24, 9, RGB(250, 250, 244)); FD(40, 22, 11, RGB(250, 250, 244));
        {   static const uint16_t RW[4] = {RGB(222, 44, 54), RGB(250, 210, 40), RGB(242, 120, 170), RGB(250, 250, 244)};
            for (j = 0; j < 8; j++) { FR(0, 78 + j * 6 + j * j / 2, 120, 3 + j / 2, RW[j % 4]); FR(0, 81 + j * 6 + j * j / 2 + j / 2, 120, 3 + j / 3, RGB(80, 138, 60)); } }
        FR(0, 76, 120, 2, RGB(90, 120, 80));
        FR(84, 52, 8, 26, RGB(80, 58, 50)); FT(88, 46, 8, 12, RGB(80, 58, 50));
        FR(70, 50, 36, 2, RGB(70, 50, 44)); FR(87, 34, 2, 34, RGB(70, 50, 44));
        break;
    case 27:    /* the refinery: columns ringed with lights against an orange glow, the flare burning, the lights again in the wet road */
        FR(0, 0, 120, 128, RGB(14, 12, 28)); FR(0, 54, 120, 30, RGB(70, 40, 46));
        for (i = 0; i < 6; i++) {
            static const uint8_t CX[6] = {8, 22, 34, 80, 94, 108}, CT[6] = {40, 52, 46, 44, 34, 50};
            FR(CX[i], CT[i], 6, 84 - CT[i], RGB(26, 24, 30));
            for (j = CT[i] + 3; j < 80; j += 6) { FR(CX[i] - 1, j, 1, 1, RGB(255, 204, 110)); FR(CX[i] + 6, j, 1, 1, RGB(255, 204, 110)); }
        }
        FR(58, 30, 3, 54, RGB(30, 28, 32)); FT(59, 18, 12, 7, RGB(255, 140, 46)); FT(59, 22, 7, 3, RGB(255, 236, 180));
        FR(0, 84, 120, 44, RGB(24, 24, 30));
        for (i = 0; i < 6; i++) for (j = 0; j < 4; j++) FR((i * 21 + 6) % 118, 90 + j * 9, 1, 4 + j, RGB(150, 104, 62));
        FR(58, 88, 2, 30, RGB(255, 140, 46));
        break;
    }
}
static void fork_half(uint32_t k)               /* one half: its poster, the whole height; its name at the foot */
{
    uint32_t y0, sel = k == fork_sel;
    int32_t xo = k ? 120 : 0;
    fk_sel = sel;
    {   uint32_t r = (fm1_ms - fork_sel_t) * 256u / 320u;   /* (switching: the colour crossfades over a third of a second) */
        if (r > 256u) r = 256u;
        fk_satw = sel ? r : 256u - r;
    }
    fk_gone = fork_away && !sel ? (fm1_ms - fork_away) * 256u / 1800u : 0u;   /* (the road not taken, fading to black) */
    if (fk_gone > 256u) fk_gone = 256u;
    fk_dim = 256u;
    if (fade_ph == 1u) { int32_t v = 256 - (int32_t)((fm1_ms - fade_t0) * 256u / 350u); fk_dim = v < 0 ? 0u : (uint32_t)v; }   /* (then all of it, into the next) */
    for (y0 = 0; y0 < 240u; y0 += 20u) {
        int32_t oy = -(int32_t)y0;
        cv_begin(120, 20, RGB(18, 18, 28));
        if (y0 + 20u > FK_TOP) fork_poster(k, oy);
        if (y0 + 20u > 186u) {                   /* the band at the foot: the name in big condensed capitals, flush left, a red rule */
            const char *nm = ROAD_NICE[fork_opt[k] % NENV];
            char up[24], l1[24];
            const char *l2 = 0;
            const felucca_font_t *f = &FONT_P;
            int32_t n, bw = 999, cut = -1, ty, tx;
            uint16_t ink = fkc(RGB(252, 246, 232));
            for (n = 0; nm[n] && n < 23; n++) up[n] = (char)(nm[n] >= 'a' && nm[n] <= 'z' ? nm[n] - 32 : nm[n]);
            up[n] = 0;
            for (n = 0; up[n]; n++) if (up[n] == ' ') {   /* two lines: the split that keeps the longer line shortest */
                int32_t a, b;
                memcpy(l1, up, (uint32_t)n); l1[n] = 0;
                a = (int32_t)text_w(&FONT_P, l1); b = (int32_t)text_w(&FONT_P, up + n + 1);
                if ((a > b ? a : b) < bw) { bw = a > b ? a : b; cut = n; }
            }
            if (cut >= 0) { memcpy(l1, up, (uint32_t)cut); l1[cut] = 0; l2 = up + cut + 1; }
            else { memcpy(l1, up, sizeof l1); l1[23] = 0; bw = (int32_t)text_w(&FONT_P, l1); }
            if (bw > 113) f = &FONT_Q;            /* (one size for all of them; only the too long - UNDERGROUND - takes the smaller cut) */
            tx = f == &FONT_P && bw > 104 ? (120 - bw) / 2 : 8;   /* (the widest start a little further left) */
            if (tx < 3) tx = 3;
            fk_oy = oy;
            cv_rect(0, 188 + oy, 120, 52, fkc(FK_BAND[fork_opt[k] % NENV]));
            ty = l2 ? (f == &FONT_P ? 186 : 191) : (f == &FONT_P ? 194 : 198);
            cv_text(tx, ty + oy, f, l1, ink);
            if (l2) cv_text(tx, ty + (f == &FONT_P ? 19 : 16) + oy, f, l2, ink);
            cv_rect(tx, (l2 ? 232 : 222) + oy, 16, 2, fkc(RGB(214, 52, 44)));
        }
        if (y0 == 0) {                           /* the line along the top: the track, the road dividing */
            const uint16_t INK = fk_dim < 256u ? mix565(RGB(0, 0, 0), RGB(236, 228, 214), (int32_t)fk_dim) : RGB(236, 228, 214);
            char t[16], *q = put_s(t, "0");   /* (the track: 05 / 08 - there isn't room to say TRACK as well) */
            int32_t wx;
            cv_rect(0, 0, 120, FK_TOP, RGB(18, 18, 28));
            q = put_u(q, run_k + 1u); q = put_s(q, " / 0"); put_u(q, RUN_LEN);
            cv_text(8 - xo, 1, &FONT_T, t, INK);   /* (the proportional face: narrower, both fit) */
            wx = 222 - (int32_t)text_w(&FONT_T, "THE ROAD DIVIDES");
            cv_text(wx - xo, 1, &FONT_T, "THE ROAD DIVIDES", INK);
            cv_rect(wx - 10 - xo, 8, 3, 3, INK); cv_rect(wx - 9 - xo, 7, 1, 5, INK); cv_rect(wx - 11 - xo, 9, 5, 1, INK);   /* (two small diamonds) */
            cv_rect(227 - xo, 8, 3, 3, INK); cv_rect(228 - xo, 7, 1, 5, INK); cv_rect(226 - xo, 9, 5, 1, INK);
        }
        if (k == 1u) cv_rect(0, FK_TOP + oy, 1, 240, RGB(14, 12, 16));   /* the seam */
        cv_blit((uint32_t)xo, y0);
    }
}
static void fork_draw(void)
{
    if (!fork_dirty && !full_redraw) return;
    if (fork_away && !full_redraw) fork_half(fork_sel ^ 1u);   /* (fading: only the other half) */
    else { fork_half(0); fork_half(1); }
    fork_dirty = 0; full_redraw = 0;
}

static void scene_done(uint32_t target)         /* a scene's last page was said: where the story goes */
{
    uint32_t first = sc_first;
    if (target != ST_ROAD && target != ST_END) {   /* the next scene of the same moment */
        uint32_t mel = mel_before;
        scene_go(target, on_road);
        sc_first = first; mel_before = mel;
        return;
    }
    band_on = 0; full_redraw = 1;
    scene_sound(0xFFFFu);
    if (play_mode == MODE_STORY) {              /* the run */
        if (target == ST_END) { run_save(0); fade_to(A_ALBUM); return; }   /* an ending: then the album */
        if (!on_road && ++place_sc < PLACES[place].nsc) { scene_go(PLACES[place].sc[place_sc], 0); return; }
        if (run_phase == RP_PROLOGUE) { next_env = ENV_SUBURBS; fade_to(A_SLEEVE); return; }   /* track 1: out through the suburbs, no fork */
        if (run_phase == RP_AFTER) { fade_to(A_FORK); return; }
        if (run_phase == RP_FINALE && !finale_sea) { finale_sea = 1; fade_to(A_FINALE); return; }   /* the tape decided: on to the sea */
        if (run_phase == RP_FINALE) { run_save(0); fade_to(A_ALBUM); return; }   /* (a finale that ends without an ending) */
    }
    if (target == ST_END) { game_save(NPLACE); fade_to(A_TITLE); return; }   /* the end: the journey is over */
    if (!on_road) {
        if (++place_sc < PLACES[place].nsc) { scene_go(PLACES[place].sc[place_sc], 0); return; }   /* more here */
        if (place + 1u >= NPLACE) { game_save(NPLACE); fade_to(A_TITLE); return; }
        fade_to(A_SLEEVE);                      /* the next side of the record */
        return;
    }
    gmode = G_DRIVE;                            /* back on the road */
    if (cu_on) { cu_on = 0; load_bg(BG_ENV0 + env_cur); cab_on = 1; dash_dirty = 1; }
    if (first == SC_PAYPHONE) {
        moving = 1; booth_st = 3; pull = 0;
        if (bit_get(ss.flag, FL_ANSWERED_PAYPHONE)) ring_vol = 0;
    } else if (first == SC_JAM_BREAK) {
        if ((uint32_t)ss.num[NV_MELODIES] > mel_before && sing_arm()) jam_st = 2;
        else { frag_from_song(station, eng_tick); frag_push(); jam_st = 3; }
    } else if (ev_on && first != SC_JAM_BREAK) {
        ev_on = 0; ev_i++; ev_done_ms = drive_ms;
    }
}

static void intro_drive(void)                   /* the intro's last lines: on black, the first drive begun behind them */
{
    stretch_start(ENV_SUBURBS);
    on_road = 1; band_on = 1;
    band_lines = 6u; band_w = 212; txt_x = 14; txt_y = 92;
    c_road_dim = RGB(150, 146, 140); c_road_shadow = RGB(0, 0, 0);
    band_build(); page_now = npage;
    intro_show = 0; intro_fade_t = 0; intro_line_t = intro_page_t = fm1_ms; full_redraw = 1;
}
static void fade_swap(void)
{
    pol_on = 0;
    if (!wash_ph) wash = 0;                     /* (the last drive's white, done with) */
    switch (fade_act) {
    case A_ARRIVE: arrive(); break;
    case A_ROAD: flip_on = 0; if (play_mode == MODE_STORY) stretch_start(next_env); else leg_start(); break;
    case A_FORK:
        load_bg(BG_ENV0 + run_env); cab_on = 0; cu_on = 0; band_on = 0; gmode = G_FORK; run_phase = RP_FORK; fork_away = 0;
        fork_make(); run_save(1); full_redraw = 1; au_gain = 140;
        if (shelf_dirty) { au_hold(); (void)blob_save(4, &shelf, sizeof shelf); au_mute = 0; shelf_dirty = 0; }   /* (a new trinket, saved) */
        { static char t[24]; char *q = put_s(t, "fork_"); put_u(q, run_k + 1u); SHOT(t, 1500u); }
        break;
    case A_FINALE:                              /* the end of the road: the sea, the tape */
        place = finale_sea ? NPLACE - 1u : NPLACE - 2u; run_phase = RP_FINALE; arrive(); break;   /* the tape, then the sea */
    case A_ALBUM: album_show(); break;
    case A_INTRO2: intro_drive(); break;
    case A_FLIP:                                /* half way: the tape in the dark, side A; it turns over */
        cab_on = 0; cu_on = 0; band_on = 0; gmode = G_CARD; card_t0 = fm1_ms; card_scene = 0xFFFFu;
        flip_on = 1; flip_side = 0; flip_clunked = 0; flip_t0 = 0; full_redraw = 1;
        SHOT("cassette_a", 500u);
        break;
    case A_FREE: play_mode = MODE_FREE; st_mask = (1u << NSTATIONS) - 1u; run_phase = RP_NONE; st_reset(); drive_begin(run_env); break;
    case A_SLEEVE: flip_on = 0; if (play_mode == MODE_STORY) place = RUN_CHAPTER[run_k % RUN_LEN];   /* (the chapter's sleeve) */
        SHOT(place == 0 ? "sleeve_side_a_1" : place == 1 ? "sleeve_side_a_2" : place == 2 ? "sleeve_side_b_3" : place == 3 ? "sleeve_side_b_4" : "sleeve_side_b_5", 1200u);
        load_bg(play_mode == MODE_STORY ? ART_SLEEVE1 + run_k % 8u : ART_SLEEVE1 + place % 8u);   /* (this track's sleeve) */
        cab_on = 0; gmode = G_CARD; card_t0 = fm1_ms; card_scene = 0xFFFFu; break;
    case A_CARD:
#if defined(DINGHY_HOST) && defined(SE_SHOTS)
        { static char t[48]; char *q = put_s(t, "card_"); put_s(q, st_str(ST_SCENE[card_scene].id)); SHOT(t, 900u); }
#endif
        if (card_art == JE_CARD) { gcard_on = 1; cab_on = 0; gmode = G_CARD; card_t0 = fm1_ms; full_redraw = 1; SHOT("story_card", 900u); break; }
        load_bg(card_art); cab_on = 0; gmode = G_CARD; card_t0 = fm1_ms; break;
    case A_BACK: gcard_on = 0; load_bg(BG_ENV0 + env_cur); cab_on = 1; dash_dirty = 1; gmode = G_DRIVE;
        if (card_scene == JE_SCENE) { je_begin(); break; }   /* (the journey's story: its two pages) */
        scene_go(card_scene, 1); break;
    case A_TITLE: SHOT("title", 900u); load_bg(ART_TITLE); cab_on = 0; gmode = G_TITLE; music = M_RADIO; play_mode = MODE_STORY; run_phase = RP_NONE;
        saved_place = run_load(); title_sel = 0;
        if (tape_back) { tape_back = 0; tape_drive = 0; tape_on = 1; tape_view = 0; eng_rate = 65536; eng_pitch = 0; apply_mutes(); full_redraw = 1; }   /* (back to the four tracks) */
        else if (tape_on || tape_drive) tape_close();
        break;
    }
}

static void new_journey(void) { st_reset(); nfrag = 0; frag_heard = 0; place = 0; }
static void go_on(void)                         /* from the save */
{
    ss = sv.ss; nfrag = sv.nfrag > NFRAG ? NFRAG : sv.nfrag; frag_heard = nfrag;
    memcpy(frags, sv.frags, sizeof frags);
    station = sv.station % NSTATIONS; place = sv.place;
}

static void drive_tick(uint32_t dt)             /* the leg: environments and events, by time driven */
{
    const leg_t *L = &LEGS[place];
    {
        uint32_t tk = eng_tick, dtk = tk >= cam_tick ? tk - cam_tick : tk;
        if (dtk > BAR / 2u) dtk = 0;            /* (a jump to the chorus) */
        cam_tick = tk;
        {   /* the bends. After a bend, usually a straight (3 in 4); after a straight, usually a bend (3 in 4). Straights
             * run 5-9, 10-18 or 20-35 s (4, 4 and 2 in 10), bends 3-8 s, each its own tightness: from a sweep to as tight as the road allows (the mountains
             * and the coast wind most, the city hardly). Eased in and out by distance, so a stopped car holds its bend. */
            static const uint8_t BEND[NENV] = {56, 64, 88, 116, 32, 20, 24, 48, 60, 12, 36, 76, 50, 0, 60, 50, 30, 64, 20, 96, 40, 70, 44, 60, 52, 44, 30, 24};   /* desert plains coast mountains town city saltflats canyon lake bridge suburbs (the tunnel: straight - its mouth is scenery, it can't bend with the road) */
            static uint32_t bend_ms;
            int32_t step = (int32_t)(spd * dt) * 256 / 1500;   /* (a full mountain bend in about 3 s at 55) */
            if (drive_ms < 300u) { bend_ms = 3000u; curve_tgt = 0; }   /* (a new leg: straight to start) */
            if (moving && drive_ms >= bend_ms) {
                uint32_t h = hash2(drive_ms, fm1_ms * 7u + 1u), amp = BEND[env_cur % NENV];
                uint32_t straight = curve_tgt ? (h % 4u) != 0u : (h % 4u) == 0u;   /* after a bend, 3 in 4 a straight */
                if (straight) {                  /* a straight: short (5-9 s), middling (10-18 s) or long (20-35 s) */
                    uint32_t r = (h >> 8) % 10u, len = r < 4u ? 5000u + (h >> 12) % 4000u : r < 8u ? 10000u + (h >> 12) % 8000u : 20000u + (h >> 12) % 15000u;
                    curve_tgt = 0; bend_ms = drive_ms + len;
                }
                else {
                    uint32_t t = 20u + (h >> 12) % 81u;   /* 20-100 % of the road's tightest */
                    int32_t dir = ((h >> 20) & 1u) ? 1 : -1;
                    curve_tgt = (int32_t)(amp * t / 100u) * dir;
                    bend_ms = drive_ms + 3000u + (h >> 8) % 5000u;
                }
            }
            if (env_cur == ENV_TUNNEL) { curve_tgt = 0; curve_q8 = 0; }   /* (the tunnel: dead straight from the moment it's there - its
                                                 * light at the end is the picture's, and a bend brought in from the road before
                                                 * left it off the road while it eased out) */
            if (curve_q8 < curve_tgt * 256) { curve_q8 += step; if (curve_q8 > curve_tgt * 256) curve_q8 = curve_tgt * 256; }
            else if (curve_q8 > curve_tgt * 256) { curve_q8 -= step; if (curve_q8 < curve_tgt * 256) curve_q8 = curve_tgt * 256; }
            curve_px = curve_q8 / 256;
            /* going round, the heading turns: the sky slides the other way (about 30 px a second in the tightest bend at 55) */
            sky_q8 += curve_px * (int32_t)(spd * dt) / 120;
            sky_q8 %= 480 * 256; if (sky_q8 < 0) sky_q8 += 480 * 256;
            sky_px = (sky_q8 >> 9) << 1;            /* (in 2-pixel steps: half as many redraws) */
        }
        if (fin_t0) dtk = dt * BAR / 2400u * spd / 55u;   /* (the last song over: the road still goes by, at your speed) */
        if (moving) {
            drive_ms += dt * spd / 55u;         /* the journey goes by distance: faster, sooner */
            cam_acc += dtk * (uint32_t)SPQ8 * brake_k / 256u;   /* a pole every bar (braking: slowing with the car) */
            cam_u += (int32_t)(cam_acc / BAR); cam_acc %= BAR;
        }
    }
    cam = cam_u % (24 * SPQ8);
#if SE_TEST
    {   /* (testing) an encounter 40-90 s of road after the last, at random: an encounter, the phone, the jam break, a broadcast; and now and
         * then a landmark or a moon. No timetable, no arrivals. */
        static uint32_t t_ev, t_lm, last_done = 0xFFFFFFFFu, last_kind = 99;
        uint32_t r, k;
        if (drive_ms < 400u) { t_ev = 30000u; t_lm = 18000u; last_done = 0xFFFFFFFFu; }
        if (ev_done_ms != last_done && !ev_on) { last_done = ev_done_ms; if (ev_done_ms) t_ev = ev_done_ms + 40000u + hash2(fm1_ms, 3u) % 50000u;   /* (40-90 s of road between encounters) */ }
        if (0 && !ev_on && !band_on && !fade_ph && booth_st != 1 && booth_st != 3 && drive_ms >= t_ev) {   /* (the old random encounters: gone) */
            static const uint16_t ENC[5] = {SC_HITCHHIKER, SC_WORLDS_LARGEST_CASSETTE, SC_OUT_OF_GAS, SC_WEDDING, SC_MOTEL};
            r = hash2(fm1_ms, drive_ms) % 9u;
            if (r == last_kind) r = (r + 1u) % 9u;
            last_kind = r; ev_on = 1;
            if (r == 0u) { booth_st = 1; booth_u = cam_u + 7 * SPQ8; ring_t = 0; ring_vol = 1; pull = 1; }
            else if (r == 1u) { jam_st = 1; scene_go(SC_JAM_BREAK, 1); }
            else if (r == 7u) scene_go(SC_FIRST_ECHO, 1);
            else if (r == 8u) scene_go(SC_WEDDING_DEDICATION, 1);
            else road_scene(ENC[r - 2u]);
        }
        if (drive_ms >= t_lm && (strange_lvl() < 3u || zone_on || play_mode != MODE_STORY)) t_lm = drive_ms + 5000u;   /* (no landmarks before the fourth road, nor in the zone, nor
                                                                                                                  * off the story: free drive and the groovebox keep to ordinary roads) */
        if (drive_ms >= t_lm) {
            uint32_t kind = 1u + hash2(fm1_ms, 11u) % 8u;
            t_lm = drive_ms + (SE_TOUR ? 7000u + hash2(fm1_ms, 13u) % 5000u : 25000u + (7u - strange_lvl()) * 9000u + hash2(fm1_ms, 13u) % 20000u);   /* (rarer early, then every 25-45 s) */
            if (kind == LM_MOON) { if (!moon_on) { moon_on = 1; moon_t0 = drive_ms; } }
            else for (k = 0; k < 2u; k++) if (!lm_on[k]) { lm_on[k] = 1; lm_kind[k] = kind; lm_u[k] = cam_u + 8 * SPQ8; break; }
        }
    }
#endif
    if (!SE_TEST && seg_i < L->nseg && drive_ms >= L->seg[seg_i].at * 1000u && !wash_ph) { wash_ph = 1; wash_t0 = fm1_ms; wash_env = L->seg[seg_i].env; seg_i++; }
    {   /* the leg's landmarks: they appear far ahead and come to you; the moon rises for a while */
        uint32_t i, k;
        for (i = 0; i < (SE_TEST ? 0u : L->nlm); i++)
            if (!((lm_spawned >> i) & 1u) && drive_ms >= L->lm[i].at * 1000u) {
                lm_spawned |= 1u << i;
                if (L->lm[i].kind == LM_MOON) { moon_on = 1; moon_t0 = drive_ms; }
                else for (k = 0; k < 2u; k++) if (!lm_on[k]) { lm_on[k] = 1; lm_kind[k] = L->lm[i].kind; lm_u[k] = cam_u + 8 * SPQ8; break; }
            }
        for (k = 0; k < 2u; k++) if (lm_on[k]) { lm_z[k] = lm_u[k] - cam_u + 256; if (lm_z[k] < 200) { lm_on[k] = 0; full_redraw = 1; } }
        {   /* the roadside's chance things: one every 5-12 s of road, of this road's kinds */
            static const uint8_t KINDS[NENV][14] = {   /* each road's chance things (repeats weight them): ordinary and strange */
                {RS_RING, RS_BLOCKS, RS_NEEDLE, RS_HOUSE, RS_WINDMILL, RS_COW, RS_HORSE, RS_DISH, RS_SIGN, RS_CHAIR, RS_DEADTREE, RS_MAILBOX, RS_TV, RS_CUBE},   /* desert */
                {RS_TREE, RS_TREE, RS_HOUSE, RS_WINDMILL, RS_COW, RS_HORSE, RS_BLOCKS, RS_BALES, RS_MAILBOX, RS_CHAPEL, RS_DEADTREE, RS_BED, RS_FLOORLAMP, RS_CASSETTE},   /* plains */
                {RS_HOUSE, RS_HOUSE, RS_TREE, RS_RING, RS_NEEDLE, RS_BLOCKS, RS_HORSE, RS_LIGHTHOUSE, RS_LIGHTHOUSE, RS_MAILBOX, RS_CHAPEL, RS_BED, RS_CUBE, RS_TV},   /* coast */
                {RS_TREE, RS_DEER, RS_DEER, RS_HOUSE, RS_RING, RS_TREE, RS_HORSE, RS_CHAPEL, RS_DEADTREE, RS_STONES, RS_MAILBOX, RS_CUBE, RS_FLOORLAMP, RS_BED},   /* mountains */
                {RS_TREE, RS_TREE, RS_TREE, RS_BLOCKS, RS_NEEDLE, RS_TREE, RS_TREE, RS_MAILBOX, RS_SIGN, RS_DEADTREE, RS_MAILBOX, RS_TV, RS_FLOORLAMP, RS_CHAIR},   /* town */
                {RS_NEEDLE, RS_BLOCKS, RS_RING, RS_TREE, RS_NEEDLE, RS_BLOCKS, RS_TREE, RS_MAILBOX, RS_DEADTREE, RS_TREE, RS_SIGN, RS_TV, RS_CUBE, RS_FLOORLAMP},   /* city */
                {RS_RING, RS_NEEDLE, RS_BLOCKS, RS_STONES, RS_DISH, RS_MAST, RS_CHAIR, RS_WINDMILL, RS_SIGN, RS_DEADTREE, RS_MAILBOX, RS_CUBE, RS_BED, RS_TV},   /* salt flats */
                {RS_STONES, RS_NEEDLE, RS_RING, RS_BLOCKS, RS_HORSE, RS_DISH, RS_SIGN, RS_CHAIR, RS_MAST, RS_DEADTREE, RS_MAILBOX, RS_CASSETTE, RS_TV, RS_CUBE},   /* canyon */
                {RS_TREE, RS_TREE, RS_HOUSE, RS_DEER, RS_CHAIR, RS_SIGN, RS_STONES, RS_WINDMILL, RS_DEADTREE, RS_CHAPEL, RS_MAILBOX, RS_BED, RS_FLOORLAMP, RS_CUBE},   /* lake */
                {RS_SIGN, RS_NEEDLE, RS_RING, RS_MAST, RS_SIGN, RS_BLOCKS, RS_NEEDLE, RS_CHAIR, RS_LIGHTHOUSE, RS_SIGN, RS_MAILBOX, RS_CUBE, RS_TV, RS_CASSETTE},   /* bridge */
                {RS_MAILBOX, RS_TREE, RS_TREE, RS_SIGN, RS_WTOWER, RS_TREE, RS_MAILBOX, RS_CHAPEL, RS_DEADTREE, RS_MAILBOX, RS_TREE, RS_BED, RS_FLOORLAMP, RS_TV},   /* suburbs */
                {RS_DEER, RS_DEER, RS_STONES, RS_CHAIR, RS_SIGN, RS_HOUSE, RS_RING, RS_DEER, RS_DEADTREE, RS_CHAPEL, RS_MAILBOX, RS_BED, RS_CUBE, RS_FLOORLAMP},   /* forest */
                {RS_HOUSE, RS_TREE, RS_SIGN, RS_WTOWER, RS_SILO, RS_COW, RS_HORSE, RS_MAST, RS_DEADTREE, RS_MAILBOX, RS_BALES, RS_TV, RS_BED, RS_CASSETTE},   /* rain */
                {RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN, RS_SIGN},   /* tunnel (none) */
                {RS_SIGN, RS_COW, RS_HORSE, RS_HOUSE, RS_MAST, RS_DISH, RS_STONES, RS_RING, RS_WINDMILL, RS_BALES, RS_MAILBOX, RS_CUBE, RS_BED, RS_CASSETTE},   /* wind farm */
                {RS_SIGN, RS_MAST, RS_NEEDLE, RS_RING, RS_DISH, RS_CHAIR, RS_MAILBOX, RS_WTOWER, RS_BLOCKS, RS_DEADTREE, RS_CHAPEL, RS_TV, RS_FLOORLAMP, RS_CUBE},   /* night highway */
                {RS_SILO, RS_SILO, RS_WINDMILL, RS_HOUSE, RS_WTOWER, RS_COW, RS_HORSE, RS_BALES, RS_BALES, RS_MAILBOX, RS_CHAPEL, RS_BED, RS_CASSETTE, RS_CHAIR},   /* wheat */
                {RS_HOUSE, RS_DEER, RS_STONES, RS_SIGN, RS_CHAIR, RS_MAST, RS_RING, RS_DEER, RS_CHAPEL, RS_DEADTREE, RS_MAILBOX, RS_CUBE, RS_BED, RS_FLOORLAMP},   /* snow */
                {RS_SIGN, RS_NEEDLE, RS_BLOCKS, RS_MAST, RS_WTOWER, RS_SIGN, RS_RING, RS_LIGHTHOUSE, RS_LIGHTHOUSE, RS_MAILBOX, RS_DEADTREE, RS_CASSETTE, RS_TV, RS_CUBE},   /* harbour */
                {RS_HOUSE, RS_DEER, RS_STONES, RS_SIGN, RS_RING, RS_TREE, RS_HOUSE, RS_LIGHTHOUSE, RS_LIGHTHOUSE, RS_CHAPEL, RS_DEADTREE, RS_BED, RS_CUBE, RS_NEEDLE},   /* rocky coast */
                {RS_STONES, RS_HORSE, RS_SIGN, RS_HOUSE, RS_DEADTREE, RS_STONES, RS_WINDMILL, RS_DISH, RS_RING, RS_NEEDLE, RS_MAILBOX, RS_CHAIR, RS_TV, RS_CUBE},   /* painted desert */
                {RS_TREE, RS_TREE, RS_HOUSE, RS_CHAPEL, RS_DEER, RS_HORSE, RS_BALES, RS_MAILBOX, RS_COW, RS_RING, RS_DEADTREE, RS_BED, RS_FLOORLAMP, RS_CASSETTE},   /* autumn road */
                {RS_HOUSE, RS_DEADTREE, RS_DEADTREE, RS_SIGN, RS_STONES, RS_CHAPEL, RS_MAILBOX, RS_CHAIR, RS_RING, RS_DEADTREE, RS_NEEDLE, RS_BED, RS_TV, RS_CUBE},   /* lowlands */
                {RS_DEER, RS_DEER, RS_STONES, RS_SIGN, RS_CHAIR, RS_HOUSE, RS_DEER, RS_CHAPEL, RS_DEADTREE, RS_MAILBOX, RS_RING, RS_BED, RS_CUBE, RS_FLOORLAMP},   /* redwoods */
                {RS_HOUSE, RS_DEER, RS_DEER, RS_STONES, RS_SIGN, RS_CHAPEL, RS_MAST, RS_HOUSE, RS_DEADTREE, RS_MAILBOX, RS_RING, RS_CHAIR, RS_CUBE, RS_FLOORLAMP},   /* aurora road */
                {RS_HOUSE, RS_SILO, RS_WINDMILL, RS_COW, RS_HORSE, RS_TREE, RS_BALES, RS_MAST, RS_DEADTREE, RS_MAILBOX, RS_CHAPEL, RS_TV, RS_CHAIR, RS_CASSETTE},   /* storm plains */
                {RS_HOUSE, RS_WINDMILL, RS_WINDMILL, RS_TREE, RS_COW, RS_SIGN, RS_HORSE, RS_BALES, RS_MAILBOX, RS_CHAPEL, RS_RING, RS_BED, RS_FLOORLAMP, RS_CUBE},   /* tulip fields */
                {RS_SIGN, RS_MAST, RS_SIGN, RS_BLOCKS, RS_WTOWER, RS_MAST, RS_NEEDLE, RS_DISH, RS_SIGN, RS_MAILBOX, RS_DEADTREE, RS_TV, RS_CUBE, RS_CHAIR}};   /* refinery */
            static uint32_t pr_next;
            if (drive_ms < 300u) pr_next = 8000u;
            uint32_t lvl = strange_lvl();
            if (zone_on && drive_ms >= pr_next) pr_next = drive_ms + 4000u;   /* (in the zone: nothing new by the road) */
            if (drive_ms >= pr_next && !wash_ph && env_cur != ENV_TUNNEL && lvl >= 2u) {   /* (none on the first two roads) */
                uint32_t h = hash2(drive_ms * 3u + 7u, fm1_ms), want_odd = play_mode == MODE_STORY && hash2(h, run_k * 7u + 3u) % 100u < (lvl >= 3u ? (lvl - 2u) * 18u : 0u), j, kind = RS_TREE;
                static const uint8_t ODD[10] = {RS_RING, RS_BLOCKS, RS_NEEDLE, RS_STONES, RS_CHAIR, RS_CUBE, RS_CASSETTE, RS_BED, RS_FLOORLAMP, RS_TV},
                                     PLAIN[8] = {RS_TREE, RS_HOUSE, RS_SIGN, RS_COW, RS_HORSE, RS_WINDMILL, RS_MAILBOX, RS_DEADTREE};
                pr_next = drive_ms + (lvl == 2u ? 40000u + h % 20000u : 20000u + (7u - lvl) * 4000u + h % 25000u);   /* (sparse at first, then every 20-45 s) */
                for (j = 0; j < 14u; j++) {             /* this road's own things, of the kind wanted: ordinary, or (later, more often) strange */
                    uint32_t c = KINDS[env_cur % NENV][((h >> 8) + j) % 14u];
                    if ((uint32_t)rs_odd(c) == want_odd) { kind = c; break; }
                    if (j == 13u) kind = want_odd ? ODD[(h >> 4) % 10u] : PLAIN[(h >> 4) % 8u];
                }
                for (k = 0; k < NPROP; k++) if (!pr_on[k]) {
                    uint32_t e = env_cur % NENV;
                    int32_t near = (e == 4u || e == 5u) ? 1 : 0;   /* (town and city: on the pavement, in front of the buildings) */
                    pr_on[k] = 1; pr_kind[k] = kind; pr_key[k] = h >> 12; pr_u[k] = cam_u + 9 * SPQ8;
                    pr_side[k] = ((h >> 16) & 1u) ? 1 : -1;
                    pr_off[k] = near ? (e == 4u ? 140 : 178) + (int32_t)((h >> 18) % 30u) : 260 + (int32_t)((h >> 18) % 320u);   /* (between the lamps and the shopfronts) */
                    if (kind == RS_HOUSE && near) pr_kind[k] = RS_TREE;
                    if (!near && kind >= RS_COW && kind <= RS_DEER) pr_off[k] = 190 + (int32_t)((h >> 18) % 120u);   /* (animals graze nearer the road) */
                    if (e == 3u || e == ENV_FOREST || e == ENV_ROCKCOAST || e == ENV_SNOW) pr_off[k] = 300 + (int32_t)((h >> 18) % 160u);
                    if (e == ENV_REDWOODS) pr_off[k] = 104 + (int32_t)((h >> 18) % 30u);   /* (the redwoods: between the road and the trunks) */   /* (the mountains: beyond the pines, not behind them) */
                    break;
                }
            }
            for (k = 0; k < NPROP; k++) if (pr_on[k]) { pr_z[k] = pr_u[k] - cam_u + 256; if (pr_z[k] < 120) pr_on[k] = 0; }
        }
        if (moon_on) { moon_rise = (drive_ms - moon_t0) / 300u; if (drive_ms - moon_t0 > 60000u) { moon_on = 0; full_redraw = 1; } }
    }
    if (booth_st == 1 || booth_st == 3) {       /* the telephone */
        booth_z = booth_u - cam_u + 256;
        if (ring_vol) {
            int32_t v = booth_z > 0 ? (SPQ8 * 2 * 256) / booth_z : 256;
            ring_vol = v < 24 ? 24 : v > 256 ? 256 : v;
        }
        if (booth_st == 1 && pull && booth_z <= STOP_Z) { moving = 0; booth_st = 2; road_scene(SC_PAYPHONE); }
        else if (booth_z < 200) { booth_st = 4; booth_z = 0; ring_vol = 0; full_redraw = 1; ev_on = 0; ev_i++; ev_done_ms = drive_ms; }
    }
    if (jam_st == 2 && !sg.armed && !sg.on) jam_st = 3;
    if (jam_st == 3) { jam_st = 0; ev_on = 0; ev_i++; ev_done_ms = drive_ms; }
    if (!SE_TEST && !ev_on && ev_i < L->nev && !band_on && !fade_ph && drive_ms >= L->ev[ev_i].at * 1000u
        && (ev_i == 0 || drive_ms >= ev_done_ms + 10000u)) {
        const lev_t *E = &L->ev[ev_i];
        ev_on = 1;
        switch (E->kind) {
        case V_PHONE: booth_st = 1; booth_u = cam_u + 7 * SPQ8; ring_t = 0; ring_vol = 1; pull = 1; break;   /* (it stops there) */
        case V_JAM: jam_st = 1; scene_go(SC_JAM_BREAK, 1); break;
        default: road_scene(E->scene); break;
        }
    }
    if (!SE_TEST && ev_i >= L->nev && !band_on && !fade_ph && drive_ms >= L->arrive * 1000u && drive_ms >= ev_done_ms + 8000u) {
        place++;
        fade_to(A_ARRIVE);
    }
}

static void hud_compose(void)
{
    char *p = hud_line;
    hud_line[0] = 0; hud_left[0] = 0;
    hud_ink = RGB(250, 238, 210);               /* (the title's menu, cream on the sea) */
    hud_foot = gmode == G_TITLE;
    hud_on = (gmode == G_DRIVE && !cab_on && !cu_on) || (gmode == G_TITLE && !fade_ph && !shelf_on);
    if (gmode == G_DRIVE && !cab_on && !cu_on) put_s(hud_left, ST_NAME[station]);
    if (gmode == G_DRIVE) {                     /* the dashboard: speed, fuel, the radio's message, the tape, keepsakes */
        uint32_t keep, kind = 0, val = 0, target, enc;
        int32_t brake_rate;
        int32_t gt;
        /* an encounter (not a broadcast, not the jam break) stops the car; the music carries on, faded down */
        enc = band_on && on_road && !intro_on && ST_SCENE[sc_first].type != 5u && sc_first != SC_JAM_BREAK;   /* (not the intro: you're setting off) */
        if (enc) { moving = 0; enc_hold = 1; }
        else if (enc_hold) { enc_hold = 0; moving = 1; }
        target = moving && !paused ? (uint32_t)thr : 0u;
        brake_rate = 0;
        if (play_mode == MODE_STORY && run_phase == RP_AFTER) target = 0;   /* (the road's done: stopped for its story) */
        if (play_mode == MODE_STORY && run_phase == RP_DRIVE && cur_def && eng_tick + 2u * BAR > cur_def->end_tick && target
            && run_k + 1u < RUN_LEN) {          /* the last two bars: braking to a stop (the last track doesn't: it drives on) */
            uint32_t left = cur_def->end_tick > eng_tick ? cur_def->end_tick - eng_tick : 0u;
            brake_rate = (int32_t)((30u + target) * 65536u / 85u);   /* (the song keeps the speed you were going: it ends on time) */
            target = target * left / (2u * BAR);
        }
        if (paused) ;                           /* (paused: the speedometer holds) */
        else if (spd < target) spd++; else if (spd > target) spd -= spd > target + 2u ? 3u : 1u;
        if (brake_rate) {                       /* braking: the road goes by slower and slower with the speed, to a stop */
            if (!brake0) brake0 = spd ? spd : 1u;
            brake_k = spd >= brake0 ? 256u : spd * 256u / brake0;
        } else { brake0 = 0; brake_k = 256; }
        {   static uint32_t mt;                 /* (the miles driven: the story card's "mile") */
            uint32_t dm = fm1_ms - mt; mt = fm1_ms;
            if (dm < 200u && run_phase == RP_DRIVE && !paused) road_mq += spd * dm;
        }
        if (paused) { eng_rate = 0; eng_pitch = 0; gt = 0; }                   /* paused: the song stops, the sound fades out */
        else if (enc) { eng_rate = 65536; eng_pitch = 0; gt = 72; }           /* stopped for an encounter: the music fades down */
        else if (brake_rate) { eng_rate = brake_rate; eng_pitch = 0; gt = 256; }   /* braking at the song's end: the song plays out */
        else {
            eng_rate = spd ? (int32_t)((30u + spd) * 65536u / 85u) : 0;       /* the song goes with the car's speed (gently: 10 mph about half pace) */
            eng_pitch = spd < 8u ? -(int32_t)(8u - spd) * 12 * 256 / 8 : 0;   /* (the last few mph to a stop: the tape stopping) */
            gt = spd >= 8u ? 256 : (int32_t)spd * 32;
        }
        if (drv_gain < gt) drv_gain += paused ? 32 : 12; else if (drv_gain > gt) drv_gain -= paused ? 40 : 12;
        if (drv_gain < 0) drv_gain = 0;
        if (drv_gain > 256) drv_gain = 256;
        au_gain = drv_gain;
        vfd_msg[0] = 0;
        if (sg.armed) { put_s(vfd_msg, "GET READY"); kind = 1; }
        else if (sg.on) { put_s(vfd_msg, "PLAY ALONG"); kind = 1; val = (uint32_t)bar_at(cur_meta, eng_tick); }
        else if (paused) { put_s(vfd_msg, "PAUSED"); kind = 2; }
        else if (lp_st == LP_ARMED || lp_st == LP_REC) {
            put_s(vfd_msg, "REC"); kind = 3;
            val = lp_st == LP_REC ? (eng_tick - lp_t0) / BAR + 1u : 0u;
        } else if (knob_t && fm1_ms - knob_t < 1500u) {
            put_s(vfd_msg, KNOB_NAME[knob_k]); kind = 5;
            val = knob_k == 0u ? (uint32_t)thr * 100u / 82u : knob_k == 1u ? (uint32_t)(djf + 127) * 100u / 254u
                : knob_k == 2u ? (uint32_t)echo * 100u / 255u : (uint32_t)drv * 100u / 127u;
        } else if (lp_st == LP_LOOP) { put_s(vfd_msg, "LOOP"); kind = 4; val = eng_tick >= lp_cyc ? (eng_tick - lp_cyc) / BAR % 4u + 1u : 4u; }
        if ((kind << 24 | val << 8 | mix_off) != vfd_kv) { vfd_kv = kind << 24 | val << 8 | mix_off; vfd_kind = kind; vfd_val = val; dash_dirty = 1; }
        keep = bit_get(ss.unl, UN_DUST_CREEK_POSTCARD) | bit_get(ss.unl, UN_HOME_POSTCARD) << 1 | bit_get(ss.unl, UN_MOTEL_KEY) << 2;
        if (spd != spd_shown || (uint32_t)ss.num[NV_FUEL] != fuel_shown || nfrag != tape_shown || keep != keep_shown
            || !eng_streq(vfd_msg, vfd_shown) || sg.on) {
            dash_dirty = dash_dirty || spd != spd_shown || (uint32_t)ss.num[NV_FUEL] != fuel_shown || nfrag != tape_shown
                         || keep != keep_shown || !eng_streq(vfd_msg, vfd_shown);
            spd_shown = spd; fuel_shown = (uint32_t)ss.num[NV_FUEL]; tape_shown = nfrag; keep_shown = keep;
            put_s(vfd_shown, vfd_msg);
        }
        if (sg.on && bar_at(cur_meta, eng_tick) != (int32_t)sg.last_bar) dash_dirty = 1;   /* the bar count moves on */
    } else { eng_rate = 65536; eng_pitch = 0; }
    if (cm_mood && !paused) eng_pitch += sine(fm1_ms * 1301505u) * 9 / 32767 + sine(fm1_ms * 3904515u + 0x40000000u) * 3 / 32767;   /* (a worn tape's wow, about 4 cents) */
    {   /* the readout's line (HOME held): the sound's last and worst block in us, pictures a second, the screen sent */
        char *r = perf_line;
#ifdef DINGHY_HOST
        r = put_s(r, "host ");
#else
        r = put_s(r, "AUDIO "); r = put_u(r, au_last_us); r = put_s(r, "/"); r = put_u(r, au_peak_us); r = put_s(r, "us ");
#endif
        r = put_u(r, fps); r = put_s(r, "fps "); r = put_u(r, sent_pct); put_s(r, "%");
    }
    if (0) {
    } else if (gmode == G_TITLE && !shelf_on && !tape_on) {   /* the menu: SELECT to move, PLAY to go */
        static const char *const OPT[5] = {"CONT.", "STORY", "DRIVE", "SHELF", "GROOVE"};
        uint8_t ids[5];
        uint32_t i, n = title_opts(ids);
        hud_nopt = n; hud_sel = title_sel;
        for (i = 0; i < n; i++) {
            uint32_t o = ids[i];
            hud_opt[i] = OPT[o];
            if (i) p = put_s(p, "  ");
            if (i == title_sel) { p = put_s(p, "["); p = put_s(p, OPT[o]); p = put_s(p, "]"); } else p = put_s(p, OPT[o]);
        }
    }
    else if (gmode == G_DRIVE && !cab_on) {
        if (sg.armed) put_s(p, "GET READY");
        else if (sg.on) {
            int32_t b = bar_at(cur_meta, eng_tick) - (int32_t)sg.b0 + 1;
            p = put_s(p, "PLAY ALONG "); p = put_u(p, (uint32_t)(b < 1 ? 1 : b)); p = put_s(p, "/"); put_u(p, sg.nbars);
        } else if (paused) put_s(p, "PAUSED");
    }
}

/* ======================================================================== main */
#ifndef DINGHY_HOST
#include "fm1_cpu.h"
#define CPU_REST() fm1_idle()                   /* the core sleeps until an interrupt (saves power; an emulator skips it) */
#else
#define CPU_REST() ((void)0)
#endif
/* ---- MIDI in: a note from the TRS jack or USB (any channel) is a key - the one that plays that pitch at the keys' octave
 * (folded into the 27 if it's off either end). From here it goes wherever the FM-1's keys go: playing along, REC's loop,
 * the sing-along, FOUR TRACK's keys, its piano roll and its recording. Each note's key is kept, so its note-off finds it
 * whatever the octave is by then. (Velocity: the keys have none, so neither does this.) */
static uint8_t midi_key_of[128], midi_cnt[27];
static void midi_in(void)
{
    uint8_t st, d1, d2;
    while (midi_get(&st, &d1, &d2)) {
        uint32_t ty = st & 0xF0u, n = d1 & 127u;
        if (ty == 0x90u && d2) {
            int32_t oct = tape_on && tape_view ? tp_oct : sg.oct, k = (int32_t)n - KEY_LO - 12 * oct;
            while (k < 0) k += 12;
            while (k > 26) k -= 12;
            if (midi_key_of[n]) continue;       /* (already down) */
            midi_key_of[n] = (uint8_t)(k + 1);
            if (midi_cnt[k]++ == 0u) { midi_keys |= 1u << k; midi_edges |= 1u << k; }
        } else if (ty == 0x80u || ty == 0x90u) {
            uint32_t k;
            if (!midi_key_of[n]) continue;
            k = midi_key_of[n] - 1u; midi_key_of[n] = 0;
            if (midi_cnt[k] && --midi_cnt[k] == 0u) midi_keys &= ~(1u << k);
        } else if (ty == 0xB0u && (d1 == 123u || d1 == 120u)) {   /* (all notes off / all sound off) */
            memset(midi_key_of, 0, sizeof midi_key_of); memset(midi_cnt, 0, sizeof midi_cnt); midi_keys = 0;
        }
    }
}

/* ---- the battery: a low-battery warning (as in Obscura Line, Quartet and the Clavioline). The battery reaches the ADC
 * (ch3) through a divider no document gives: BATT_LOW is about 10 % left for a lithium cell (~3.6 V) through an assumed
 * 1:2 divider - an ESTIMATE. The reading doesn't follow USB power, so the warning hides while a computer is connected */
#define BATT_LOW 558
#define BATT_OK 570                             /* (the warning clears above this) */
static int32_t batt_avg = -1;                   /* the raw reading x16, smoothed over ~4 s; -1 = none yet */
static int32_t batt_read(void)
{
#ifdef DINGHY_HOST
#ifdef HOST_BATT
    return HOST_BATT;                           /* (a host build can pretend: -DHOST_BATT=500) */
#else
    return -1;
#endif
#else
    return fm1_adc_read(FM1_ADC_BATT);
#endif
}
static uint32_t usb_powered(void)               /* plugged in to a computer: the host is sending USB frames */
{
#ifdef DINGHY_HOST
#ifdef HOST_USB
    return 1u;
#else
    return 0u;
#endif
#else
    return usb.up && usb.config && !usb.suspended;
#endif
}
static void batt_poll(void)                     /* main loop, 4 times a second */
{
    static uint32_t bt;
    int32_t v;
    if (fm1_ms - bt < 250u) return;
    bt = fm1_ms;
    if ((v = batt_read()) < 0) return;
    if (batt_avg < 0) batt_avg = v * 16;
    batt_avg += (v * 16 - batt_avg) / 16;
    if (!batt_low && batt_avg < BATT_LOW * 16) batt_low = 1;
    else if (batt_low && batt_avg > BATT_OK * 16) batt_low = 0;
}

#define FRAME_MS 80u                            /* a new picture every 80 ms (12.5 fps), as Obscura Line does */
static void app_main(void)
{
    uint32_t fps_t = fm1_ms, frames = 0, rel, b, next_frame = fm1_ms, sent_sum = 0, last_t = fm1_ms, listen_t = 0;
    int32_t e;
    rows_init();
    cab_init();
    zone_tables();
#if defined(DINGHY_HOST) && defined(SE_COUNT)
    atexit(se_count_report);
#endif
    st_reset();
    load_bg(ART_TITLE);
    saved_place = run_load();
    shelf_load();
    set_palette(0, 0, 256, 256);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    au_gain = 160;
    play_song(0, PH_NONE);
    for (;;) {
        uint32_t now, next = station, keys_any;
        platform_poll();
        now = fm1_ms;
        b = fm1_input_edges(&rel);
        midi_in();                              /* (MIDI notes in: onto the keys, before anything reads them) */
        batt_poll();
        e = fm1_enc_take(ENC_SELECT);
        {   /* HOME held for five seconds, anywhere: the sound's timing readout, across the top, on or off */
            static uint32_t hh_t0, hh_down, hh_done;
            if (fm1_in.buttons & (1u << BTN_HOME)) {
                if (!hh_down) { hh_down = 1; hh_t0 = now; }   /* (was now | 1: on an even millisecond that started the hold a millisecond
                                                               * in the future, now - hh_t0 wrapped, and a tap toggled the readout) */
                if (!hh_done && now - hh_t0 >= 5000u) { perf_on ^= 1u; hh_done = 1; full_redraw = 1; }   /* (five seconds: never by accident) */
            } else { hh_down = 0; hh_done = 0; }
        }
        {   /* (a tool for testing) OCT+ held for three seconds: the song jumps to its last bars - on a story run, then the
             * braking, the story, the fork */
            static uint32_t dev_t0, dev_down, dev_done;
            if (fm1_in.buttons & (1u << BTN_OCT_UP)) {
                if (!dev_down) { dev_down = 1; dev_t0 = now; }   /* (as HOME's hold: now | 1 let a tap skip the song) */
                if (!dev_done && now - dev_t0 >= 3000u && gmode == G_DRIVE && cur_def && !band_on && !fade_ph && !paused) {
                    uint32_t to = cur_def->end_tick > 3u * BAR ? cur_def->end_tick - 3u * BAR : 0u;
                    if (to > eng_tick) eng_seek_tick = (int32_t)(to / BAR * BAR);
                    dev_done = 1;
#ifdef DINGHY_HOST
                    printf("%6u ms  (dev) skip to the end of the song\n", (unsigned)now);
#endif
                }
            } else { dev_down = 0; dev_done = 0; }
        }
        {   /* the drive's two knobs, as everywhere: SELECT is where (free drive: the road), ALGORITHM is what plays (the station;
             * FOUR TRACK's tape). From here on, on the road, e is ALGORITHM's turn - the radio, its tip, its "tune in" all read
             * it. (Not under the menu or the options, nor a story's page: there SELECT moves, as it does everywhere.) */
            int drv = gmode == G_DRIVE && (!pop_on || pop_on == POP_TIP || pop_on == POP_FOUND) && !band_on && !keep_view;
            int32_t es = e, ea = drv ? fm1_enc_take(ENC_ALGORITHM) : 0;
            if (drv) {
                e = ea;
#if SE_TEST
                if (es && play_mode == MODE_FREE && !wash_ph && !fade_ph && !cu_on) {   /* SELECT, in free drive: the next road, or the one before */
                    wash_env = (env_cur + NENV + (uint32_t)(es > 0 ? 1 : NENV - 1)) % NENV;
                    wash_ph = 1; wash_t0 = now;
                }
#else
                (void)es;
#endif
            }
        }
        {   /* the four knobs: throttle, filter, echo, drive */
            int32_t kv[4], q, kp = fm1_enc_take(ENC_PRESETS);
            kv[0] = fm1_enc_take(ENC_KNOB1) + kp;   /* (PRESETS too: the speed) */ kv[1] = fm1_enc_take(ENC_KNOB2); kv[2] = fm1_enc_take(ENC_KNOB3); kv[3] = fm1_enc_take(ENC_KNOB4);
            if (cover_on && cov_rep) {          /* (the shelf full: any knob chooses which to replace) */
                cov_knob += kv[0] + kv[1] + kv[2] + kv[3] + fm1_enc_take(ENC_ALGORITHM);
                kv[0] = kv[1] = kv[2] = kv[3] = 0;
            } else if ((cover_on && !cov_saved_t) || (gmode == G_TITLE && shelf_on && shelf_cov)) {   /* (a cover up: the knobs make it yours) */
                for (q = 0; q < 4; q++) { cover_turn((uint32_t)q, kv[q]); kv[q] = 0; }
            }
            if (gmode == G_TITLE && tape_on) {   /* (FOUR TRACK: KNOB1 the tempo; ALGORITHM a track's station, or a setting) */
                tape_kv[0] += kv[0] - kp; tape_pre += kp; kv[0] = 0;   /* (PRESETS: the tempo; KNOB1: a new take) */
                for (q = 1; q < 4; q++) { tape_kv[q] += kv[q]; kv[q] = 0; }
                tape_alg += fm1_enc_take(ENC_ALGORITHM);
            }
            if (gmode == G_TITLE && shelf_on) {  /* (the shelf: any knob moves the choice) */
                shelf_knob += kv[0] + kv[1] + kv[2] + kv[3] + fm1_enc_take(ENC_ALGORITHM);
                kv[0] = kv[1] = kv[2] = kv[3] = 0;
            }
            if (gmode == G_FORK) {              /* (the fork: any knob turns between the two roads) */
                fork_knob += kv[0] + kv[1] + kv[2] + kv[3] + fm1_enc_take(ENC_ALGORITHM);
                kv[0] = kv[1] = kv[2] = kv[3] = 0;
            }
            for (q = 0; q < 4; q++) if (kv[q]) { knob_k = (uint32_t)q; knob_t = now | 1u; tut_kv[q] += kv[q] < 0 ? -kv[q] : kv[q]; }
            thr += kv[0]; if (thr < 0) thr = 0; if (thr > 82) thr = 82;   /* 0 (stopped: no music) to 82 mph (was 90: about 10 bpm less at the top; 75 before that) */
            djf += kv[1] * 8; if (djf < -127) djf = -127; if (djf > 127) djf = 127;
            if (djf > -8 && djf < 8) djf = 0;    /* (a notch in the middle: open) */
            echo += kv[2] * 8; if (echo < 0) echo = 0; if (echo > 255) echo = 255;
            drv += kv[3] * 8; if (drv < 0) drv = 0; if (drv > 127) drv = 127;
        }
        keys_any = gmode == G_TITLE ? key_edges() : 0;
#if defined(DINGHY_HOST) && defined(SE_AUTOPLAY)
        {   /* the PC's autopilot: through every scene (choices at random), the phone, a few notes in each sing-along */
            static uint32_t ap_t, ap_x = 12345u, ap_k, ap_band;
            if (band_on && !ap_band) ap_t = now;   /* (give each page a moment) */
            ap_band = band_on;
            if (now - ap_t >= 1500u && !fade_ph && (gmode == G_TITLE || band_on || (cover_on && now - cov_t0 > 9500u) || gmode == G_FORK)) {   /* (the cover: a while, to see it) */
                if (gmode == G_FORK && ((ap_x >> 9) & 1u)) fork_sel ^= 1u;
                ap_t = now; ap_x = ap_x * 1103515245u + 12345u;
                if (band_on && sc_nch && page_now == npage) ch_sel = (ap_x >> 16) % sc_nch;
                b |= 1u << BTN_PLAY;
            }
            static uint32_t ap_keys;
            if (sg.on) { if (now - ap_t >= 300u) { ap_t = now; fm1_in.notes = (ap_k++ % 3u) ? (1u << (7u + (ap_k * 5u) % 9u)) : 0; ap_keys = 1; } }
            else if (ap_keys) { fm1_in.notes = 0; ap_keys = 0; }   /* (only the keys it pressed itself) */
        }
#endif
        if (fade_ph) { e = 0; b &= ~((1u << BTN_PLAY) | (1u << BTN_REC) | (1u << BTN_HOME)); keys_any = 0; }
        if (gmode == G_TITLE && tape_on) { if (!fade_ph) tape_input(b, e, keys_any); b = 0; e = 0; keys_any = 0; }   /* FOUR TRACK */
        if (tape_on || tape_drive) tape_tick();
        if (keep_view) {                        /* the keepsakes, up close: PLAY (or EDIT, HOME) puts them back */
            if (b & ((1u << BTN_PLAY) | (1u << BTN_SAVE) | (1u << BTN_EDIT) | (1u << BTN_HOME))) { keep_view = 0; full_redraw = 1; dash_dirty = 1; tut_t = now; }
            if (gmode != G_DRIVE || band_on || fade_ph) { keep_view = 0; full_redraw = 1; }
            e = 0; b = 0;
        }
        if (pop_on == POP_OPTS) {               /* the options: move, switch, close */
            if (b & (1u << BTN_OCT_UP)) e++;
            if (b & (1u << BTN_OCT_DOWN)) e--;
            if (e) { pop_sel = (pop_sel + 3u + (e > 0 ? 1u : 2u)) % 3u; full_redraw = 1; }
            if ((b & (1u << BTN_PLAY)) || fm1_enc_take(ENC_ALGORITHM)) {   /* (PLAY, or a turn of ALGORITHM: switch it) */
                if (pop_sel == 0u) opt_lock ^= 1u;
                else if (pop_sel == 1u) opt_lights ^= 1u;
                else { opt_chord ^= 1u; dash_dirty = 1; }
                full_redraw = 1;
            }
            if (b & ((1u << BTN_EDIT) | (1u << BTN_HOME))) { pop_on = 0; paused = opts_paused; full_redraw = 1; dash_dirty = 1; tut_t = now; }   /* (on again) */
            e = 0; b = 0;
        } else if (pop_on == POP_FOUND) {       /* the new frequency: PLAY, tuning in, or five seconds and it's gone */
            if ((b & (1u << BTN_PLAY)) || e || now - found_t >= 5000u) { pop_on = 0; found_st = 0xFFu; full_redraw = 1; tut_t = now; }
            b &= ~(1u << BTN_PLAY);
        } else if (pop_on) {                    /* a tip (PLAY: on; REC: no more this run), or the menu */
            if (pop_on == POP_TIP) {
                uint32_t pass_b = 0, pass_e = 0, q, nn = keys_down();
                switch (tut_i) {                /* the control this tip is about: it works, and each go counts */
                case 0: tut_use += (uint32_t)tut_kv[0]; break;
                case 1: pass_e = 1; pass_b = (1u << BTN_OCT_UP) | (1u << BTN_OCT_DOWN);
                        tut_use += (uint32_t)(e < 0 ? -e : e) + ((b & pass_b) ? 1u : 0u); break;
                case 2: pass_b = 1u << BTN_FX; if (b & pass_b) tut_use++;   /* FX and the keys: one tip */
                        for (q = 0; q < 27u; q++) if (((nn & ~tut_notes) >> q) & 1u) tut_use++;
                        break;
                case 3: pass_b = 1u << BTN_REC; if (b & pass_b) tut_use++; break;
                case 4: pass_b = 1u << BTN_EDIT; if (b & pass_b) tut_use++; break;   /* (the note lock and the lights: EDIT's options open, the tip goes) */
                case 5: for (q = 0; q < 5u; q++) { pass_b |= 1u << MIX_BTN[q]; if (b & (1u << MIX_BTN[q])) tut_use++; } break;
                }
                tut_notes = nn; tut_kv[0] = tut_kv[1] = tut_kv[2] = tut_kv[3] = 0;
                if (tut_use >= TIP_USES[tut_i % NTIP] || now - tut_t >= 10000u) {   /* (used, or left ten seconds: away by itself) */ pop_on = 0; tut_i++; tut_t = now; full_redraw = 1; }
                else if ((b & (1u << BTN_REC)) && !(pass_b & (1u << BTN_REC))) { tut_off = 1; pop_on = 0; tut_i++; tut_t = now; full_redraw = 1; }
                else if ((b & (1u << BTN_PLAY)) && !(pass_b & (1u << BTN_PLAY))) { pop_on = 0; tut_i++; tut_t = now; full_redraw = 1; }
                else if (b & (1u << BTN_HOME)) { pop_on = POP_MENU; pop_sel = 0; tut_i++; tut_t = now; full_redraw = 1; b = 0; pass_e = 0; }
                b &= pass_b | ~((1u << BTN_PLAY) | (1u << BTN_REC) | (1u << BTN_HOME));   /* (a tip takes only PLAY and REC: everything else plays on) */
                (void)pass_e;
            } else {
                if (b & (1u << BTN_OCT_UP)) e++;
                if (b & (1u << BTN_OCT_DOWN)) e--;
                if (e) { pop_sel = (pop_sel + menu_n + (e > 0 ? 1u : menu_n - 1u)) % menu_n; full_redraw = 1; }
                if (b & (1u << BTN_HOME)) { pop_on = 0; full_redraw = 1; tut_t = now; }
                else if (b & (1u << BTN_PLAY)) {
                    uint32_t act = menu_n == 3u ? pop_sel : pop_sel ? 2u : 0u;   /* 0 drive on, 1 the keepsakes, 2 the title */
                    pop_on = 0; full_redraw = 1; tut_t = now;
                    if (act == 1u && tape_drive) { keys_release(); tape.env = (uint8_t)env_cur; tape_back = 1; fade_to(A_TITLE); }   /* (back to the four tracks) */
                    else if (act == 1u) keep_view = 1;
                    else if (act == 2u) {           /* back to the title */
                        if (lp_st) lp_stop();
                        if (sg.armed || sg.on) sing_end();
                        keys_release();
                        band_on = 0; intro_on = 0; paused = 0; run_phase = RP_NONE;
                        fade_to(A_TITLE);
                    }
                }
                e = 0; b = 0;                   /* (the menu takes the buttons) */
            }
        }
        if (b & (1u << BTN_HOME)) {             /* HOME: the menu, on the road (held, anywhere: the readout - above) */
            if (gmode == G_DRIVE && !band_on && !(sg.armed || sg.on) && !keep_view) { pop_on = POP_MENU; pop_sel = 0; menu_n = play_mode == MODE_STORY || tape_drive ? 3u : 2u; }
            full_redraw = 1;
        }
        if (gmode == G_TITLE && shelf_on) {      /* the shelf: SELECT to choose, PLAY its cover (and back), HOME or EDIT away */
            if (b & (1u << BTN_OCT_UP)) e++;
            if (b & (1u << BTN_OCT_DOWN)) e--;
            e += shelf_knob; shelf_knob = 0;
            if (trink_on) {                      /* the trinkets: move between those found; PLAY, HOME or EDIT back to the shelf */
                if (e) { trink_step(e); full_redraw = 1; }
                if (b & ((1u << BTN_PLAY) | (1u << BTN_HOME) | (1u << BTN_EDIT))) { trink_on = 0; full_redraw = 1; }
                b = 0; e = 0;
            }
            if (e && !shelf_cov) { shelf_sel = (shelf_sel + shelf.n + 1u + (e > 0 ? 1u : shelf.n)) % (shelf.n + 1u); full_redraw = 1; }
            if ((b & (1u << BTN_PLAY)) && shelf_sel >= shelf.n && !shelf_cov) {   /* the trinkets */
                trink_on = 1; trink_sel = 0;
                if (!(shelf.trinkets & 1u)) trink_step(1);
                full_redraw = 1; b = 0;
            }
            if (b & (1u << BTN_PLAY)) {
                shelf_cov ^= 1u; full_redraw = 1;
                if (shelf_cov) {                    /* (its cover: the album filled from the shelf) */
                    const shelf_run_t *r = &shelf.r[shelf_sel % shelf.n];
                    uint32_t t;
                    album_n = r->n;
                    for (t = 0; t < RUN_LEN; t++) album[t].env = r->env[t];
                    cover_t0 = now;
                    cv_sleeve = r->sleeve % CV_SLEEVES; cv_sat = r->look[0]; cv_warm = r->look[1]; cv_age = r->look[2]; cv_lbl_t = 0;
                } else cover_keep(shelf_sel % shelf.n);
            }
            if (b & ((1u << BTN_HOME) | (1u << BTN_EDIT))) { if (shelf_cov) cover_keep(shelf_sel % shelf.n); shelf_on = 0; shelf_cov = 0; album_n = 0; full_redraw = 1; }
            b = 0; e = 0;
        } else if (gmode == G_TITLE) {
            uint8_t ids[5];
            uint32_t n = title_opts(ids), o;
            if (b & (1u << BTN_OCT_UP)) e++;
            if (b & (1u << BTN_OCT_DOWN)) e--;
            if (title_sel >= n) title_sel = 0;
            if (title_pop) {                     /* CONTINUE or NEW STORY: SELECT (or OCT) to move, PLAY to go, HOME or EDIT back */
                if (e) { title_pop_sel ^= 1u; full_redraw = 1; }
                if (b & ((1u << BTN_HOME) | (1u << BTN_EDIT))) { title_pop = 0; full_redraw = 1; }
                else if ((b & (1u << BTN_PLAY)) || keys_any) {
                    title_pop = 0; full_redraw = 1;
                    if (title_pop_sel == 0u) { run_continue(); fade_to(A_FORK); }
                    else { run_new(); fade_to(A_SLEEVE); }
                }
                b = 0; e = 0; keys_any = 0;
            }
            if (e) { title_sel = (title_sel + n + (uint32_t)(e > 0 ? 1 : (int32_t)n - 1)) % n; }
            e = 0;
            if ((b & (1u << BTN_PLAY)) || keys_any) {
                o = ids[title_sel];
                if (o == 1u && saved_place) { title_pop = 1; title_pop_sel = 0; full_redraw = 1; }   /* STORY: go back to the journey, or start again */
                else if (o == 1u) { run_new(); fade_to(A_SLEEVE); }   /* Side A, then the intro */
                else if (o == 2u) { run_salt = fm1_ms * 2654435761u; run_env = ENV_SUBURBS; fade_to(A_FREE); }
                else if (o == 3u) { shelf_on = 1; shelf_cov = 0; shelf_sel = 0; full_redraw = 1; }   /* the shelf */
                else tape_open();               /* FOUR TRACK */
            }
        } else if (gmode == G_FORK && !fade_ph) {  /* the fork: SELECT (or OCT, or the arrows) between the two roads, PLAY to take one */
            if (b & (1u << BTN_OCT_UP)) e++;
            if (b & (1u << BTN_OCT_DOWN)) e--;
            if ((e || fork_knob) && !fork_away) { fork_sel ^= 1u; fork_dirty = 1; fork_sel_t = now; }   /* any knob, SELECT, OCT: the other road */
            if (now - fork_sel_t < 340u) fork_dirty = 1;   /* (the colours crossfading) */
            fork_knob = 0;
            if ((b & ~((1u << BTN_OCT_UP) | (1u << BTN_OCT_DOWN))) && !fork_away) { fork_away = now ? now : 1u; next_env = fork_opt[fork_sel]; }   /* any other button: taken; the other fades */
            if (fork_away) {
                fork_dirty = 1;
                if (now - fork_away >= 2400u) {     /* gone to black; a moment; on (fork_away kept: it stays black) */
                    flip_next = A_SLEEVE;   /* every track opens on its sleeve, the place chosen */
                    fade_to(run_k == RUN_LEN / 2u ? A_FLIP : flip_next);   /* (half way: first the tape turns over) */
                }
            }
            e = 0; b = 0;
        } else if (cover_on && !fade_ph && run_phase == RP_ALBUM) {   /* the album's cover: PLAY, and the track list */
            if (b & (1u << BTN_OCT_UP)) e++;
            if (b & (1u << BTN_OCT_DOWN)) e--;
            if (cov_saved_t) {                  /* (saved: a moment, then the track list) */
                if (now - cov_saved_t >= 1400u) { cover_on = 0; cov_saved_t = 0; band_on = 1; band_dirty = 1; full_redraw = 1; }
            } else if (cov_rep) {               /* the shelf full: which one goes */
                e += cov_knob; cov_knob = 0;
                if (e) { cov_rsel = (cov_rsel + (shelf.n + 1u) * 4u + (uint32_t)(e > 0 ? 1 : -1)) % (shelf.n + 1u); full_redraw = 1; }
                if (b & (1u << BTN_PLAY)) {
                    cov_rep = 0; full_redraw = 1;
                    if (cov_rsel < shelf.n) { shelf_add(cov_rsel); cov_saved_t = now ? now : 1u; }
                    else { cover_on = 0; band_on = 1; band_dirty = 1; }   /* (not kept: on to the track list) */
                }
                if (b & (1u << BTN_HOME)) { cov_rep = 0; full_redraw = 1; }   /* (back to the cover) */
            } else {
                if (!cov_tip && now - cov_t0 >= 7500u) { cov_tip = 1; full_redraw = 1; }   /* (the title in, a few seconds: then the note) */
                if (b & (1u << BTN_PLAY)) {
                    if (cov_tip == 1u) cov_tip = 2;
                    if (shelf.n < SHELF_N) { shelf_add(SHELF_N); cov_saved_t = now ? now : 1u; }
                    else { cov_rep = 1; cov_rsel = shelf.n - 1u; }   /* (full: choose one to replace - the oldest first) */
                    full_redraw = 1;
                }
            }
            e = 0; b &= ~((1u << BTN_PLAY) | (1u << BTN_HOME) | (1u << BTN_OCT_UP) | (1u << BTN_OCT_DOWN));
        } else if (gmode == G_CARD && !fade_ph && flip_on) {   /* the tape turning over */
            uint32_t el = now - card_t0;
            if (el >= 900u && !flip_clunked) {
                clunk_t = 0; clunk_lp = 0; clunk_on = 1; flip_clunked = 1; flip_t0 = now ? now : 1u;   /* (the record turns over) */
#ifdef DINGHY_HOST
                printf("%6u ms  the cassette turns over\n", (unsigned)now);
#endif
            }
            if (flip_clunked && !flip_side && clunk_t >= 19000u) { flip_side = 1; full_redraw = 1; SHOT("cassette_b", 400u); }   /* (in: side B) */
            if (flip_t0 && now - flip_t0 < 760u) full_redraw = 1;   /* (turning: every frame) */
            if (el >= 3400u || (flip_side && (b & (1u << BTN_PLAY)))) fade_to(flip_next);
            b &= ~(1u << BTN_PLAY);
        } else if (gmode == G_CARD && !fade_ph) {   /* a sleeve or a title page: a moment, or PLAY */
            if ((b & (1u << BTN_PLAY)) || now - card_t0 >= (card_scene == 0xFFFFu ? 4000u : card_scene == JE_SCENE ? 5000u : 2600u))
                fade_to(card_scene != 0xFFFFu ? A_BACK : run_phase == RP_PROLOGUE ? A_ARRIVE : A_ROAD);   /* (the first sleeve: the intro) */
        } else if (band_on) {                   /* reading, choosing */
            uint32_t has_ch = sc_nch && page_now == npage;
            if (e && has_ch) {
                int32_t s = (int32_t)ch_sel + (e > 0 ? 1 : -1);
                if (s < 0) s = 0;
                if (s >= (int32_t)sc_nch) s = (int32_t)sc_nch - 1;
                if ((uint32_t)s != ch_sel) { ch_sel = (uint32_t)s; band_dirty = 1; }
            }
            if ((b & (1u << BTN_PLAY)) && intro_on && intro_show < intro_lines()) { intro_show++; intro_line_t = now; band_dirty = 1; }
            else if (b & (1u << BTN_PLAY)) {
                if (intro_on) { if (page_now == 0u) intro_drive(); else if (!intro_fade_t) intro_fade_t = now; else intro_end(); }
                else if (page_now < npage) { page_now++; band_dirty = 1; }
                else if (run_phase == RP_ALBUM) { band_on = 0; cover_on = 0; run_phase = RP_NONE; fade_to(A_TITLE); }   /* the album's done */
                else if (je_on) je_play(has_ch ? ch_sel : 0xFFu);   /* (the journey's encounter) */
                else scene_done(st_choose(has_ch ? ch_sel : 0xFFu));
            }
            e = 0; b &= ~(1u << BTN_PLAY);      /* (the band took them: closing it doesn't pause, or turn the station) */
        }
        if (gmode == G_DRIVE && !(sg.armed || sg.on)) {   /* the radio */
            if (!band_on) {
                if (b & (1u << BTN_OCT_UP)) e++;
                if (b & (1u << BTN_OCT_DOWN)) e--;
                if (e && tape_drive) { tp_switch(e); dash_dirty = 1; full_redraw = 1; e = 0; }   /* (FOUR TRACK's tape: ALGORITHM, the next tape) */
                if (e && !tape_drive) {         /* the next station found (a story run's dial grows as you go) */
                    int32_t st = (int32_t)station, n = e < 0 ? -e : e, d = e < 0 ? -1 : 1, guard;
                    while (n--) for (guard = 0; guard < (int32_t)NSTATIONS; guard++) {
                        st = (st + d + (int32_t)NSTATIONS) % (int32_t)NSTATIONS;
                        if ((st_mask >> st) & 1u) break;
                    }
                    next = (uint32_t)st;
                }
                if (b & (1u << BTN_PLAY)) { paused ^= 1u; dash_dirty = 1; }   /* PLAY: pause, and go on */
            }
            if (next != station) {
                uint32_t at = (play_mode == MODE_STORY && run_phase == RP_DRIVE && cur_def && cur_def->end_tick)
                            ? eng_tick * 256u / cur_def->end_tick : 0u;   /* how far along this stretch's song */
                grade_from = station + 1u; station = next; grading = 1; grade_t0 = now; dash_dirty = 1;
                play_song(ST_CM(station), play_mode == MODE_STORY ? (echo_on ? PH_ECHO : PH_NONE)
                                          : (nfrag && !((phrase_heard >> station) & 1u)) ? PH_MELODY : PH_NONE);
                if (at) eng_seek_tick = (int32_t)(at * (cur_def->end_tick / 256u) / BAR * BAR);   /* (the new station's song, as far along: the stretch keeps its length) */
                if (cur_phrase) phrase_heard |= 1u << station;
                full_redraw = 1;
            }
        } else if (sg.armed || sg.on) {
            if (b & (1u << BTN_OCT_UP)) { if (sg.oct < 2) sg.oct++; }
            if (b & (1u << BTN_OCT_DOWN)) { if (sg.oct > -2) sg.oct--; }
        }
        if (gmode == G_DRIVE && !band_on && !fade_ph && !paused && !(sg.armed || sg.on)) {   /* the groovebox */
            uint32_t q;
            if (tape_drive) { tp_mutes(b); if (b & (1u << BTN_FX)) { tp_mute ^= 1u << TT_MEL; apply_mutes(); dash_dirty = 1; } }   /* (the tape's: as in FOUR TRACK) */
            else {
                for (q = 0; q < 5u; q++) if (b & (1u << MIX_BTN[q])) { mix_off ^= 1u << q; apply_mutes(); dash_dirty = 1; }
                if (b & (1u << BTN_FX)) { mix_off ^= 1u << PT_LEAD; apply_mutes(); dash_dirty = 1; }
            }   /* FX: the song's lead back in (or out again: the keys over the top) */
            if ((b & (1u << BTN_REC)) && !tape_drive) lp_rec_button();
            keys_free();
        }
        if (gmode == G_DRIVE) lp_poll();
        if (lp_st == LP_ARMED) dash_dirty = 1;  /* (the count-in pulsing) */
        key_glow_on = opt_lights && gmode == G_DRIVE && !band_on && cur_meta;
        if (!(sg.armed || sg.on) && !tape_on) sing_leds(0);   /* (FOUR TRACK keeps its own key lights) */   /* (the keys in key, lit; off when not wanted, or not driving) */
        if (opt_chord && gmode == G_DRIVE && cur_meta) {   /* (a new bar: the chord again) */
            static int32_t cb = -1;
            int32_t bb = bar_at(cur_meta, eng_tick);
            if (bb != cb) { cb = bb; dash_dirty = 1; }
        }
        groove_fx();
        if (zone > 0) eng_rev += eng_rev * zone / 512 + zone / 4;   /* (in the zone: more room around you) */
        scene_sound_tick();
        if (sg.armed || sg.on) sing_poll();
        if (found_st < NSTATIONS && play_mode == MODE_STORY && run_phase == RP_DRIVE && gmode == G_DRIVE && !band_on && !fade_ph && !pop_on
            && !keep_view && now - found_t >= 3000u) { pop_on = POP_FOUND; found_t = now; full_redraw = 1; }
        if (play_mode == MODE_STORY && run_phase == RP_DRIVE && run_k == 0u && gmode == G_DRIVE && !band_on && !fade_ph && !pop_on
            && !tut_off && tut_i < NTIP && !paused && !zone_on && !keep_view && !(sg.armed || sg.on) && now - tut_t >= (tut_i ? 7000u : 4000u)
            && (!cur_def || eng_tick + 2u * BAR < cur_def->end_tick)) { pop_on = POP_TIP; full_redraw = 1; tut_t = now; tut_use = 0; tut_notes = keys_down(); tut_kv[0] = tut_kv[1] = tut_kv[2] = tut_kv[3] = 0; }   /* (not as it ends) */
        if (play_mode == MODE_STORY && run_phase == RP_DRIVE && gmode == G_DRIVE) {   /* how the song is being heard */
            uint32_t tk = eng_tick;
            if (tk >= heard_last && tk - heard_last < BAR) heard_ticks[station % NSTATIONS] += tk - heard_last;   /* (not a jump) */
            heard_last = tk;
            heard_notes[station % NSTATIONS] += key_count - heard_kc;
        }
        heard_kc = key_count;
        if (play_mode == MODE_STORY && run_phase == RP_DRIVE && gmode == G_DRIVE && !band_on && !fade_ph) {
            if (au_done && pop_on) { pop_on = 0; full_redraw = 1; }   /* (the road's end closes a pop-up) */
            if (0 && !mid_done && !pop_on && cur_def && eng_tick > cur_def->end_tick * 2u / 5u) mid_road();   /* (nothing breaks into a song now: music first) */
            if (au_done) {                      /* the song closed: the end of this road */
                au_done = 0;
                if (fin_t0) ;                   /* (driving on already: the song's end keeps saying so) */
                else if (run_k + 1u >= RUN_LEN) fin_t0 = now ? now : 1u;   /* (the last: no stop - on, into the white) */
                else after_road();
            }
            if (fin_t0) {                       /* the view out of the windscreen bleaching to white over 6 s; then its story */
                uint32_t e = now - fin_t0;
                wash = e >= 6000u ? 256 : (int32_t)(e * 256u / 6000u); full_redraw = 1;
                if (e >= 7500u) { fin_t0 = 0; after_road(); }   /* (still white: it fades from white into the card) */
            }
        }
        if (run_phase == RP_ALBUM && au_done && album_n) {   /* the album: the tape, track by track */
            au_done = 0; album_i = (album_i + 1u) % album_n;
            station = album[album_i].station % NSTATIONS; seed_force = album[album_i].seed; play_song(ST_CM(station), PH_NONE);
        }
        if (gmode == G_DRIVE && (b & (1u << BTN_EDIT)) && !fade_ph && !band_on && !pop_on && !keep_view) { pop_on = POP_OPTS; pop_sel = 0; opts_paused = paused; paused = 1; full_redraw = 1; dash_dirty = 1; }   /* EDIT: the options (the drive waits) */
        if (play_mode == MODE_STORY && gmode == G_DRIVE && (b & (1u << BTN_SAVE)) && !fade_ph && !band_on && !pop_on) { keep_view = 1; full_redraw = 1; }   /* SAVE: the keepsakes */
        if (au_done) {                          /* the song ended: the next one (on the road, every other one on your phrase) */
            if (sg.armed || sg.on) sing_end();
            if (music == M_NIGHT) play_song(CM_NIGHT, PH_TAPE);          /* the night piece, the tape: again */
            else if (music == M_TAPE) play_song(3, PH_TAPE);
            else if (music == M_REPRISE) play_song(CM_NIGHT, PH_FIRST);
            else play_song(ST_CM(station), (gmode == G_DRIVE && nfrag && !cur_phrase && (song_no[ST_CM(station) % NCM] & 1u)) ? PH_MELODY : PH_NONE);
        }
        if ((int32_t)(now - next_frame) < 0) { CPU_REST(); continue; }   /* between pictures: rest until the next interrupt (the
                                                 * timer, the audio), then keep the desk and the USB alive */
        next_frame += FRAME_MS;
        if ((int32_t)(now - next_frame) > (int32_t)FRAME_MS) next_frame = now + FRAME_MS;   /* (fell behind: don't chase) */
        {
            uint32_t dt = now - last_t, bright = 256, t = 256;
            last_t = now;
            if (dt > 200u) dt = 200u;
            if (gmode == G_DRIVE && !fade_ph && !paused) {
                drive_tick(dt);
                listen_t += dt;
                if (listen_t >= 30000u) { listen_t = 0; if (ss.listened[ST_TONE[station]] < 999u) ss.listened[ST_TONE[station]]++; }
            }
            if (fade_ph == 1) {                 /* through black, 0.35 s each way */
                int32_t v = 256 - (int32_t)((now - fade_t0) * 256u / 350u);
                if (v <= 0) { v = 0; fade_swap(); fade_ph = 2; fade_t0 = now; }
                bright = (uint32_t)v; full_redraw = 1;
            } else if (fade_ph == 2) {
                uint32_t v = (now - fade_t0) * 256u / 350u;
                if (v >= 256u) { v = 256; fade_ph = 0; }
                bright = v; full_redraw = 1;
            }
            if (wash_ph == 1 && cu_on) wash_t0 = now;   /* (not under a close-up: it waits) */
            if (wash_ph == 1) {                 /* a new stretch of road: bleached out and back, 0.4 s each way */
                wash = (int32_t)((now - wash_t0) * 256u / 400u);
                if (wash >= 256) { wash = 256; load_bg(BG_ENV0 + wash_env); wash_ph = 2; memset(pr_on, 0, sizeof pr_on); wash_t0 = now; land_on_chorus(); }
#if defined(DINGHY_HOST) && defined(SE_SHOTS)
                { static char t[40]; char *q = put_s(t, "road_"); q = put_s(q, ENVS[wash_env].name); q = put_s(q, "_"); put_s(q, ST_NAME[station]); SHOT(t, 6000u); }
#endif
                full_redraw = 1;
            } else if (wash_ph == 2) {
                wash = 256 - (int32_t)((now - wash_t0) * 256u / 400u);
                if (wash <= 0) { wash = 0; wash_ph = 0; }
                full_redraw = 1;
            } else if (!fin_t0 && gmode == G_DRIVE && bg_live) {   /* (the storm: the view lit up by the lightning) */
                int32_t fl = ltn_flash();
                if (fl != wash) { wash = fl; full_redraw = 1; }
            }
            if (grading) {                      /* the colours ease to the new station over 1.2 s */
                int32_t g = (int32_t)((now - grade_t0) * 256u / 1200u);
                if (g >= 256) { g = 256; grading = 0; }
                t = (uint32_t)((g * g * (768 - 2 * g)) >> 16);   /* smoothstep */
                full_redraw = 1;
            }
            {   /* the zone: lots of keys lately and you lock in (in over 2.5 s); stop, and the world comes back (3 s) */
                int32_t z0 = zone;
                zone_act -= zone_act * dt / 5000u;
                if (gmode != G_DRIVE || band_on || fade_ph || paused || intro_on || keep_view) zone_on = 0;
                else if (!zone_on && zone_act >= 2600u) zone_on = 1;
                else if (zone_on && zone_act < 1600u) zone_on = 0;
                if (zone_on && pop_on == POP_TIP) { pop_on = 0; tut_i++; tut_t = now; }   /* (a tip steps aside) */
                if (zone_on) { zone += (int32_t)dt * 256 / 2500; if (zone > 256) zone = 256; }
                else { zone -= (int32_t)dt * 256 / 3000; if (zone < 0) zone = 0; }
                if (zone != z0) { full_redraw = 1; dash_dirty = 1; }
            }
            if (sub_on && band_on && !intro_on && gmode == G_DRIVE && !fade_ph && !pop_on) {   /* subtitles: on by themselves */
                static uint32_t sp = 0xFFFFu, sn, sf;
                uint32_t i, nch = 0;
                if (page_now != sp || ntl != sn || sc_first != sf) { sp = page_now; sn = ntl; sf = sc_first; sub_t0 = now; }
                for (i = 0; i < ntl; i++) if (tl[i].page == page_now && tl[i].col != 1u) nch += tl[i].n;
                if (!(sc_nch && page_now == npage) && now - sub_t0 >= 2200u + nch * 55u) {
                    if (page_now < npage) { page_now++; band_dirty = 1; }
                    else if (je_on) je_play(0xFFu);
                    else scene_done(st_choose(0xFFu));
                }
            }
            if (intro_on) {                     /* the intro: black; at the end the road comes up as the words go */
                uint32_t d = 0;
                if (intro_fade_t) { d = (now - intro_fade_t) * 256u / 3200u; if (d > 256u) d = 256u; full_redraw = 1; }
                scr_dim = d;
            } else scr_dim = flip_on || cover_on || shelf_on ? 0u : 256u;   /* (the cassette card, the album's cover: everything else dark) */
            if (intro_on && band_on && !fade_ph) {     /* ... a line every few seconds, each fading up; then on */
                uint32_t e = now - intro_line_t;
                if (!intro_fade_t) {
                    if (intro_show < intro_lines() && e >= (intro_show ? 2600u : 900u)) { intro_show++; intro_line_t = now; e = 0; }
                    if (e < 900u) band_dirty = 1;
                    if (intro_show >= intro_lines() && e >= (page_now ? 3000u : 3500u)) { if (page_now == 0u) intro_drive(); else intro_fade_t = now; }
                } else if (now - intro_fade_t >= 3400u) intro_end();
            }
            if (full_redraw) set_palette(grading ? grade_from : station + 1u, station + 1u, (int32_t)t, (int32_t)bright);
        }
        if (gmode == G_DRIVE && (env_cur == ENV_RAIN || env_cur == ENV_STORM) && bg_live) { if (amb == AMB_NONE) amb = AMB_RAIN; }   /* the rain's sound, on its road */
        else if (amb == AMB_RAIN) amb = AMB_NONE;
        if (gmode == G_FORK && fade_ph == 1u) { fork_dirty = 1; full_redraw = 1; }
        if ((cover_on || (shelf_on && shelf_cov)) && fm1_ms - cover_t0 < 4100u && fm1_ms - cover_t0 >= 1400u) full_redraw = 1;
        if ((cover_on || (shelf_on && shelf_cov)) && cv_lbl_t && fm1_ms - cv_lbl_t >= 1600u) { cv_lbl_t = 0; full_redraw = 1; }   /* (a knob's label gone) */   /* (the cover's title fading in) */   /* (fading out of it: every frame, both halves) */
        if (gmode == G_FORK) { fork_draw(); continue; }   /* the fork: its own screen */
        hud_compose();
        if (sfx_gain >= 0) au_gain = sfx_gain;  /* (the scene's level over the car's) */
#if defined(DINGHY_HOST) && defined(SE_SHOTS)
        if (gmode == G_DRIVE && !band_on && drive_ms > 7000u && drive_ms < 7200u) {
            static char t[40]; char *q = put_s(t, "road_"); q = put_s(q, ENVS[env_cur].name); q = put_s(q, "_"); put_s(q, ST_NAME[station]); SHOT(t, 0u);
        }
        if (sg.on) SHOT("singalong", 2500u);
        {
            static const char *const LMN[9] = {"", "lm_sphere", "lm_stairs", "lm_door", "lm_arch", "lm_obelisk", "lm_billboard_sky", "lm_billboard_moon", "lm_moon"};
            uint32_t k;
            for (k = 0; k < 2u; k++) if (gmode == G_DRIVE && !band_on && lm_on[k] && lm_z[k] < 3 * SPQ8 + SPQ8 / 2) SHOT(LMN[lm_kind[k]], 0u);
            {   static const char *const PRN[NRS] = {"rs_tree", "rs_cottage", "rs_windmill", "rs_cow", "rs_horse", "rs_deer", "rs_ring", "rs_blocks", "rs_needle",
                                                     "rs_mast", "rs_wtower", "rs_silo", "rs_dish", "rs_stones", "rs_sign", "rs_chair",
                                                     "rs_mailbox", "rs_bales", "rs_chapel", "rs_deadtree", "rs_lighthouse", "rs_cube", "rs_cassette", "rs_bed",
                                                     "rs_floorlamp", "rs_tv"};
                for (k = 0; k < NPROP; k++) if (gmode == G_DRIVE && !band_on && pr_on[k] && pr_z[k] < 3 * SPQ8 && pr_z[k] > 2 * SPQ8) SHOT(PRN[pr_kind[k]], 0u); }
            if (gmode == G_DRIVE && !band_on && moon_on && moon_rise > 80u) { static char t[32]; char *q = put_s(t, "lm_moon_"); put_s(q, ENVS[env_cur].name); SHOT(t, 0u); }
        }
        if (vfd_kind == 5u) SHOT(knob_k == 1u ? "dash_filter" : knob_k == 0u ? "dash_throttle" : "dash_echo", 200u);
        if (lp_st == LP_REC) SHOT("dash_rec", 1500u);
        if (lp_st == LP_LOOP) SHOT("dash_loop", 1500u);
        if (booth_st == 1 && !pull && booth_z < 4 * SPQ8 && booth_z > STOP_Z) SHOT("road_payphone_ahead", 0u);
        if (gmode == G_TITLE && !fade_ph && now > 600u) SHOT("title", 0u);
        if (gmode == G_SCENE && !band_on) SHOT("place", 0u);
#endif
#if defined(DINGHY_HOST) && defined(SE_COUNT)
        { unsigned long long t0 = se_now(); uint32_t px = draw_frame(); sent_sum += px;
          if (gmode == G_DRIVE && !band_on && !fade_ph) { se_px += px; se_fr++; se_ns += se_now() - t0; } }
#else
        sent_sum += draw_frame();
#endif
#if defined(DINGHY_HOST) && defined(SE_SHOTS)
        shot_poll();
#endif
        frames++;
        if (now - fps_t >= 500u) {              /* readings twice a second */
            fps = frames * 1000u / (now - fps_t);
            sent_pct = sent_sum / frames * 100u / (240u * 240u);
            frames = 0; sent_sum = 0; fps_t = now;
        }
    }
}
