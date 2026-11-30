/* Song engine: integer-only, written to the FM-1's rules (no float, no 64-bit division, Q15 audio, 256-frame
 * blocks at 44.1 kHz). Voices: subtractive (polyBLEP saw/square, tri, sine, 2x-oversampled SVF), 2-pair FM,
 * drawbar organ, Karplus-Strong plucked string, synthesized drum kits. Per track: drive/cab insert, CC74 filter,
 * volume, pan, sends. Shared: chorus, ping-pong delay, Freeverb-style reverb, sidechain pump, tape wow/flutter,
 * bit crush, low-pass, crackle/hiss, limiter, saturation. */
#include <stdint.h>
#ifndef ENG_FIRMWARE
#include <string.h>
#endif
#include "tables.h"
#include "engine.h"
#include "presets.h"

#ifndef ENG_POOL
#define ENG_POOL                                 /* firmware: __attribute__((section(".pool"))) */
#endif
/* The engine runs at ENG_FS: the FM-1's own 44.1 kHz, the whole of the sound to the top (it ran at half, 22.05 kHz,
 * the game doubling each sample on the way out: half the work, nothing above ~10 kHz). The tables
 * (tools/music/gen_tables.py) are made at the same rate. Songs keep their timing in 44.1 kHz samples; at 22.05 the
 * engine scales it (e_spt, e_spb). */
#ifndef ENG_FS
#define ENG_FS 44100
#endif
#if ENG_FS == 22050
#define INC_HZ 194783u                           /* phase per sample for 1 Hz (2^32 / ENG_FS) */
#define INC_DHZ 19478u                           /* ... for 0.1 Hz */
#define INC_16HZ 12174u                          /* ... for 1/16 Hz */
#define SMP(x) ((x) / 2)                         /* a length in 44.1 kHz samples, at this rate */
#define RV_SH 0                                  /* the reverb works every sample (22.05 kHz: it was every 2nd, 11.025 kHz - dull, grainy tails) */
#define RV_X 2                                   /* (its lengths, made at 11.025 kHz, times this) */
#else
#define INC_HZ 97392u
#define INC_DHZ 9739u
#define INC_16HZ 6087u
#define SMP(x) (x)
#define RV_SH 1                                  /* the reverb every 2nd sample, 22.05 kHz, as it was at the half rate (every sample
                                                 * would double its cost for tails no one hears the difference in) */
#define RV_X 2
#endif
#define NV 24                                    /* voices (24 string buffers fit the FM-1's pool) */
#define NVA 10                                   /* ... of which at most this many sound at once (the rest: the oldest gives way) */
#define NTRK 8
#define KSN 2048
#define BLK 256
#define ONE30 (1 << 30)

eng_stats_t eng_stats;

static inline int32_t mul15(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 15); }
static inline int32_t mul30(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 30); }
static inline int32_t mul15s(int32_t a, int32_t b) { return (a * b) >> 15; }   /* small operands only */
static inline int32_t clamp16(int32_t x) { return x > 32767 ? 32767 : x < -32767 ? -32767 : x; }
static inline void onepole(int32_t *y, int32_t x, int32_t a) { *y += (int32_t)(((int64_t)(x - *y) * a) >> 15); }
static inline uint32_t xrand(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static inline int32_t noise(uint32_t *s) { return (int32_t)(xrand(s) >> 16) - 32768; }
static inline int32_t sine(uint32_t ph) { return SINE[ph >> 20]; }

static int32_t softclip(int32_t x)              /* tanh, input Q15 with range +-4.0 */
{
    int32_t i = (x >> 8) + 512, f = x & 255;
    if (i < 0) return -32767;
    if (i >= 1024) return 32767;
    return TANH[i] + (((TANH[i + 1] - TANH[i]) * f) >> 8);
}

/* The groovebox controls (the game's, never reset by a new song) */
volatile int32_t eng_rate = 65536;              /* how fast the song goes (Q16): it follows the car; 0 = stopped */
volatile int32_t eng_pitch;                     /* every note bent by this (1/256 semitone): the tape stopping */
volatile int32_t eng_wow;                       /* tape wobble on top of the style's (FOUR TRACK's KNOB4) */
volatile int32_t eng_drift;                     /* each note started up to this far off true (1/256 semitone): imperfect tuning */
static uint32_t drift_x = 0x2545F491u;
volatile int32_t eng_filter;                    /* DJ filter: -127 low-pass closed .. 0 open .. 127 high-pass */
volatile int32_t eng_rev = 256, eng_dly = 256, eng_cho = 256;   /* reverb, delay, chorus levels (Q8, 256 = the style's) */
volatile int32_t eng_rev_floor;                 /* a little reverb even for styles that have none (a big space) */
volatile int32_t eng_drive;                     /* more saturation, 0..127 */
volatile uint32_t eng_trk_off;                  /* tracks whose song notes are silenced (bits) */
volatile int32_t eng_seek_tick = -1;            /* jump the song to this tick at the next block */
volatile int32_t eng_loop;
volatile int32_t eng_keys_trk = -1;            /* the player's track: its sounding notes are never taken for the song's */                       /* the song goes round: at its end, back to its start (the mixtape) */
static const song_def_t *volatile swap_def;     /* a new version of the song playing: taken up at the next block */
static volatile uint32_t swap_rel;              /* ... and the tracks whose sounding notes it lets go */

static uint32_t pinc(int32_t p)                 /* pitch in 1/256 semitone -> phase increment */
{
    p += eng_pitch;
    if (p < 0) p = 0;
    if (p > 127 * 256) p = 127 * 256;
    uint32_t i = (uint32_t)p >> 4, f = (uint32_t)p & 15;
    return PITCH_INC[i] + (((PITCH_INC[i + 1] - PITCH_INC[i]) * f) >> 4);
}

static int32_t kslen(int32_t p)                 /* pitch in 1/256 st -> string length, Q16 samples */
{
    if (p < 16 * 256) p = 16 * 256;
    if (p > 127 * 256) p = 127 * 256;
    uint32_t i = (uint32_t)p >> 4, f = (uint32_t)p & 15;
    return (int32_t)KS_LEN[i] - (int32_t)((((KS_LEN[i] - KS_LEN[i + 1])) * f) >> 4);
}

static int32_t saw_blep(uint32_t ph, uint32_t inc)
{
    int32_t s = (int32_t)(ph >> 16) - 32768;
    uint32_t d = inc >> 15;
    if (!d) return s;
    if (ph < inc) {
        int32_t x = (int32_t)(ph / d);
        s -= 2 * x - ((x * x) >> 15) - 32768;
    } else if (ph > 0xFFFFFFFFu - inc) {
        int32_t x = -(int32_t)((0u - ph) / d);
        s -= ((x * x) >> 15) + 2 * x + 32768;
    }
    return s;
}

/* ------------------------------------------------------------------------------------------- voices */
enum { D_KICK, D_SNARE, D_CLAP, D_HATC, D_HATO, D_HATP, D_CRASH, D_RIDE, D_TOM, D_RIM, D_SHAKE };

typedef struct {
    uint8_t on, rel, trk, note, vel, dtype;
    const preset_t *p;
    uint32_t age, t;
    int32_t pitch, ptarget, penv;               /* 1/256 st */
    uint32_t ph[4], inc[4], lfo, lfo2;
    int32_t env, att, envt, denv; uint8_t st;   /* Q30; envt: where the envelope is heading, denv: its step */
    int32_t fmI, fmI2, lvl2; uint8_t blep;                    /* FM: indices and level, worked out every 16 samples */
    int32_t fenv, lp, bp, fco, q;
    int32_t idx, idx2, pcl, ccl;                /* Q30 */
    /* string */
    int16_t *buf; uint32_t wp; int32_t len, prev, lvl, dmp, stf, pk;
    /* drum */
    int32_t e1, e2, e3, f1, f2, f3, f4; uint32_t dp1, dp2, rnd;
} voice_t;

typedef struct {
    const preset_t *p;
    int32_t vol, pl, pr, srev, scho, sdly, bend;
    uint8_t cut, cc7, cc10;
    uint8_t hcut, tdrv, wob;                    /* a track's own high-pass, drive and tape wobble (CC 75, 76, 77: FOUR TRACK's knobs) */
    int32_t bend0; uint32_t wl;                 /* (the bend as played, and the wobble's LFO: bend = bend0 + the wobble) */
    uint32_t tl;                                /* amp tremolo LFO */
    int32_t s[12];                              /* insert filter states */
    int32_t buf[BLK];
} track_t;

static voice_t V[NV];
static int16_t KSBUF[NV][KSN] ENG_POOL;
static track_t TR[NTRK];
static uint32_t vage;
static const song_def_t *S;
static const style_t *ST;
static uint32_t s_pos, s_ev, s_end, s_done;
static uint32_t e_spt, e_spb;                   /* the song's samples a tick (Q16) and a beat, at ENG_FS */

/* The game's hooks: a muted track (the sing-along), a second stream of events that replaces one track's notes (a
 * song built on the player's phrase), notes played live from the keys, and where the song is, in ticks. */
volatile int32_t eng_mute_trk = -1;             /* the song's notes on this track are not started */
static int32_t mute_was = -1;
static const ev_t *ovl_ev;
static uint32_t ovl_n, ovl_i;
static uint32_t ovl_mask;                       /* the tracks whose song notes the second stream replaces */
#define LIVE_N 32u
static volatile uint8_t live_q[LIVE_N][3];      /* track, note, velocity (0 = off): main loop writes, audio reads */
static volatile uint32_t live_w, live_r;
volatile uint32_t eng_tick;                     /* the song position in ticks at the start of the last block */
static uint32_t tps_q24, tick_acc;              /* ticks per sample (Q24), and the fraction carried */
static uint32_t s_frac, trk_off_was;            /* song position's fraction (Q16); the tracks silenced last block */
static int32_t dj[4];                           /* DJ filter state */
static int32_t pump_env, pump_k, pump_hit;

static int32_t vel_gain(int v) { return v * v * 2; }    /* Q15, ~quadratic */

static void env_ctrl(voice_t *v)                /* every 16 samples: where the envelope will be 16 samples on */
{
    const preset_t *p = v->p;
    int32_t e = v->envt;
    switch (v->st) {
    case 0:
        e += v->att * 16;
        if (e >= ONE30) { e = ONE30; v->st = 1; }
        break;
    case 1: {
        int32_t s = (int32_t)p->s << 22;
        e = s + mul30(e - s, T_DECAY16[p->d]);
        if (!p->s && e < (ONE30 >> 13)) v->on = 0;
        break;
    }
    default:
        e = mul30(e, T_DECAY16[p->r]);
        if (e < (ONE30 >> 13)) v->on = 0;
    }
    v->env = v->envt;                           /* (snap to where the last ramp was heading) */
    v->denv = (e - v->envt) / 16;
    v->envt = e;
}

static int32_t vib(voice_t *v)                  /* vibrato in 1/256 st, called every 16 samples */
{
    const preset_t *p = v->p;
    if (!p->vdepth) return 0;
    uint32_t dl = T_SAMPLES[p->vdelay], amt = v->t >= dl ? 256 : v->t * 256 / dl;
    v->lfo += (uint32_t)p->vrate * INC_DHZ * 16u;
    return (int32_t)((sine(v->lfo) * (int32_t)p->vdepth * 16 >> 15) * (int32_t)amt >> 8);
}

/* subtractive */
static void sub_ctrl(voice_t *v)
{
    const preset_t *p = v->p;
    if (p->glide) v->pitch += mul15(v->ptarget - v->pitch, 32768 - (T_DECAY16[p->glide] >> 15));
    if (v->penv) v->penv = mul30(v->penv, T_DECAY16[p->pd]);
    v->fenv = mul30(v->fenv, T_DECAY16[p->fd]);
    env_ctrl(v);
    int32_t pt = v->pitch + v->penv + TR[v->trk].bend + vib(v);
    int n = p->nosc ? p->nosc : 1, i;
    for (i = 0; i < n; i++) {
        int32_t off = n == 1 ? 0 : (2 * i - (n - 1)) * (int32_t)p->detune * 8;
        v->inc[i] = pinc(pt + off);
    }
    if (p->cut < 127) {
        int32_t c = p->cut * 4 + (((int32_t)v->note - 60) * p->ktrk >> 6) + (int32_t)(((int64_t)p->fenv * 4 * v->fenv) >> 30)
                  + p->velcut * v->vel * 4 / 127;
        if (c < 0) c = 0;
        if (c > 511) c = 511;
        v->fco = SVF_F1[c];
        v->q = 36000 - p->res * 120;
        if (v->q < 6000) v->q = 6000;
        v->blep = c > 4 * 99;                   /* cutoff above ~2.5 kHz: keep the anti-aliasing */
    } else {
        v->blep = 1;
    }
}

static void render_sub(voice_t *v, int32_t *out, uint32_t n)
{
    const preset_t *p = v->p;
    int no = p->nosc ? p->nosc : 1;
    static const int32_t NORM[4] = {0, 32768, 21000, 16000};
    int32_t lvl = (int32_t)(((int64_t)vel_gain(v->vel) * p->level) >> 8);
    uint32_t k;
    for (k = 0; k < n && v->on; k++) {
        if (!(v->t & 15)) { sub_ctrl(v); if (!v->on) break; }
        int32_t s = 0, i;
        for (i = 0; i < no; i++) {
            uint32_t ph = v->ph[i], inc = v->inc[i];
            switch (p->wave) {
            case W_SAW: s += v->blep ? saw_blep(ph, inc) : (int32_t)(ph >> 16) - 32768; break;
            case W_SQR: s += v->blep ? (saw_blep(ph, inc) - saw_blep(ph + 0x80000000u, inc)) >> 1 : (ph >> 31 ? -32767 : 32767) >> 1; break;
            case W_TRI: { int32_t a = (int32_t)(ph >> 16) - 32768; s += (a < 0 ? -a : a) * 2 - 32768; break; }
            default: s += sine(ph);
            }
            v->ph[i] = ph + inc;
        }
        s = mul15(s, NORM[no]);
        if (p->sub) { v->ph[3] += v->inc[0] >> 1; s += sine(v->ph[3]) * p->sub >> 8; }
        if (p->cut < 127) {                     /* Chamberlin state-variable low-pass, stepped at 44.1 kHz (twice a sample here) */
            int32_t st;
            for (st = 0; st < 44100 / ENG_FS; st++) {
                v->lp += mul15(v->fco, v->bp);
                int32_t hp = s - v->lp - mul15(v->q, v->bp);
                v->bp += mul15(v->fco, hp);
            }
            s = v->lp;
        }
        v->env += v->denv;
        out[k] += mul30(s, (v->env >> 15) * lvl);
        v->t++;
    }
    eng_stats.voice_samples[0] += k;
}

/* FM: carrier phase-modulated by two modulators (body, tine) */
static void render_fm(voice_t *v, int32_t *out, uint32_t n)
{
    const preset_t *p = v->p;
    int32_t lvl = (int32_t)(((int64_t)vel_gain(v->vel) * p->level) >> 8), vi = 64 + v->vel;
    uint32_t k;
    for (k = 0; k < n && v->on; k++) {
        if (!(v->t & 15)) {                     /* every 16 samples: pitch, indices, tremolo, envelope */
            v->inc[0] = pinc(v->pitch + TR[v->trk].bend + vib(v));
            v->inc[1] = (uint32_t)(((uint64_t)v->inc[0] * p->ratio) >> 4);
            v->inc[2] = (uint32_t)(((uint64_t)v->inc[0] * p->ratio2) >> 4);
            v->lfo2 += (uint32_t)p->trem_rate * INC_DHZ * 16u;
            v->idx = mul30(v->idx, T_DECAY16[p->idx_d]);
            v->fmI = ((p->idx_end * 64 + (int32_t)(((int64_t)(p->idx - p->idx_end) * 64 * v->idx) >> 30)) * vi / 191) * 1304 >> 6;
            if (p->mix2) {
                v->idx2 = mul30(v->idx2, T_DECAY16[p->idx2_d]);
                v->fmI2 = ((int32_t)(((int64_t)p->idx2 * 64 * v->idx2) >> 30) * vi / 191) * 1304 >> 6;
            }
            if (v->note > 84) {                 /* key scaling: above C6 the brightness eases off (5 % a semitone, to a quarter) - top notes
                                                 * mellower, as real mallets and pianos are, not harsher */
                int32_t ks = 256 - ((int32_t)v->note - 84) * 13;
                if (ks < 64) ks = 64;
                v->fmI = v->fmI * ks >> 8; v->fmI2 = v->fmI2 * ks >> 8;
            }
            {   /* (no overtones past the top: the brightness held where the highest that matter would fold back, as they did on
                 * the high bells - Carson's rule, half as much again. An index of 1 radian is fmI 20860.) */
                uint32_t room = 0x80000000u - (v->inc[0] < 0x80000000u ? v->inc[0] : 0x7FFFFFFFu);
                int32_t r8 = (int32_t)((room >> 8) / ((v->inc[1] >> 16) + 1u)), cap = (r8 - 256) * 3 / 2;
                if (cap < 64) cap = 64;
                cap = cap * 81;
                if (v->fmI > cap) v->fmI = cap;
                if (p->mix2) {
                    r8 = (int32_t)((room >> 8) / ((v->inc[2] >> 16) + 1u)); cap = (r8 - 256) * 3 / 2;
                    if (cap < 64) cap = 64;
                    cap = cap * 81;
                    if (v->fmI2 > cap) v->fmI2 = cap;
                }
            }
            v->lvl2 = lvl * 3 / 4;
            if (p->trem_depth) v->lvl2 = mul15(v->lvl2, 32768 - ((int32_t)p->trem_depth * (sine(v->lfo2) + 32768) >> 9));
            env_ctrl(v);
            if (!v->on) break;
        }
        int32_t m = sine(v->ph[1]);
        int32_t c = sine(v->ph[0] + (uint32_t)(m * v->fmI));
        if (p->mix2) {
            int32_t m2 = sine(v->ph[2]);
            c += sine(v->ph[0] + (uint32_t)(m2 * v->fmI2)) * p->mix2 >> 8;
            v->ph[2] += v->inc[2];
        }
        v->ph[0] += v->inc[0]; v->ph[1] += v->inc[1];
        v->env += v->denv;
        out[k] += mul30(c, (v->env >> 15) * v->lvl2);
        v->t++;
    }
    eng_stats.voice_samples[1] += k;
}

static void render_organ(voice_t *v, int32_t *out, uint32_t n)
{
    const preset_t *p = v->p;
    int32_t lvl = (int32_t)(((int64_t)vel_gain(v->vel) * p->level) >> 8);
    uint32_t k;
    for (k = 0; k < n && v->on; k++) {
        if (!(v->t & 15)) {
            uint32_t inc = pinc(v->pitch + TR[v->trk].bend);
            v->inc[0] = inc >> 1; v->inc[1] = inc; v->inc[2] = inc << 1; v->inc[3] = inc * 3;
            env_ctrl(v);
            if (!v->on) break;
        }
        int32_t s = 0, i;
        for (i = 0; i < 4; i++) { s += sine(v->ph[i]) * p->db[i] >> 8; v->ph[i] += v->inc[i]; }
        s = s * 2 / 5;
        if (p->click && v->ccl > (ONE30 >> 12)) { v->ccl = mul30(v->ccl, T_DECAY[20]); s += mul30(noise(&v->rnd), v->ccl) * p->click >> 9; }
        v->env += v->denv;
        out[k] += mul30(s, (v->env >> 15) * lvl);
        v->t++;
    }
    eng_stats.voice_samples[2] += k;
}

/* Karplus-Strong string */
static void pluck_excite(voice_t *v)
{
    const preset_t *p = v->p;
    int16_t *b = v->buf;
    int32_t N = v->len >> 16, i, y = 0, amp = 300 + v->vel * 190, sum = 0;
    int32_t br = p->bright + (v->vel - 64);
    if (br < 4) br = 4;
    if (br > 254) br = 254;
    int32_t a = ONEPOLE[br >> 1];
    memset(b, 0, sizeof(int16_t) * KSN);
    for (i = 0; i < N; i++) { onepole(&y, noise(&v->rnd), a); b[i] = (int16_t)clamp16(y); }
    int32_t P = N * p->pick >> 8;
    if (P > 0) for (i = N - 1; i >= P; i--) b[i] = (int16_t)clamp16(b[i] - b[i - P]);
    if (p->shape && N > 2) {
        int32_t mx = 1, pp = P > 0 && P < N ? P : N / 2, tri;
        for (i = 0; i < N; i++) { int32_t q = b[i] < 0 ? -b[i] : b[i]; if (q > mx) mx = q; }
        for (i = 0; i < N; i++) {
            tri = i < pp ? i * 16000 / pp : (N - i) * 16000 / (N - pp);
            b[i] = (int16_t)clamp16((b[i] * 16000 / mx * (255 - p->shape) + tri * p->shape) >> 8);
        }
        y = 0;
        for (i = 0; i < N; i++) { onepole(&y, b[i], a | 4096); b[i] = (int16_t)y; }
    }
    for (i = 0; i < N; i++) sum += b[i];
    sum /= (N ? N : 1);
    {
        int32_t mx = 1, sc;
        for (i = 0; i < N; i++) { int32_t q = b[i] - sum; if (q < 0) q = -q; if (q > mx) mx = q; }
        sc = (int32_t)((uint32_t)amp * 32768u / (uint32_t)mx);
        for (i = 0; i < N; i++) b[i] = (int16_t)clamp16(mul15(b[i] - sum, sc));
    }
    v->wp = (uint32_t)N;
    v->prev = 0;
    v->lvl = 32767;
    v->dmp = 32768 - (255 - p->damp) * 4;
    v->stf = p->stiff * 128;
}

static void render_pluck(voice_t *v, int32_t *out, uint32_t n)
{
    const preset_t *p = v->p;
    int16_t *b = v->buf;
    int32_t lvl = p->level * 128;
    uint32_t k;
    for (k = 0; k < n && v->on; k++) {
        if (!(v->t & 15)) { v->len = kslen(v->pitch + TR[v->trk].bend + vib(v)) - v->stf * 2; v->pk = (int32_t)(((int64_t)v->len * p->pickup) >> 8); }
        int32_t rp = ((int32_t)v->wp << 16) - v->len;
        uint32_t i = (uint32_t)(rp >> 16) & (KSN - 1);
        int32_t fr = rp & 0xFFFF;
        int32_t y = b[i] + (((b[(i + 1) & (KSN - 1)] - b[i]) * fr) >> 16);
        int32_t nw = y + (((v->prev - y) * v->stf) >> 15);
        b[v->wp] = (int16_t)clamp16(mul15(nw, v->dmp));
        v->prev = y;
        v->wp = (v->wp + 1) & (KSN - 1);
        int32_t a = y < 0 ? -y : y;
        if (a > v->lvl) v->lvl = a; else v->lvl -= (v->lvl >> 10) + 1;
        if (v->t > SMP(4000u) && v->lvl < 24) v->on = 0;
        if (p->pickup) {                             /* magnetic pickup: the string seen from a second point */
            int32_t r2 = rp + v->pk;
            uint32_t i2 = (uint32_t)(r2 >> 16) & (KSN - 1);
            int32_t f2 = r2 & 0xFFFF;
            y = (y - (b[i2] + (((b[(i2 + 1) & (KSN - 1)] - b[i2]) * f2) >> 16))) * 3 / 4;
        }
        out[k] += mul15(y, lvl);
        v->t++;
    }
    eng_stats.voice_samples[3] += k;
}

/* drums */
static const uint16_t TOM_HZ[] = {82, 98, 110, 130, 147, 175};
static void drum_start(voice_t *v)
{
    const kit_t *K = &KITS[v->p->kit];
    switch (v->note) {
    case 35: case 36: v->dtype = D_KICK; break;
    case 38: case 40: v->dtype = D_SNARE; break;
    case 39: v->dtype = D_CLAP; break;
    case 42: v->dtype = D_HATC; break;
    case 44: v->dtype = D_HATP; break;
    case 46: v->dtype = D_HATO; break;
    case 49: case 57: case 52: case 55: v->dtype = D_CRASH; break;
    case 51: case 59: case 53: v->dtype = D_RIDE; break;
    case 41: case 43: case 45: case 47: case 48: case 50: v->dtype = D_TOM; break;
    case 37: v->dtype = D_RIM; break;
    default: v->dtype = D_SHAKE;
    }
    v->e1 = ONE30; v->e2 = ONE30; v->e3 = ONE30;
    v->f1 = v->f2 = v->f3 = v->f4 = 0;
    v->dp1 = v->dp2 = 0;
    if (v->dtype == D_TOM) {
        static const uint8_t TN[] = {41, 43, 45, 47, 48, 50};
        int i; for (i = 0; i < 6; i++) if (TN[i] == v->note) v->f4 = TOM_HZ[i];
    }
    (void)K;
}

static void render_drum(voice_t *v, int32_t *out, uint32_t n)
{
    const kit_t *K = &KITS[v->p->kit];
    int32_t lvl = (int32_t)(((int64_t)vel_gain(v->vel) * v->p->level) >> 8);
    uint32_t k;
    for (k = 0; k < n && v->on; k++) {
        int32_t s = 0;
        uint32_t t = v->t;
        switch (v->dtype) {
        case D_KICK: {
            /* (deeper and softer than the kits were written: half the pitch sweep, a little lower, a longer bloom, a sixth of
             * the click, a third of the drive, a little quieter - a pulse more than a tick) */
            int32_t f1 = K->k_f1 > 42 ? K->k_f1 - 6 : K->k_f1, f0 = f1 + (K->k_f0 - K->k_f1) / 2;
            v->e2 = mul30(v->e2, T_DECAY[K->k_pd]);
            v->e1 = mul30(v->e1, T_DECAY[K->k_ad + 5 < 127 ? K->k_ad + 5 : 127]);
            int32_t f16 = f1 * 16 + (int32_t)(((int64_t)(f0 - f1) * 16 * v->e2) >> 30);
            v->dp1 += (uint32_t)f16 * INC_16HZ;
            s = mul30(sine(v->dp1), v->e1);
            v->e3 = mul30(v->e3, T_DECAY[16]);
            s += mul30(noise(&v->rnd), v->e3) * K->k_click / 6 >> 8;
            if (K->k_drive) s = softclip(s * (48 + K->k_drive / 4) / 48);
            s = s * (K->k_lvl * 13 / 16) >> 8;
            if (v->e1 < (ONE30 >> 12)) v->on = 0;
            break;
        }
        case D_SNARE: {
            v->e1 = mul30(v->e1, T_DECAY[K->s_td]);
            int32_t nz = noise(&v->rnd), hp;
            onepole(&v->f1, nz, ONEPOLE[K->s_lo]); hp = nz - v->f1;
            onepole(&v->f2, hp, ONEPOLE[K->s_hi]);
            if (K->s_gate) {
                if (t > T_SAMPLES[K->s_gate]) v->e2 = mul30(v->e2, T_DECAY[30]);
                else v->e2 = mul30(v->e2, T_DECAY[K->s_nd + 20]);
            } else v->e2 = mul30(v->e2, T_DECAY[K->s_nd]);
            int32_t ne = v->e2;
            if (K->brush && t < SMP(660u)) ne = mul30(ne, (int32_t)t * (ONE30 / SMP(660)));
            v->dp1 += (uint32_t)K->s_tone * INC_HZ;
            v->dp2 += (uint32_t)K->s_tone * INC_HZ * 3u / 2u;
            int32_t tone = K->brush ? 0 : mul30(sine(v->dp1) + sine(v->dp2) / 2, v->e1);
            s = tone * (256 - K->s_noise) / 256 + mul30(v->f2, ne) * K->s_noise / 128;
            s = s * K->s_lvl >> 8;
            if (v->e2 < (ONE30 >> 12) && v->e1 < (ONE30 >> 12)) v->on = 0;
            break;
        }
        case D_CLAP: {
            int32_t nz = noise(&v->rnd), hp, e;
            onepole(&v->f1, nz, ONEPOLE[78]); hp = nz - v->f1;
            onepole(&v->f2, hp, ONEPOLE[100]);
            if (t < SMP(1000u)) e = (int32_t)((SMP(330) - (t % SMP(330u))) * (ONE30 / SMP(330)));
            else { v->e1 = mul30(v->e1, T_DECAY[K->c_d]); e = v->e1; }
            s = mul30(v->f2, e) * 2 * K->c_lvl >> 8;
            if (t > SMP(1000u) && v->e1 < (ONE30 >> 12)) v->on = 0;
            break;
        }
        case D_HATC: case D_HATO: case D_HATP: case D_CRASH: case D_RIDE: case D_SHAKE: {
            uint8_t dc = v->dtype == D_HATC ? K->h_cd : v->dtype == D_HATO ? K->h_od : v->dtype == D_HATP ? 30
                       : v->dtype == D_CRASH ? K->cr_d : v->dtype == D_RIDE ? K->cr_d - 6 : 44;
            int32_t nz = noise(&v->rnd), hp;
            uint8_t hc = v->dtype == D_CRASH || v->dtype == D_RIDE ? K->h_hp - 8 : K->h_hp;
            onepole(&v->f1, nz, ONEPOLE[hc]); hp = nz - v->f1;
            onepole(&v->f2, hp, ONEPOLE[hc]); hp = hp - v->f2;
            v->e1 = mul30(v->e1, T_DECAY[dc]);
            int32_t e = v->e1;
            if (v->dtype == D_SHAKE && t < SMP(260u)) e = mul30(e, (int32_t)t * (ONE30 / SMP(260)));
            if (v->dtype == D_RIDE) {           /* the ride's bell: two clashing partials, a quick ping - it was one steady 3.4 kHz sine
                                                 * ringing as long as the cymbal: a smoke alarm on every eighth note (TIDELINE's choruses) */
                v->dp1 += 3400u * INC_HZ; v->dp2 += 5137u * INC_HZ;
                v->e2 = mul30(v->e2, T_DECAY[55]);   /* (~0.12 s) */
                hp = hp / 2 + mul30((sine(v->dp1) + sine(v->dp2)) / 14, v->e2);
            }
            uint8_t L = v->dtype == D_CRASH || v->dtype == D_RIDE ? K->cr_lvl : v->dtype == D_SHAKE ? 70 : K->h_lvl;
            s = mul30(hp, e) * L >> 7;
            if (v->e1 < (ONE30 >> 12)) v->on = 0;
            break;
        }
        case D_TOM: {
            v->e2 = mul30(v->e2, T_DECAY[K->t_sweep ? 58 : 46]);
            v->e1 = mul30(v->e1, T_DECAY[K->t_d]);
            int32_t f16 = v->f4 * 16 + (int32_t)(((int64_t)v->f4 * (K->t_sweep ? K->t_sweep : 8) * v->e2) >> 30);
            v->dp1 += (uint32_t)f16 * INC_16HZ;
            v->e3 = mul30(v->e3, T_DECAY[20]);
            s = mul30(sine(v->dp1), v->e1) + mul30(noise(&v->rnd), v->e3) / 4;
            s = s * K->t_lvl >> 8;
            if (v->e1 < (ONE30 >> 12)) v->on = 0;
            break;
        }
        default: {                                  /* rim */
            v->e1 = mul30(v->e1, T_DECAY[24]);
            v->dp1 += 1700u * INC_HZ;
            s = mul30(sine(v->dp1) + noise(&v->rnd) / 3, v->e1);
            if (v->e1 < (ONE30 >> 12)) v->on = 0;
        }
        }
        out[k] += mul15(s, lvl);
        v->t++;
    }
    eng_stats.voice_samples[4] += k;
}

static void render_voice(voice_t *v, int32_t *out, uint32_t n)
{
    switch (v->p->kind) {
    case K_SUB: render_sub(v, out, n); break;
    case K_FM: render_fm(v, out, n); break;
    case K_ORGAN: render_organ(v, out, n); break;
    case K_PLUCK: render_pluck(v, out, n); break;
    default: render_drum(v, out, n);
    }
}

/* -------------------------------------------------------------------------------------- allocation */
static voice_t *alloc(int trk, int note)
{
    const preset_t *p = TR[trk].p;
    voice_t *best = 0;
    int i;
    for (i = 0; i < NV; i++)                    /* a string / drum / key only sounds once: re-strike it */
        if (V[i].on && V[i].trk == trk && (V[i].note == note || (p->mono && trk != eng_keys_trk))) return &V[i];   /* (your keys: chords) */
    for (i = 0; i < NVA; i++) if (!V[i].on) return &V[i];
    for (i = 0; i < NVA; i++) {                 /* steal: the oldest released, else the oldest (never a key you're holding) */
        if (trk != eng_keys_trk && V[i].trk == eng_keys_trk && !V[i].rel) continue;
        if (!best || (V[i].rel > best->rel) || (V[i].rel == best->rel && V[i].age < best->age)) best = &V[i];
    }
    if (!best) best = &V[0];
    eng_stats.steals++;
    return best;
}

static void note_on(int trk, int note, int vel)
{
    const preset_t *p = TR[trk].p;
    voice_t *v = alloc(trk, note);
    int retrig = v->on && v->trk == trk;
    int legato = retrig && p->mono && !v->rel && p->kind == K_SUB && trk != eng_keys_trk;   /* (your keys: each note struck) */
    if (p->kind == K_KIT && (note == 42 || note == 44)) {   /* closed hat chokes the open one */
        int i;
        for (i = 0; i < NV; i++) if (V[i].on && V[i].trk == trk && V[i].note == 46) V[i].on = 0;
    }
    v->p = p; v->trk = (uint8_t)trk; v->vel = (uint8_t)vel; v->rel = 0;
    v->age = vage++;
    v->ptarget = note * 256;
    if (eng_drift && p->kind != K_KIT) {        /* (a little off, each note its own way) */
        drift_x ^= drift_x << 13; drift_x ^= drift_x >> 17; drift_x ^= drift_x << 5;
        v->ptarget += (int32_t)(drift_x % (uint32_t)(2 * eng_drift + 1)) - eng_drift;
    }
    if (!legato || !p->glide) v->pitch = v->ptarget;
    v->note = (uint8_t)note;
    if (legato) return;                          /* glide to the new note, keep the envelope */
    v->on = 1; v->t = 0;
    v->st = 0;
    if (!retrig) { v->env = 0; v->lp = v->bp = 0; memset(v->ph, 0, sizeof v->ph); }
    v->att = ONE30 / (int32_t)T_SAMPLES[p->a] + 1;
    if (p->a == 0) { v->env = ONE30; v->st = 1; }
    v->envt = v->env; v->denv = 0;
    v->fenv = ONE30;
    v->penv = p->penv * 256;
    v->idx = ONE30; v->idx2 = ONE30; v->pcl = ONE30; v->ccl = ONE30;
    v->rnd = 0x9E3779B9u ^ (v->age * 2654435761u) ^ (uint32_t)note;
    v->lfo = 0;
    if (p->kind == K_PLUCK) {
        v->buf = KSBUF[v - V];
        v->len = kslen(v->pitch + TR[trk].bend) - p->stiff * 256;
        pluck_excite(v);
    } else if (p->kind == K_KIT) {
        drum_start(v);
        if (note == 35 || note == 36) pump_hit = 1;
    }
}

static void note_off(int trk, int note)
{
    int i;
    for (i = 0; i < NV; i++) {
        voice_t *v = &V[i];
        if (!v->on || v->trk != trk || v->note != note || v->rel) continue;
        if (v->p->kind == K_KIT) continue;
        v->rel = 1;
        if (v->p->kind == K_PLUCK) v->dmp = 32768 - v->p->mute * 40;
        else v->st = 2;
    }
}

/* ------------------------------------------------------------------------------------------ effects */
static const uint16_t COMB_L[4] = {279, 297, 319, 339}, AP_L[4] = {139, 110, 85, 56};   /* at 11.025 kHz (x RV_X at the reverb's rate; the buffers hold x2) */
static int16_t RV_C[2][4][700] ENG_POOL, RV_A[2][4][300] ENG_POOL;
static uint16_t rv_ci[2][4], rv_ai[2][4];
static int32_t rv_fs[2][4], rv_acc, rv_l0, rv_r0, rv_l1, rv_r1;
static uint8_t rv_ph;
static const uint16_t SPR_L[6] = {28, 24, 20, 15, 12, 9};   /* at 11.025 kHz */
static int16_t SPR[6][128];
static uint8_t spr_i[6];
static int32_t spr_hp;
#define DLY_MAX 20000                            /* 0.45 s of delay (was 30000 on the PC) */
static int16_t DL[2][DLY_MAX] ENG_POOL;
static uint32_t dl_w, dl_len;
static int32_t dl_lp[2];
#define CHO_N 2048
static int16_t CHO[CHO_N] ENG_POOL;
static uint32_t cho_n, wow_n;                   /* (sample counts: the LFOs step every 16) */
static uint32_t cho_w, cho_lfo;
#define WOW_N 2048
static int16_t WOW[2][WOW_N] ENG_POOL;
static uint32_t wow_w, wow_l1, wow_l2;
static int32_t m_dc[2], m_lp[4], m_hold[2], m_holdn, m_crk, m_hiss, lim_env = 1, lim_g = 32768;
static uint32_t m_rnd = 12345;

static void fx_reset(void)
{
    memset(RV_C, 0, sizeof RV_C); memset(RV_A, 0, sizeof RV_A); memset(rv_ci, 0, sizeof rv_ci);
    memset(rv_ai, 0, sizeof rv_ai); memset(rv_fs, 0, sizeof rv_fs);
    rv_acc = rv_l0 = rv_r0 = rv_l1 = rv_r1 = 0; rv_ph = 0;
    memset(DL, 0, sizeof DL); memset(SPR, 0, sizeof SPR); memset(spr_i, 0, sizeof spr_i); spr_hp = 0; memset(CHO, 0, sizeof CHO); memset(WOW, 0, sizeof WOW);
    dl_w = cho_w = wow_w = 0; cho_lfo = wow_l1 = wow_l2 = 0;
    memset(m_lp, 0, sizeof m_lp); m_dc[0] = m_dc[1] = 0; m_holdn = 0; m_crk = m_hiss = 0; lim_env = 1; lim_g = 32768;
    dl_lp[0] = dl_lp[1] = 0;
}

static int32_t rv_dmp_of = -1, rv_dmp;
static uint32_t rv_isqrt(uint32_t x)            /* (the integer square root, once per style) */
{
    uint32_t r = 0, b = 1u << 30;
    while (b > x) b >>= 2;
    while (b) { if (x >= r + b) { x -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}
static int32_t reverb(int ch, int32_t in)
{
    int32_t fb = 23000 + ST->rsize * 36, dmp, acc = 0, i;
    if ((int32_t)ST->rdamp != rv_dmp_of) {     /* the damping, as it was at 11.025 kHz: at RV_X times the rate, the same pole is its
                                                 * RV_X-th root (the comb's feedback needs nothing: its length grew with the rate) */
        int32_t d = ST->rdamp * 100;
        rv_dmp_of = ST->rdamp;
        rv_dmp = RV_X == 2 ? (int32_t)rv_isqrt((uint32_t)d * 32768u) : d;
    }
    dmp = rv_dmp;
    in >>= 3;
    for (i = 0; i < 4; i++) {
        uint32_t L = (COMB_L[i] + (ch ? 6u : 0u)) * RV_X, j = rv_ci[ch][i];
        int32_t o = RV_C[ch][i][j];
        rv_fs[ch][i] = mul15s(o, 32768 - dmp) + mul15s(rv_fs[ch][i], dmp);
        RV_C[ch][i][j] = (int16_t)clamp16(in + mul15s(rv_fs[ch][i], fb));
        rv_ci[ch][i] = j + 1 >= L ? 0 : j + 1;
        acc += o;
    }
    acc >>= 1;
    for (i = 0; i < 4; i++) {
        uint32_t L = (AP_L[i] + (ch ? 6u : 0u)) * RV_X, j = rv_ai[ch][i];
        int32_t bo = RV_A[ch][i][j], o = bo - acc;
        RV_A[ch][i][j] = (int16_t)clamp16(acc + (bo >> 1));
        rv_ai[ch][i] = j + 1 >= L ? 0 : j + 1;
        acc = o;
    }
    return acc;
}

/* spring tank: low cut, then a chain of short allpasses for the dispersive boing */
static int32_t spring(int32_t x)
{
    int i;
    onepole(&spr_hp, x, ONEPOLE[RV_X == 2 ? 25 : 40]); x -= spr_hp;   /* (~180 Hz either way: the table's made at the engine's rate, an octave is ~15 codes) */
    for (i = 0; i < 6; i++) {
        uint8_t j = spr_i[i];
        int32_t bo = SPR[i][j], o = bo - mul15(x, 20300);
        SPR[i][j] = (int16_t)clamp16(x + mul15(o, 20300));
        spr_i[i] = (uint8_t)(j + 1 >= SPR_L[i] * RV_X ? 0 : j + 1);
        x = o;
    }
    return x;
}

static int32_t frac_read(const int16_t *b, uint32_t mask, uint32_t w, int32_t d_q16)
{
    int32_t rp = ((int32_t)w << 16) - d_q16;
    uint32_t i = (uint32_t)(rp >> 16) & mask;
    int32_t f = rp & 0xFFFF;
    return b[i] + (((b[(i + 1) & mask] - b[i]) * f) >> 16);
}

/* track insert: drive, cab, CC74 filter */
static int32_t insert(track_t *T, int32_t x)
{
    const preset_t *p = T->p;
    if (p->cab == CAB_AMP) {
        T->s[1] += mul15(ENG_FS == 22050 ? 29096 : 14700, T->s[2]);   /* pickup coil resonance, ~3.2 kHz */
        int32_t hp = x - T->s[1] - mul15(21000, T->s[2]);
        T->s[2] += mul15(ENG_FS == 22050 ? 29096 : 14700, hp);
        x = T->s[1];
        if (p->drive) {
            int32_t g = 16 + p->drive, m;
            onepole(&T->s[0], x, ONEPOLE[26]); x -= T->s[0];
            m = (T->s[8] + x) >> 1; T->s[8] = x;
            x = (softclip(m * g / 16 + 2500) + softclip(x * g / 16 + 2500)) / 2 - softclip(2500);
        }
        onepole(&T->s[3], x, ONEPOLE[20]); x -= T->s[3];   /* speaker: low cut, two-pole top roll-off */
        onepole(&T->s[6], x, ONEPOLE[p->cabcut]); onepole(&T->s[7], T->s[6], ONEPOLE[p->cabcut]);
        x = T->s[7] + (T->s[6] - T->s[7]) / 4;
    } else if (p->drive) {
        if (p->cab == CAB_GTR) { onepole(&T->s[0], x, ONEPOLE[52]); x -= T->s[0]; }
        x = softclip(x * (16 + p->drive) / 16);
    }
    switch (p->cab) {
    case CAB_GTR:
        onepole(&T->s[1], x, ONEPOLE[p->cabcut]); onepole(&T->s[2], T->s[1], ONEPOLE[p->cabcut]);
        onepole(&T->s[6], T->s[2], ONEPOLE[p->cabcut]);
        onepole(&T->s[3], T->s[6], ONEPOLE[18]);
        x = T->s[6] - T->s[3];
        break;
    case CAB_BODY: {                                 /* acoustic body: a 190 Hz resonance, low cut */
        onepole(&T->s[3], x, ONEPOLE[12]); x -= T->s[3];
        T->s[1] += mul15(ENG_FS == 22050 ? 1773 : 890, T->s[2]);
        int32_t hp = x - T->s[1] - mul15(9000, T->s[2]);
        T->s[2] += mul15(ENG_FS == 22050 ? 1773 : 890, hp);
        x = x + T->s[2] / 3;
        break;
    }
    case CAB_LP:
        onepole(&T->s[1], x, ONEPOLE[p->cabcut]); onepole(&T->s[2], T->s[1], ONEPOLE[p->cabcut]);
        x = T->s[2];
        break;
    default: break;
    }
    if (p->trem_depth && p->kind != K_FM) {     /* amp tremolo (surf, vibrato amps) */
        T->tl += (uint32_t)p->trem_rate * INC_DHZ;
        x = mul15(x, 32768 - ((int32_t)p->trem_depth * (sine(T->tl) + 32768) >> 9));
    }
    if (T->cut < 127) { onepole(&T->s[4], x, ONEPOLE[T->cut]); onepole(&T->s[5], T->s[4], ONEPOLE[T->cut]); x = T->s[5]; }
    if (T->hcut) { onepole(&T->s[9], x, ONEPOLE[T->hcut]); x -= T->s[9]; onepole(&T->s[10], x, ONEPOLE[T->hcut]); x -= T->s[10]; }
    if (T->tdrv) { int32_t dr = 16 + T->tdrv / 2; if (x > 65535) x = 65535; else if (x < -65535) x = -65535; x = softclip(x * dr / 32) * 2; }
    return x;
}

static void apply(const ev_t *e)
{
    track_t *T = &TR[e->trk];
    switch (e->type) {
    case 0: note_on(e->trk, e->a, e->b); break;
    case 1: note_off(e->trk, e->a); break;
    case 2:
        switch (e->a) {
        case 7: T->vol = e->b * e->b * 2; break;
        case 10: T->pl = PAN_L[e->b]; T->pr = PAN_R[e->b]; break;
        case 74: T->cut = e->b; break;
        case 75: T->hcut = e->b; break;
        case 76: T->tdrv = e->b; break;
        case 77: T->wob = e->b; break;
        case 91: T->srev = e->b * 258; break;
        case 93: T->scho = e->b * 258; break;
        case 94: T->sdly = e->b * 258; break;
        }
        break;
    case 3: {
        int32_t v = ((int32_t)e->b << 7 | e->a) - 8192;
        T->bend0 = v * T->p->bendr / 32; T->bend = T->bend0;
        break;
    }
    }
}

void eng_trk_cc(int trk, int num, int val)       /* from the main loop: a track's control, now (a setting: one field written) */
{
    ev_t e;
    if (trk < 0 || trk >= NTRK || !TR[trk].p) return;
    e.tick = 0; e.type = 2; e.trk = (uint8_t)trk; e.a = (uint8_t)num; e.b = (uint8_t)val;
    apply(&e);
}
void eng_live(int trk, int note, int vel)        /* from the main loop: a note on (vel > 0) or off, played next block */
{
    uint32_t w = live_w;
    if (w - live_r >= LIVE_N) return;
    live_q[w % LIVE_N][0] = (uint8_t)trk; live_q[w % LIVE_N][1] = (uint8_t)note; live_q[w % LIVE_N][2] = (uint8_t)vel;
    live_w = w + 1;
}

static int eng_streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static uint32_t ev_sample(const ev_t *e) { return (uint32_t)(((uint64_t)e->tick * e_spt) >> 16); }

/* ------------------------------------------------------------------------------------------- public */
void eng_init(void) { memset(V, 0, sizeof V); memset(TR, 0, sizeof TR); fx_reset(); }

int eng_song_play(const song_def_t *def)          /* a song from anywhere (the composer writes them in RAM) */
{
    uint32_t i, j;
    eng_init();
    memset(&eng_stats, 0, sizeof eng_stats);
    if (!def) return -1;
    S = def;
    ST = 0;
    for (i = 0; i < NSTYLE; i++) if (eng_streq(STYLES[i].sname, S->style)) ST = &STYLES[i];
    if (!ST || S->ntr > NTRK) return -1;
    for (i = 0; i < S->ntr; i++) {
        TR[i].p = 0;
        for (j = 0; j < NPRESET; j++) if (eng_streq(PRESETS[j].name, S->tracks[i])) TR[i].p = &PRESETS[j];
        if (!TR[i].p) return -1;
        TR[i].vol = 100 * 100 * 2; TR[i].pl = PAN_L[64]; TR[i].pr = PAN_R[64]; TR[i].cut = 127;
        TR[i].hcut = 0; TR[i].tdrv = 0; TR[i].wob = 0; TR[i].bend0 = 0; TR[i].bend = 0;
    }
    e_spt = ENG_FS == 44100 ? S->spt_q16 : S->spt_q16 / (44100u / ENG_FS);   /* (the song's timing is in 44.1 kHz samples) */
    e_spb = ENG_FS == 44100 ? S->spb : S->spb / (44100u / ENG_FS);
    dl_len = e_spb * ST->dly_q4 / 16;
    while (dl_len >= DLY_MAX) dl_len /= 2;       /* (longer than the line: half as long, still on the beat) */
    if (dl_len < 1) dl_len = 1;
    pump_k = 0;                                  /* ducking recovers over about half a beat */
    for (i = 0; i < 128; i++) if (T_SAMPLES[i] >= e_spb / 2) { pump_k = T_DECAY[i] >> 15; break; }
    pump_env = 0;
    s_pos = 0; s_ev = 0; s_done = 0;
    s_end = (uint32_t)(((uint64_t)S->end_tick * e_spt) >> 16);
    ovl_ev = 0; ovl_n = ovl_i = 0; ovl_mask = 0;
    mute_was = -1; live_r = live_w;
    tps_q24 = (1u << 31) / (e_spt >> 9);          /* 2^40 / spt, in 32 bits */
    tick_acc = 0; eng_tick = 0; s_frac = 0; trk_off_was = 0;
    return 0;
}

#ifndef ENG_NO_SONG_TABLE
int eng_song_start(int idx) { return idx < 0 || idx >= SONG_COUNT ? -1 : eng_song_play(&SONG_DEFS[idx]); }
#endif

/* Change the song playing for a new version of it (same tempo and length), from where it is; rel: tracks to let go */
void eng_song_swap(const song_def_t *def, uint32_t rel) { swap_rel = rel; swap_def = def; }
int eng_song_swap_busy(void) { return swap_def != 0; }

/* Start a song with some tracks' notes (mask: bit per track) replaced by `ev` (sorted by tick, the song's own ticks). */
int eng_song_play_ovl(const song_def_t *def, const ev_t *ev, uint32_t n, uint32_t mask)
{
    int r = eng_song_play(def);
    if (r == 0 && ev && n) { ovl_ev = ev; ovl_n = n; ovl_i = 0; ovl_mask = mask; }
    return r;
}

int eng_render(int16_t *out, uint32_t n)
{
    uint32_t i, t, k, rate, adv;
    static int32_t ml[BLK], mr[BLK], srev[BLK], scho[BLK], sdly[BLK];   /* (static: off the interrupt stack) */
    if (n > BLK) n = BLK;
    for (t = 0; t < S->ntr; t++) memset(TR[t].buf, 0, n * sizeof(int32_t));
    int32_t pa = -1;
    pump_hit = 0;
    {   /* the game's hooks, once a block */
        int32_t m = eng_mute_trk;
        if (m != mute_was) {                     /* a track just muted: let its notes go */
            if (m >= 0) for (k = 0; k < NV; k++) if (V[k].on && V[k].trk == m) note_off(m, V[k].note);
            mute_was = m;
        }
        while (live_r != live_w) {
            const volatile uint8_t *q = live_q[live_r % LIVE_N];
            if (q[0] < S->ntr) { if (q[2]) note_on(q[0], q[1], q[2]); else note_off(q[0], q[1]); }
            live_r++;
        }
        if (swap_def) {                          /* the song rewritten (a part recorded, cleared, a sound changed): same place, new notes */
            const song_def_t *d = swap_def;
            uint32_t rel = swap_rel, sp = s_pos + (s_frac >> 16), j;
            for (t = 0; t < d->ntr && t < NTRK; t++) {
                const preset_t *p = TR[t].p;
                for (j = 0; j < NPRESET; j++) if (eng_streq(PRESETS[j].name, d->tracks[t])) p = &PRESETS[j];
                if (p != TR[t].p) { rel |= 1u << t; for (k = 0; k < NV; k++) if (V[k].on && V[k].trk == (int)t) V[k].on = 0; TR[t].p = p; }
            }
            for (k = 0; k < NV; k++) if (V[k].on && ((rel >> V[k].trk) & 1u)) note_off(V[k].trk, V[k].note);
            S = d;
            e_spt = ENG_FS == 44100 ? S->spt_q16 : S->spt_q16 / (44100u / ENG_FS); e_spb = ENG_FS == 44100 ? S->spb : S->spb / (44100u / ENG_FS);
            s_end = (uint32_t)(((uint64_t)S->end_tick * e_spt) >> 16);
            s_ev = 0; while (s_ev < S->nev && ev_sample(&S->ev[s_ev]) < sp) s_ev++;
            swap_def = 0;
        }
        if (eng_loop && s_end && s_pos >= s_end) {   /* round again: the start, keeping what's over (no drift) */
            s_pos -= s_end; s_ev = 0; tick_acc = 0;
            eng_tick = (uint32_t)(((uint64_t)s_pos * tps_q24) >> 24);
        }
        if (eng_seek_tick >= 0) {               /* a jump (the road lands on the chorus): let everything go, start there */
            uint32_t tk = (uint32_t)eng_seek_tick;
            for (k = 0; k < NV; k++) if (V[k].on && V[k].p->kind != K_KIT) { V[k].rel = 1; if (V[k].p->kind == K_PLUCK) V[k].dmp = 30000; else V[k].st = 2; }
            s_ev = 0; while (s_ev < S->nev && S->ev[s_ev].tick < tk) { if (S->ev[s_ev].type == 2) apply(&S->ev[s_ev]); s_ev++; }
            ovl_i = 0; while (ovl_i < ovl_n && ovl_ev[ovl_i].tick < tk) ovl_i++;
            s_pos = (uint32_t)(((uint64_t)tk * e_spt) >> 16); s_frac = 0;
            eng_tick = tk; tick_acc = 0;
            eng_seek_tick = -1;
        }
        if (eng_trk_off != trk_off_was) {        /* tracks just silenced: let their notes go */
            uint32_t newly = eng_trk_off & ~trk_off_was;
            for (k = 0; k < NV; k++) if (V[k].on && ((newly >> V[k].trk) & 1u)) note_off(V[k].trk, V[k].note);
            trk_off_was = eng_trk_off;
        }
    }
    {   /* how far the song moves this block (the car's speed) */
        int32_t r = eng_rate;
        if (r < 0) r = 0;
        if (r > 2 * 65536) r = 2 * 65536;
        rate = (uint32_t)r;
    }
    uint32_t act_trk = 0;                        /* (the tracks with a voice sounding this block: only they are mixed) */
    i = 0;
    while (i < n) {                              /* sample-accurate events: split the block at each one */
        uint32_t sp = s_pos + ((s_frac + i * rate) >> 16), seg = n - i, off = eng_trk_off;   /* sp: where the song is */
        while (s_ev < S->nev && ev_sample(&S->ev[s_ev]) <= sp) {
            const ev_t *e = &S->ev[s_ev++];
            if (!(e->type != 2 && (((ovl_mask >> e->trk) & 1u) || (e->type == 0 && ((int32_t)e->trk == mute_was || ((off >> e->trk) & 1u)))))) apply(e);
            if (pump_hit) { pa = (int32_t)i; pump_hit = 0; }
        }
        while (ovl_i < ovl_n && ev_sample(&ovl_ev[ovl_i]) <= sp) {
            const ev_t *e = &ovl_ev[ovl_i++];
            if (!(e->type == 0 && ((int32_t)e->trk == mute_was || ((off >> e->trk) & 1u)))) apply(e);
        }
        if (rate) {                              /* output samples until the next event, at this speed */
            uint32_t es = 0xFFFFFFFFu, q;
            if (s_ev < S->nev) es = ev_sample(&S->ev[s_ev]) - sp;
            if (ovl_i < ovl_n && ev_sample(&ovl_ev[ovl_i]) - sp < es) es = ev_sample(&ovl_ev[ovl_i]) - sp;
            if (es < 1024u) { q = ((es << 16) + rate - 1u) / rate; if (q < 1u) q = 1u; if (q < seg) seg = q; }
        }
        for (k = 0; k < NV; k++) if (V[k].on) { act_trk |= 1u << V[k].trk; render_voice(&V[k], TR[V[k].trk].buf + i, seg); }
        i += seg;
    }
    {
        uint32_t c = 0;
        for (k = 0; k < NV; k++) c += V[k].on;
        if (c > eng_stats.peak_voices) eng_stats.peak_voices = c;
    }
    {
        /* per block: each track's gains with its volume folded in, and whether it needs its insert at all */
        static int32_t gl[NTRK], gr[NTRK], gv[NTRK], gc[NTRK], gd[NTRK];
        static uint8_t ins[NTRK], pumped[NTRK], act[NTRK];
        uint32_t na = 0, a;
        for (t = 0; t < S->ntr; t++) {
            track_t *T = &TR[t];
            const preset_t *p = T->p;
            gl[t] = mul15(T->vol, T->pl); gr[t] = mul15(T->vol, T->pr);
            gv[t] = mul15(T->vol, T->srev); gc[t] = mul15(T->vol, T->scho); gd[t] = mul15(T->vol, T->sdly);
            ins[t] = p->drive || p->cab || (p->trem_depth && p->kind != K_FM) || T->cut < 127 || T->hcut || T->tdrv;
            if (T->wob) {                       /* (its wobble: a slow wander of pitch, with a little flutter, for the next block) */
                T->wl += 7u * INC_DHZ * BLK;
                T->bend = T->bend0 + ((sine(T->wl) * (int32_t)T->wob) >> 15) + ((sine(T->wl * 9u) * (int32_t)T->wob) >> 18);
            } else T->bend = T->bend0;
            pumped[t] = ST->pump && p->kind != K_KIT;
            if ((act_trk >> t) & 1u) act[na++] = (uint8_t)t;
        }
        for (i = 0; i < n; i++) {
            int32_t L = 0, R = 0, rs = 0, cs = 0, ds = 0, g = 32768;
            if ((int32_t)i == pa) pump_env = 32767;
            if (ST->pump) { g = 32768 - (pump_env * ST->pump >> 8); pump_env = mul15s(pump_env, pump_k); }
            for (a = 0; a < na; a++) {
                int32_t x;
                t = act[a];
                x = TR[t].buf[i];
                if (ins[t]) x = insert(&TR[t], x);
                if (x > 65535) x = 65535; else if (x < -65535) x = -65535;
                if (pumped[t]) x = mul15s(x, g);
                L += mul15s(x, gl[t]); R += mul15s(x, gr[t]);
                if (gv[t]) rs += mul15s(x, gv[t]);
                if (gc[t]) cs += mul15s(x, gc[t]);
                if (gd[t]) ds += mul15s(x, gd[t]);
            }
            ml[i] = L; mr[i] = R; srev[i] = rs; scho[i] = cs; sdly[i] = ds;
        }
    }
    int32_t rlvl = ST->rlvl * eng_rev >> 8, djf = eng_filter, djc = 0;
    if (rlvl < eng_rev_floor) rlvl = eng_rev_floor;
    if (djf < -127) djf = -127;
    if (djf > 127) djf = 127;
    if (djf < 0) djc = ONEPOLE[127 + djf]; else if (djf > 0) djc = ONEPOLE[djf];
    for (i = 0; i < n; i++) {
        int32_t L = ml[i], R = mr[i];
        /* chorus */
        if (ST->clvl) {
            static int32_t c1a, c1b, c2a, c2b;   /* (the two taps' delays at the last 16-sample step and the next: eased between) */
            CHO[cho_w] = (int16_t)clamp16(scho[i]);
            if (!(cho_n & 15u)) {
                cho_lfo += (uint32_t)ST->crate * INC_DHZ * 16u;
                c1a = c1b; c2a = c2b;
                c1b = (SMP(500) << 16) + sine(cho_lfo) * ST->cdepth * SMP(2); c2b = (SMP(500) << 16) + sine(cho_lfo + 0x80000000u) * ST->cdepth * SMP(2);
            }
            int32_t d1 = c1a + (int32_t)(((int64_t)(c1b - c1a) * (int32_t)(cho_n & 15u)) >> 4), d2 = c2a + (int32_t)(((int64_t)(c2b - c2a) * (int32_t)(cho_n & 15u)) >> 4);
            cho_n++;
            L += frac_read(CHO, CHO_N - 1, cho_w, d1) * (ST->clvl * eng_cho >> 8) >> 7;
            R += frac_read(CHO, CHO_N - 1, cho_w, d2) * (ST->clvl * eng_cho >> 8) >> 7;
            cho_w = (cho_w + 1) & (CHO_N - 1);
        }
        /* ping-pong delay */
        {
            uint32_t r = dl_w >= dl_len ? dl_w - dl_len : dl_w + DLY_MAX - dl_len;
            int32_t oL = DL[0][r], oR = DL[1][r];
            onepole(&dl_lp[0], oL, ONEPOLE[ST->dlp]); onepole(&dl_lp[1], oR, ONEPOLE[ST->dlp]);
            DL[0][dl_w] = (int16_t)clamp16(sdly[i] + (dl_lp[1] * ST->dfb >> 8));
            DL[1][dl_w] = (int16_t)clamp16(dl_lp[0] * ST->dfb >> 8);
            dl_w = dl_w + 1 >= DLY_MAX ? 0 : dl_w + 1;
            L += oL * (ST->dlvl * eng_dly >> 8) >> 7; R += oR * (ST->dlvl * eng_dly >> 8) >> 7;
        }
        /* reverb */
        if (rlvl) {                             /* at a quarter of the rate: every fourth sample, the output eased between */
            int32_t wl, wr;
            rv_acc += srev[i];
            rv_ph = (uint8_t)((rv_ph + 1u) & ((1u << RV_SH) - 1u));
            if (!rv_ph) {
                int32_t inp = rv_acc >> RV_SH;
                if (ST->spring) inp = spring(inp) * 2;
                rv_acc = 0;
                rv_l0 = rv_l1; rv_r0 = rv_r1;
                rv_l1 = reverb(0, inp); rv_r1 = reverb(1, inp);
            }
            wl = rv_l0 + ((rv_l1 - rv_l0) * (int32_t)(rv_ph + 1u) >> RV_SH); wr = rv_r0 + ((rv_r1 - rv_r0) * (int32_t)(rv_ph + 1u) >> RV_SH);
            L += wl * rlvl >> 7;
            R += wr * rlvl >> 7;
        }
        /* tape wow and flutter */
        if (ST->wow || ST->flutter || eng_wow) {
            WOW[0][wow_w] = (int16_t)clamp16(L); WOW[1][wow_w] = (int16_t)clamp16(R);
            static int32_t wa, wb;
            if (!(wow_n & 15u)) {
                wow_l1 += 55u * INC_DHZ * 16u; wow_l2 += 65u * INC_DHZ * 16u;
                wa = wb; wb = (SMP(700) << 16) + sine(wow_l1) * (ST->wow + eng_wow) * SMP(2) + sine(wow_l2) * ST->flutter / (2 / SMP(2));
            }
            int32_t d = wa + (int32_t)(((int64_t)(wb - wa) * (int32_t)(wow_n & 15u)) >> 4);
            wow_n++;
            L = frac_read(WOW[0], WOW_N - 1, wow_w, d); R = frac_read(WOW[1], WOW_N - 1, wow_w, d);
            wow_w = (wow_w + 1) & (WOW_N - 1);
        }
        /* lo-fi: sample-and-hold, bits */
        if (ST->hold > 1) {                     /* (its value at 22.05 kHz: twice as many samples at the full rate) */
            if (m_holdn++ % (ST->hold * (44100u / ENG_FS) / 2u) == 0) { m_hold[0] = L; m_hold[1] = R; }
            L = m_hold[0]; R = m_hold[1];
        }
        if (ST->bits < 16) {
            int32_t m = ~((1 << (16 - ST->bits)) - 1);
            L &= m; R &= m;
        }
        if (ST->lp < 127) {
            onepole(&m_lp[0], L, ONEPOLE[ST->lp]); onepole(&m_lp[1], m_lp[0], ONEPOLE[ST->lp]);
            onepole(&m_lp[2], R, ONEPOLE[ST->lp]); onepole(&m_lp[3], m_lp[2], ONEPOLE[ST->lp]);
            L = m_lp[1]; R = m_lp[3];
        }
        if (ST->crackle || ST->hiss) {
            uint32_t r = xrand(&m_rnd);
            if ((r & 0xFFFF) < ST->crackle) m_crk = ((int32_t)(r >> 16) - 32768) / 8;
            int32_t c = m_crk; m_crk = m_crk * 3 / 5;
            onepole(&m_hiss, noise(&m_rnd), ONEPOLE[90]);
            int32_t h = m_hiss * ST->hiss / 512;
            L += c + h; R += c + h;
        }
        /* DC block, style gain, limiter, saturation */
        m_dc[0] += ((L << 12) - m_dc[0]) >> 12; m_dc[1] += ((R << 12) - m_dc[1]) >> 12;   /* ~2 Hz, state x4096 */
        L -= m_dc[0] >> 12; R -= m_dc[1] >> 12;
        if (ST->gain) { L = L * ST->gain >> 7; R = R * ST->gain >> 7; }
        if (djf) {                               /* the DJ filter: low-pass to the left, high-pass to the right */
            onepole(&dj[0], L, djc); onepole(&dj[1], dj[0], djc); onepole(&dj[2], R, djc); onepole(&dj[3], dj[2], djc);
            if (djf < 0) { L = dj[1]; R = dj[3]; } else { L -= dj[1]; R -= dj[3]; }
        }
        {
            int32_t a = L < 0 ? -L : L, b = R < 0 ? -R : R;
            if (b > a) a = b;
            if (a > lim_env) lim_env = a; else lim_env -= (lim_env >> 12) + 1;
            if (lim_env < 1) lim_env = 1;
            if (!(i & 15)) lim_g = lim_env > 26000 ? (int32_t)(26000u * 32768u / (uint32_t)lim_env) : 32768;
            L = mul15(L, lim_g); R = mul15(R, lim_g);
            int32_t dr = 16 + (ST->drive + eng_drive) / 4;
            L = softclip(L * dr / 16); R = softclip(R * dr / 16);
        }
        out[2 * i] = (int16_t)clamp16(L);
        out[2 * i + 1] = (int16_t)clamp16(R);
    }
    adv = s_frac + n * rate;
    s_pos += adv >> 16; s_frac = adv & 0xFFFFu;
    eng_tick += (tick_acc + (adv >> 16) * tps_q24) >> 24;
    tick_acc = (tick_acc + (adv >> 16) * tps_q24) & 0xFFFFFFu;
    if (s_pos > s_end + ENG_FS * 3u) return 0;
    return 1;
}
