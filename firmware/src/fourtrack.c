/* SPDX-License-Identifier: GPL-3.0-only */
/* ======================================================================== FOUR TRACK
 * A tape of four loops, four bars each: MELODY, BASS, CHORDS, DRUMS. Each track takes its instrument from a radio
 * station (that station's lead, bass, chords or drums) and is either GENERATED in that station's style or YOUR LOOP,
 * written on a piano roll (or, for a drum kit, a drum machine). Every station writes to the tape's one key and its four
 * chords (the story's journey harmony, ARC), each bar moved along the scale onto the tape's chord, so parts from
 * different stations fit. EDIT takes the tape out on the road (free drive, the tape instead of the radio).
 * (Included by somewhere.c, after the shelf.) */

#define TP_GEN 128u                             /* notes in a track's generated part, at most */
#define TP_USER 96u                             /* ... in each of its loops A-D */
#define TP_STEPS 64u                            /* four bars of sixteenths */
#define TP_STEP (CM_PPQ / 4)                    /* ticks per sixteenth */
#define TP_EVMAX 1200u                          /* events per built tape (two, at the end of cm_ev) */
#define TAPE_MAGIC 0x54415032u                  /* "TAP2" */
#define TAPE_N 4u                               /* tapes 01-04: a slot each (16 KiB - a tape with its loops is 8 KiB) */
#define ARC_MAJOR 2u                            /* the tape's chords: I V vi IV */
#define ARC_MINOR 5u                            /* ... or i VII VI VII */
enum { TT_MEL, TT_BASS, TT_CHORD, TT_DRUM };
static const char *const TT_NAME[4] = {"MELODY", "BASS", "CHORDS", "DRUMS"};
static const uint8_t TP_MUTE_BTN[4] = {BTN_ENV, BTN_LFO, BTN_ARP, BTN_SEQ};   /* the mutes: melody, bass, chords, drums */
static const uint8_t TP_DRUM[4] = {36, 38, 42, 39};   /* the drum machine's rows: kick, snare, hat, clap */
/* each station's track (in its composer piece) for the melody, the bass, the chords, the drums */
static const uint8_t TP_TRK[NSTATIONS][4] = {
    {5, 2, 3, 0},   /* AFTERGLOW: the saw lead, the saw bass, the saw pad, the Linn */
    {4, 1, 2, 0},   /* VELOUR: the brass, the house bass, the Rhodes, the 909 */
    {2, 1, 3, 0},   /* UNDERPASS: the deep lead, the 808, the air, the 808 kit */
    {3, 1, 2, 0},   /* PORCH LIGHT: the pedal steel, the country bass, the fingerpicking, the brushes */
    {3, 1, 2, 0},   /* TIDELINE: the surf guitar, the picked bass, the rhythm guitar, the surf kit */
    {4, 1, 2, 0},   /* RIVIERA: the square lead, the saw bass, the saw pad, the Linn */
    {4, 2, 0, 3},   /* FAR FIELD: the dream lead, the drone, the warm pad, the glass (no drums: the glass rings instead) */
    {5, 1, 2, 0},   /* DAYDREAM: the piano, the round bass, the Rhodes, the soft Linn */
    {4, 2, 3, 0},   /* OBSERVATORY: the soft lead, the saw bass, the strings, the sequencer (no drums) */
    {4, 3, 2, 1},   /* PARALLAX: the vibes, the low piano, the organ, the second marimba (no drums) */
};
static const char *const TP_INST[NSTATIONS][4] = {
    {"SAW LEAD", "SAW BASS", "SAW PAD", "LINN"}, {"BRASS", "HOUSE BASS", "RHODES", "909"},
    {"DEEP LEAD", "808", "AIR", "808 KIT"}, {"PEDAL STEEL", "COUNTRY BASS", "FINGERPICK", "BRUSHES"},
    {"SURF GUITAR", "PICKED BASS", "RHYTHM GTR", "SURF KIT"}, {"SQUARE LEAD", "SAW BASS", "SAW PAD", "LINN"},
    {"DREAM LEAD", "DRONE", "WARM PAD", "GLASS"}, {"PIANO", "ROUND BASS", "RHODES", "SOFT LINN"},
    {"SOFT LEAD", "SAW BASS", "STRINGS", "SEQUENCER"}, {"VIBES", "LOW PIANO", "ORGAN", "MARIMBA"},
};
typedef struct { uint8_t s, len, p, v; } tnote_t;   /* a note: its sixteenth, its length in sixteenths, pitch, velocity */
typedef struct {
    uint32_t magic;
    uint8_t st[4], arc, key, bpm, env;          /* each track's station; the harmony, the tempo; where the tape drives */
    uint32_t seed[4];
    uint8_t slot[4];                            /* what each track plays: 0 its generated part, 1-4 its loop A-D */
    uint8_t ng[4], nu[4][4];                    /* notes in each */
    tnote_t gen[4][TP_GEN];
    tnote_t usr[4][4][TP_USER];
} ftape_t;
static ftape_t tape;
static tnote_t *tp_nt(uint32_t t) { uint32_t s = tape.slot[t]; return s ? tape.usr[t][(s - 1u) % 4u] : tape.gen[t]; }   /* what track t plays */
static uint8_t *tp_n(uint32_t t) { uint32_t s = tape.slot[t]; return s ? &tape.nu[t][(s - 1u) % 4u] : &tape.ng[t]; }
static uint32_t tp_cap(uint32_t t) { return tape.slot[t] ? TP_USER : TP_GEN; }
static uint32_t tp_index, tp_pos = 3u, tp_lockt[4] = {1, 1, 1, 1}, tp_glow;   /* which tape; what's chosen (0 TAPE, 1 KEY, 2 MODE, 3-6 the tracks);
                                                 * each track's in-key lock (on, unless turned off in its editor) */
static uint32_t tp_keys_trk(void);
#define tp_lock (tp_lockt[tp_keys_trk()])        /* (the lock of the track the keys are playing) */
static uint32_t tp_hist[4][8], tp_hn[4];      /* each track's earlier takes (their seeds): KNOB1 back goes through them */
static uint32_t tp_savem, tp_save_sel;          /* SAVE's menu: the take into loop A-D */
static uint32_t tp_mute, tp_paused, tp_fxalt, tp_menu, tp_menu_sel, tp_msg_t;   /* the mutes (bits); paused; KNOB3/4's other jobs; HOME's menu */
static char tp_msg[24];                         /* (a knob's word, at the foot, a moment) */
static int32_t tp_flt[4], tp_ech[4] = {128, 128, 128, 128}, tp_drv[4], tp_wbt[4];   /* each track's own effects: filter (-127 low-pass ..
                                                 * 0 open .. 127 high-pass), echo (128: as its station has it), drive, wobble */
static void tp_fx_reset(void) { uint32_t t; for (t = 0; t < 4u; t++) { tp_flt[t] = 0; tp_ech[t] = 128; tp_drv[t] = 0; tp_wbt[t] = 0; } }
static uint32_t tp_fx_cc(uint32_t t, uint32_t num)   /* a track's effect, as the engine's control: 74 low-pass, 75 high-pass, 76 drive, 77 wobble, 94 echo */
{
    int32_t f = tp_flt[t % 4u], e = tp_ech[t % 4u], base;
    switch (num) {
    case 74: return f < 0 ? (uint32_t)(127 + f * 7 / 8) : 127u;
    case 75: return f > 0 ? (uint32_t)(f * 3 / 4) : 0u;
    case 76: return (uint32_t)tp_drv[t % 4u];
    case 77: return (uint32_t)(tp_wbt[t % 4u] * 2);
    default: base = STATIONS[ST_CM(tape.st[t % 4u]) % NCM].tr[TP_TRK[tape.st[t % 4u] % NSTATIONS][t % 4u]].dly;
             return (uint32_t)(e <= 128 ? base * e / 128 : base + (127 - base) * (e - 128) / 127);
    }
}
static void tp_fx_send(uint32_t t)              /* a track's effects, into the engine now (the melody's: the keys' too) */
{
    static const uint8_t CC[5] = {74, 75, 76, 77, 94};
    uint32_t k;
    for (k = 0; k < 5u; k++) { eng_trk_cc((int)t, CC[k], (int)tp_fx_cc(t, CC[k])); if (t == 0u) eng_trk_cc(4, CC[k], (int)tp_fx_cc(0, CC[k])); }
}
static uint32_t tp_rec, tp_rec_trk, tp_rec_last;  /* REC: 0 off, 1 armed (from the top of the loop), 2 recording a pass; its track */
static uint32_t tp_rec_t0[27], tp_rec_held;     /* (each key's start, ticks into the loop; the keys down while recording) */
static uint8_t tp_rec_p[27];
static uint32_t tape_view, tape_sel, tape_back, tp_dirty, tp_cur;   /* (tape_on, tape_drive: up by au_gain) */
static uint32_t tp_cursor, tp_len = 2, tp_bar, tp_row, tp_added, tp_held, tp_led;
static int32_t tp_oct;
static int32_t tape_kv[4], tape_alg, tape_pre;  /* (the knobs, ALGORITHM, PRESETS: gathered by the main loop) */
static uint8_t tp_note_of[27];
static const char *tp_tracks[5];
static song_def_t tp_song[2];
static bar_t tp_bars[4];
static song_meta_t tp_meta;
static ev_t *tp_evbuf(uint32_t k) { return &cm_ev[CM_MAXEV - (2u - k) * TP_EVMAX]; }
static uint32_t tp_piece(uint32_t t) { return ST_CM(tape.st[t]); }
static const trk_t *tp_trk(uint32_t t) { return &STATIONS[tp_piece(t) % NCM].tr[TP_TRK[tape.st[t] % NSTATIONS][t]]; }
static int tp_is_kit(uint32_t t)
{
    uint32_t k;
    for (k = 0; k < NPRESET; k++) if (eng_streq(PRESETS[k].name, tp_trk(t)->preset)) return PRESETS[k].kind == K_KIT;
    return 0;
}
static const arc_t *tp_arc(void) { return &ARC[(tape.arc ? tape.arc - 1u : 1u) % 8u]; }

/* ---- the scale: a note moved by whole scale steps (the tape's key and mode) */
static int32_t tp_deg_k(int32_t p, uint32_t key, uint32_t sc, int32_t *rem)   /* the scale step at or below p (absolute: octaves count 7), what's over */
{
    int32_t o = p - (int32_t)key, oc = fdiv(o, 12), r = o - oc * 12, j, best = 0;
    for (j = 0; j < 7; j++) if (CM_SCALE[sc % 5u][j] <= r) best = j;
    *rem = r - CM_SCALE[sc % 5u][best];
    return oc * 7 + best;
}
static int32_t tp_pitch_k(int32_t d, uint32_t key, uint32_t sc)   /* the pitch of absolute scale step d */
{
    int32_t oc = fdiv(d, 7), j = d - oc * 7;
    return (int32_t)key + oc * 12 + CM_SCALE[sc % 5u][j];
}
static int32_t tp_deg_of(int32_t p, int32_t *rem) { return tp_deg_k(p, tape.key, tp_arc()->sc, rem); }
static int32_t tp_pitch_of(int32_t d) { return tp_pitch_k(d, tape.key, tp_arc()->sc); }
static int32_t tp_snap(int32_t p)               /* the nearest note in key (halfway: the lower) */
{
    int32_t rem, d = tp_deg_of(p, &rem), lo = tp_pitch_of(d), hi = tp_pitch_of(d + 1);
    return rem == 0 ? p : (p - lo <= hi - p ? lo : hi);
}
static int32_t tp_shift(int32_t p, int32_t steps)
{
    int32_t rem, d = tp_deg_of(p, &rem);
    return tp_pitch_of(d + steps) + rem;
}

/* ---- a generated track: the station's song, in the tape's key, its busiest four bars of that part, onto the tape's chords */
static void tp_add(uint32_t t, uint32_t s, uint32_t len, uint32_t p, uint32_t v)
{
    uint32_t i;
    if (s >= TP_STEPS || p > 127u) return;
    if (len < 1u) len = 1u;
    if (s + len > TP_STEPS) len = TP_STEPS - s;
    for (i = 0; i < (*tp_n(t)); i++) if (tp_nt(t)[i].s == s && tp_nt(t)[i].p == p) return;   /* (one of each) */
    if ((*tp_n(t)) >= tp_cap(t)) return;
    tp_nt(t)[(*tp_n(t))].s = (uint8_t)s; tp_nt(t)[(*tp_n(t))].len = (uint8_t)len;
    tp_nt(t)[(*tp_n(t))].p = (uint8_t)p; tp_nt(t)[(*tp_n(t))].v = (uint8_t)(v ? v : 1u);
    (*tp_n(t))++;
}
static void tp_del(uint32_t t, uint32_t i) { tp_nt(t)[i] = tp_nt(t)[(*tp_n(t)) - 1u]; (*tp_n(t))--; }
static void tp_gen_into(uint32_t t);
static void tp_restyle(uint32_t t, uint32_t st, uint32_t kit);
static void tp_gen(uint32_t t)                  /* (into the generated part, whatever the track's playing) */
{
    uint8_t s = tape.slot[t];
    tape.slot[t] = 0; tp_gen_into(t); tape.slot[t] = s;
}
static void tp_gen_into(uint32_t t)
{
    const song_meta_t *m;
    uint32_t st = tape.st[t] % NSTATIONS, trk = TP_TRK[st][t], b, e, best = 0, bestn = 0, w0, wb, kit;
    static uint16_t cnt[CM_MAXBAR];
    cm_arc = tape.arc ? tape.arc : 2u; cm_home = (tape.key + 12u - (uint32_t)tp_arc()->koff % 12u) % 12u; cm_cap = CM_MAXEV - 2u * TP_EVMAX;
    (void)cm_compose(ST_CM(st), tape.seed[t], &m);
    cm_arc = 0; cm_cap = CM_MAXEV;
    kit = tp_is_kit(t);
    (*tp_n(t)) = 0;
    if (cm_nbar < 4u) return;
    memset(cnt, 0, sizeof cnt);
    for (e = 0; e < cm_nev; e++) {              /* each bar's notes of this part */
        const ev_t *v = &cm_ev[e];
        if (v->type == 0 && v->trk == trk && v->b) { b = v->tick / B4; if (b < cm_nbar && b < CM_MAXBAR) cnt[b]++; }
    }
    for (b = 0; b + 4u <= cm_nbar; b++) {       /* the busiest four (choruses win: they come later, ties go to them) */
        uint32_t n = cnt[b] + cnt[b + 1u] + cnt[b + 2u] + cnt[b + 3u];
        if (n >= bestn && n) { bestn = n; best = b; }
    }
    wb = best; w0 = wb * B4;
    for (e = 0; e < cm_nev; e++) {
        const ev_t *v = &cm_ev[e];
        uint32_t s, len, k, dur = TP_STEP;
        int32_t p;
        if (v->type != 0 || v->trk != trk || !v->b || v->tick + TP_STEP / 2u < w0 || v->tick >= w0 + 4u * B4) continue;
        for (k = e + 1u; k < cm_nev; k++)       /* its end */
            if (cm_ev[k].trk == trk && cm_ev[k].a == v->a && (cm_ev[k].type == 1 || (cm_ev[k].type == 0 && !cm_ev[k].b))) { dur = cm_ev[k].tick - v->tick; break; }
        s = (v->tick + TP_STEP / 2u - w0) / TP_STEP;
        if (s >= TP_STEPS) continue;
        len = (dur + TP_STEP / 2u) / TP_STEP;
        p = v->a;
        if (!kit) {                             /* onto the tape's chord for this bar: the root's scale step, and the notes with it */
            uint32_t bi = s / 16u;
            int32_t r0, r1, rem, d;
            const bar_t *br = &cm_bars[(wb + bi) < cm_nbar ? wb + bi : cm_nbar - 1u];
            r0 = tp_deg_of((int32_t)tape.key + (int32_t)pc12((int32_t)br->root - (int32_t)tape.key), &rem);   /* (the roots, in the octave above the key) */
            r1 = tp_deg_of((int32_t)tape.key + (int32_t)pc12(tp_arc()->pr[bi].off), &rem);
            d = (r1 - r0) % 7;
            if (d > 3) d -= 7;
            if (d < -3) d += 7;
            p = tp_shift(p, d);
        }
        tp_add(t, s, len, (uint32_t)p, v->b);
    }
    tp_restyle(t, st, kit);
}

/* ---- the groovebox's own generator: KNOB1 doesn't pick from a list, it writes a new part. Each station has its
 * players' habits - where in the bar its bass, chords and drums like to land (a weight for each sixteenth, 0-9; a 9 on
 * the drums always plays), how busy they get, how long they hold, which notes the bass reaches for, how its chords are
 * voiced and broken - and every turn rolls a new part from them: a bar, then the four as AAAA, ABAB, AAAB or ABAC, each
 * B and C the A with a few hits moved. The notes come from the tape's chords, so whatever comes up, it fits. (One turn
 * in eight: the part as the station plays it on the radio. The melodies, as before: the station's own.) */
typedef struct {
    const char *bw; uint8_t bmin, bmax, bleg, pr, po, p5, p3, pn, ps;   /* bass: weights, hits, % held, R O 5 3 approach step */
    const char *cw; uint8_t cmin, cmax, carp, cext, csus;               /* chords: weights, hits, % broken, % sevenths, % held */
    const char *kw, *sw, *hw; uint8_t kmin, kmax, hmin, hmax, ghost, ohat, fill;   /* drums */
    const char *aw; uint8_t amin, amax;                                 /* the drumless stations' fourth instrument */
} tp_style_t;
static const tp_style_t TP_STYLE[NSTATIONS] = {
    {"9353935393539353", 6, 14, 40, 6, 5, 2, 1, 1, 0,  "9113511371135113", 1, 6, 35, 30, 80,                     /* AFTERGLOW */
     "9101710191017101", "0000900000009001", "7373737373737373", 2, 5, 6, 16, 20, 25, 50,  0, 0, 0},
    {"3171517131715173", 4, 9, 30, 6, 4, 3, 1, 2, 1,   "2161716121617161", 2, 6, 10, 90, 25,                     /* VELOUR */
     "9000900090009000", "0000900000009000", "3373337333733373", 4, 6, 4, 12, 10, 60, 40,  0, 0, 0},
    {"9102030161020301", 2, 5, 90, 7, 3, 2, 0, 1, 1,   "9000000050000000", 1, 2, 30, 40, 95,                     /* UNDERPASS */
     "9013013061030103", "0000000090000000", "9595959595959595", 2, 5, 8, 16, 10, 10, 50,  0, 0, 0},
    {"9000500070005000", 2, 6, 50, 6, 1, 5, 2, 3, 2,   "5353535353535353", 4, 10, 70, 15, 40,                    /* PORCH LIGHT */
     "9000100070001000", "0000900000009000", "5252525252525252", 1, 3, 4, 10, 30, 0, 40,   0, 0, 0},
    {"9373737393737373", 4, 12, 30, 6, 3, 3, 2, 2, 2,  "2252225222522252", 2, 8, 20, 10, 30,                     /* TIDELINE */
     "9010301090103010", "0000900000009003", "8585858585858585", 2, 5, 6, 16, 15, 10, 60,  0, 0, 0},
    {"7979797979797979", 8, 16, 20, 5, 6, 2, 0, 1, 0,  "5151515151515151", 1, 8, 40, 20, 60,                     /* RIVIERA */
     "9000900090009000", "0000900000009000", "3737373737373737", 4, 6, 4, 16, 10, 40, 40,  0, 0, 0},
    {"9000000030000000", 1, 2, 100, 6, 2, 3, 2, 0, 1,  "9000000040000000", 1, 2, 40, 60, 100,                    /* FAR FIELD */
     0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                                       "7131513171315131", 2, 6},
    {"9010302050103020", 2, 6, 60, 6, 2, 3, 2, 3, 2,   "8020301060203010", 1, 4, 25, 95, 70,                     /* DAYDREAM */
     "9000003090100000", "0000900000009000", "6262626262626262", 2, 4, 4, 10, 40, 5, 30,   0, 0, 0},
    {"8686868686868686", 8, 16, 15, 5, 5, 4, 2, 1, 1,  "9000000060000000", 1, 2, 30, 30, 100,                    /* OBSERVATORY */
     0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                                       "9797979797979797", 8, 16},
    {"9030603090306030", 2, 8, 70, 5, 3, 4, 3, 1, 2,   "9030503070305030", 1, 6, 60, 20, 50,                     /* PARALLAX */
     0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                                       "8585858585858585", 6, 14},
};
static uint32_t tg_x;
static uint32_t tg_r(uint32_t n) { tg_x = tg_x * 1103515245u + 12345u; return n ? (tg_x >> 12) % n : 0u; }
static uint32_t tg_cnt(uint32_t m) { uint32_t c = 0; while (m) { c += m & 1u; m >>= 1; } return c; }
static uint32_t tg_add1(const char *w, uint32_t m)   /* one more hit, where the station likes them */
{
    uint32_t s, tot = 0, r;
    for (s = 0; s < 16u; s++) if (!((m >> s) & 1u)) tot += (uint32_t)(w[s] - '0');
    if (!tot) return m;
    r = tg_r(tot);
    for (s = 0; s < 16u; s++) if (!((m >> s) & 1u)) { uint32_t q = (uint32_t)(w[s] - '0'); if (r < q) return m | 1u << s; r -= q; }
    return m;
}
static uint32_t tg_rhythm(const char *w, uint32_t lo, uint32_t hi, int force9, int first)   /* a bar's hits: a mask of sixteenths */
{
    uint32_t m = 0, s, n = lo + tg_r(hi - lo + 1u), k;
    if (first && w[0] != '0') m |= 1u;
    if (force9) for (s = 0; s < 16u; s++) if (w[s] == '9') m |= 1u << s;
    for (k = 0; k < 24u && tg_cnt(m) < n; k++) m = tg_add1(w, m);
    return m;
}
static uint32_t tg_mutate(const char *w, uint32_t m, uint32_t keep)   /* a few hits moved (never the ones in keep) */
{
    uint32_t k, n = 1u + tg_r(2), s;
    for (k = 0; k < n; k++) {
        uint32_t c = tg_cnt(m & ~keep);
        if (c) { uint32_t pick = tg_r(c); for (s = 0; s < 16u; s++) if (((m & ~keep) >> s) & 1u) { if (!pick) { m &= ~(1u << s); break; } pick--; } }
        m = tg_add1(w, m);
    }
    return m;
}
static uint32_t tg_len(uint32_t m, uint32_t s, uint32_t held)   /* to the next hit if held, else a short one */
{
    uint32_t L = 1;
    if (!held) return 1u + tg_r(2);
    while (s + L < 16u && !((m >> (s + L)) & 1u)) L++;
    return L;
}
static int32_t tp_near(int32_t pc, int32_t c) { return c - 6 + pc12(pc - (c - 6)); }   /* pc, in the octave nearest c */
static int32_t tp_root_of(uint32_t bi, int32_t lo) { return tp_near((int32_t)tape.key + pc12(tp_arc()->pr[bi % 4u].off), lo + 5); }
static uint32_t tp_chord_of(uint32_t bi, int32_t c, uint32_t sev, int32_t *out)   /* bar bi's chord, in key, close around c */
{
    int32_t rem, d = tp_deg_of((int32_t)tape.key + pc12(tp_arc()->pr[bi % 4u].off), &rem), k;
    uint32_t n = sev ? 4u : 3u;
    for (k = 0; k < (int32_t)n; k++) out[k] = tp_near(tp_pitch_of(d + 2 * k), c);
    isort(out, n);
    return n;
}
static void tp_restyle(uint32_t t, uint32_t st, uint32_t kit)
{
    const tp_style_t *S = &TP_STYLE[st % NSTATIONS];
    uint32_t i, n = *tp_n(t), bi, s, form, vsum = 0, vn = 0, vs;
    uint32_t mA, mB, mC, bar_m[4];
    int32_t lo = 127, sum = 0, c, snare = 38;
    uint32_t n38 = 0, n39 = 0;
    static const uint8_t FORM[4][4] = {{0, 0, 0, 0}, {0, 1, 0, 1}, {0, 0, 0, 1}, {0, 1, 0, 2}};
    tg_x = tape.seed[t] * 2654435761u + 0x9E37u + t * 40503u;
    if (t == TT_MEL || tg_r(8) == 0u) return;   /* (the station's own, one turn in eight; and every melody) */
    if (t == TT_DRUM && !kit && !S->aw) return;
    if (t == TT_DRUM && kit && !S->kw) return;
    for (i = 0; i < n; i++) {
        const tnote_t *q = &tp_nt(t)[i];
        if (q->p < lo) lo = q->p;
        sum += q->p; vsum += q->v; vn++;
        if (q->p == 38) n38++;
        if (q->p == 39) n39++;
    }
    if (n39 > n38) snare = 39;
    c = n ? sum / (int32_t)n : (t == TT_BASS ? 40 : 62);
    if (!n) lo = t == TT_BASS ? 36 : 55;
    vs = vn ? vsum / vn : 96u;                 /* (as loud as the station plays it: DAYDREAM's soft, AFTERGLOW's not) */
    if (vs < 40u) vs = 40u;
    #define TG_V(v) ((uint32_t)((v) * vs / 100u > 127u ? 127u : (v) * vs / 100u))
    *tp_n(t) = 0;
    form = tg_r(4);
    if (t == TT_DRUM && kit) {
        uint32_t km[3], sm[3], hm[3], k, row, fill = tg_r(100) < S->fill, ghost = tg_r(100) < S->ghost ? 1u + tg_r(3) : 0u, ohat = tg_r(100) < S->ohat;
        uint32_t keepk = 0, keeps = 0;
        for (s = 0; s < 16u; s++) { if (S->kw[s] == '9') keepk |= 1u << s; if (S->sw[s] == '9') keeps |= 1u << s; }
        km[0] = tg_rhythm(S->kw, S->kmin, S->kmax, 1, 1);
        sm[0] = tg_rhythm(S->sw, tg_cnt(keeps), tg_cnt(keeps) + tg_r(2), 1, 0);
        hm[0] = tg_rhythm(S->hw, S->hmin, S->hmax, 0, 0);
        for (k = 1; k < 3u; k++) { km[k] = tg_mutate(S->kw, km[0], keepk); sm[k] = sm[0]; hm[k] = tg_r(2) ? tg_mutate(S->hw, hm[0], 0) : hm[0]; }
        for (bi = 0; bi < 4u; bi++) {
            uint32_t f = FORM[form][bi], last = bi == 3u && fill;
            for (row = 0; row < 3u; row++) {
                uint32_t m = row == 0u ? km[f] : row == 1u ? sm[f] : hm[f];
                for (s = 0; s < 16u; s++) {
                    if (!((m >> s) & 1u)) continue;
                    if (last && s >= 12u && row != 0u) continue;
                    if (row == 0u) tp_add(t, bi * 16u + s, 1, 36, TG_V(s % 4u ? 92u : 118u));
                    else if (row == 1u) tp_add(t, bi * 16u + s, 1, (uint32_t)snare, TG_V(110u));
                    else tp_add(t, bi * 16u + s, 1, ohat && s % 4u == 2u && (s / 2u) % 2u ? 46u : 42u, TG_V(s % 4u == 0u ? 84u : s % 2u ? 52u : 68u));
                }
            }
            for (k = 0; k < ghost; k++) { uint32_t gs = 1u + 2u * tg_r(8); if (!((sm[f] >> gs) & 1u) && !(last && gs >= 12u)) tp_add(t, bi * 16u + gs, 1, (uint32_t)snare, TG_V(38u)); }
            if (last) { uint32_t from = tg_r(2) ? 12u : 14u; for (s = from; s < 16u; s++) tp_add(t, bi * 16u + s, 1, (uint32_t)snare, TG_V(60u + (s - 12u) * 18u)); }
        }
        return;
    }
    if (t == TT_BASS) {                         /* the bass: a rhythm, and for each hit a role on the bar's chord */
        uint8_t role[3][16];
        uint32_t tot = S->pr + S->po + S->p5 + S->p3 + S->pn + S->ps, k, held = tg_r(100) < S->bleg;
        int32_t oct = tg_r(4) == 0u ? 12 : 0;  /* (now and then: the line an octave up) */
        if (lo + oct > 52) oct = 0;
        mA = tg_rhythm(S->bw, S->bmin, S->bmax, 0, 1); mB = tg_mutate(S->bw, mA, 1u); mC = tg_mutate(S->bw, mA, 1u);
        bar_m[0] = mA; bar_m[1] = mB; bar_m[2] = mC;
        for (k = 0; k < 3u; k++)
            for (s = 0; s < 16u; s++) {
                uint32_t r = tg_r(tot ? tot : 1u), q = 0;
                static const uint8_t ORDER[6] = {0, 1, 2, 3, 4, 5};
                const uint8_t W[6] = {S->pr, S->po, S->p5, S->p3, S->pn, S->ps};
                for (q = 0; q < 6u; q++) { if (r < W[ORDER[q]]) break; r -= W[ORDER[q]]; }
                if (q == 4u && s < 12u) q = 0;      /* (the approach: only at the end of the bar) */
                role[k][s] = (uint8_t)(s == 0u ? 0u : q > 5u ? 0u : q);
                if (k == 0u && s == 0u) role[k][s] = 0;
            }
        for (bi = 0; bi < 4u; bi++) {
            uint32_t f = FORM[form][bi], m = bar_m[f];
            int32_t r = tp_root_of(bi, lo) + oct, rn = tp_near(tp_root_of(bi + 1u, lo) + oct, r);
            for (s = 0; s < 16u; s++) {
                int32_t pch;
                if (!((m >> s) & 1u)) continue;
                switch (role[f][s]) {
                case 1: pch = r + 12; break;
                case 2: pch = tp_shift(r, 4); break;
                case 3: pch = tp_shift(r, 2); break;
                case 4: pch = tp_shift(rn, rn > r ? -1 : 1); break;
                case 5: pch = tp_shift(r, tg_r(2) ? 1 : -1); break;
                default: pch = r;
                }
                tp_add(t, bi * 16u + s, tg_len(m, s, held), (uint32_t)pch, TG_V(s % 4u == 0u ? 108u : 90u));
            }
        }
        return;
    }
    {   /* the chords, or a drumless station's figure: struck, held, or broken - up, down, both ways or at random */
        const char *w = t == TT_CHORD ? S->cw : S->aw;
        uint32_t lo_n = t == TT_CHORD ? S->cmin : S->amin, hi_n = t == TT_CHORD ? S->cmax : S->amax;
        uint32_t broken = t != TT_CHORD || tg_r(100) < S->carp, sev = tg_r(100) < S->cext, held = t != TT_CHORD ? tg_r(2) : tg_r(100) < S->csus;
        uint32_t dir = tg_r(4), span = t != TT_CHORD && tg_r(2) ? 2u : 1u, push = t == TT_CHORD && !broken && tg_r(3) == 0u;
        int32_t cc = c + ((int32_t)tg_r(3) - 1) * 4;   /* (the voicing: a little higher or lower than the station's) */
        mA = tg_rhythm(w, lo_n, hi_n, 0, 1); mB = tg_mutate(w, mA, 1u); mC = tg_mutate(w, mA, 1u);
        bar_m[0] = mA; bar_m[1] = mB; bar_m[2] = mC;
        for (bi = 0; bi < 4u; bi++) {
            int32_t ch_n[8], nx[4];
            uint32_t m = bar_m[FORM[form][bi]], nn = tp_chord_of(bi, cc, sev, ch_n), ai = 0, k, tot;
            (void)tp_chord_of(bi + 1u, cc, sev, nx);
            if (span == 2u) for (k = 0; k < nn; k++) ch_n[nn + k] = ch_n[k] + 12;
            tot = nn * span;
            if (push && bi < 3u && tg_r(2)) m |= 1u << 14;   /* (the next chord, an eighth early) */
            for (s = 0; s < 16u; s++) {
                uint32_t len;
                if (!((m >> s) & 1u)) continue;
                len = tg_len(m, s, held);
                if (broken) {
                    uint32_t idx = dir == 0u ? ai % tot : dir == 1u ? tot - 1u - ai % tot : dir == 2u ? (ai % (2u * tot - 2u) < tot ? ai % (2u * tot - 2u) : 2u * tot - 2u - ai % (2u * tot - 2u)) : tg_r(tot);
                    tp_add(t, bi * 16u + s, len, (uint32_t)ch_n[idx % tot], TG_V(ai % tot == 0u ? 100u : 84u));
                    ai++;
                } else for (k = 0; k < nn; k++) tp_add(t, bi * 16u + s, len, (uint32_t)(push && s == 14u ? nx[k] : ch_n[k]), TG_V(s % 4u == 0u ? 96u : 86u));
            }
        }
    }
    #undef TG_V
}

/* ---- the tape as a song the engine loops: four tracks and the keys (the melody's instrument), built in tick order */
static void tp_build(uint32_t k)
{
    ev_t *ev = tp_evbuf(k);
    uint32_t n = 0, t, s, i, spb = 44100u * 60u / (tape.bpm ? tape.bpm : 100u);
    song_def_t *d = &tp_song[k];
    const arc_t *A = tp_arc();
    for (t = 0; t < 5u; t++) {
        const trk_t *T = tp_trk(t < 4u ? t : 0u);
        tp_tracks[t] = T->preset;
        ev[n].tick = 0; ev[n].type = 2; ev[n].trk = (uint8_t)t; ev[n].a = 7; ev[n].b = T->vol; n++;
        ev[n].tick = 0; ev[n].type = 2; ev[n].trk = (uint8_t)t; ev[n].a = 10; ev[n].b = t < 4u ? T->pan : 64; n++;
        ev[n].tick = 0; ev[n].type = 2; ev[n].trk = (uint8_t)t; ev[n].a = 91; ev[n].b = T->rev; n++;
        ev[n].tick = 0; ev[n].type = 2; ev[n].trk = (uint8_t)t; ev[n].a = 93; ev[n].b = T->cho; n++;
        {   /* its own effects (the keys: the melody's) */
            static const uint8_t CC[5] = {74, 75, 76, 77, 94};
            uint32_t k2;
            for (k2 = 0; k2 < 5u; k2++) { ev[n].tick = 0; ev[n].type = 2; ev[n].trk = (uint8_t)t; ev[n].a = CC[k2]; ev[n].b = (uint8_t)tp_fx_cc(t < 4u ? t : 0u, CC[k2]); n++; }
        }
    }
    for (s = 0; s <= TP_STEPS; s++) {           /* at each sixteenth: the notes ending, then the notes starting */
        for (t = 0; t < 4u; t++) for (i = 0; i < (*tp_n(t)); i++) {
            const tnote_t *q = &tp_nt(t)[i];
            if ((uint32_t)q->s + q->len == s && n < TP_EVMAX) {
                ev[n].tick = s * TP_STEP - (s == TP_STEPS ? 1u : 0u); ev[n].type = 1; ev[n].trk = (uint8_t)t; ev[n].a = q->p; ev[n].b = 0; n++;
            }
        }
        if (s == TP_STEPS) break;
        for (t = 0; t < 4u; t++) for (i = 0; i < (*tp_n(t)); i++) {
            const tnote_t *q = &tp_nt(t)[i];
            if (q->s == s && n + 2u < TP_EVMAX) { ev[n].tick = s * TP_STEP; ev[n].type = 0; ev[n].trk = (uint8_t)t; ev[n].a = q->p; ev[n].b = q->v; n++; }
        }
    }
    d->name = d->style = STATIONS[tp_piece(0) % NCM].style;
    d->spb = spb; d->spt_q16 = spb * 4096u / 30u;   /* (65536 / 480 = 4096 / 30: no overflow even at 40 bpm) */
    d->end_tick = TP_STEPS * TP_STEP; d->ntr = 5; d->tracks = tp_tracks; d->nev = n; d->ev = ev;
    for (i = 0; i < 4u; i++) {                  /* the bars: the tape's chords, for the keys */
        tp_bars[i].tick = i * B4; tp_bars[i].key = tape.key; tp_bars[i].scale = A->sc;
        tp_bars[i].root = (uint8_t)pc12((int32_t)tape.key + A->pr[i].off); tp_bars[i].mask = chord_mask(tape.key, A->pr[i]);
        tp_bars[i].lead = 1; tp_bars[i].lift = 0;
    }
    tp_meta.lead_trk = 0; tp_meta.lo = (uint8_t)STATIONS[tp_piece(0) % NCM].lo; tp_meta.hi = (uint8_t)STATIONS[tp_piece(0) % NCM].hi;
    tp_meta.nbars = 4; tp_meta.bars = tp_bars; tp_meta.keys_trk = 4;
}
static void tp_play(void)                       /* the tape from the top */
{
    au_hold();
    tp_cur = 0; tp_build(0);
    eng_song_play(&tp_song[0]);
    eng_loop = 1; eng_rate = tp_paused ? 0 : 65536; eng_pitch = 0; eng_drift = 0; eng_wow = 0;
    cur_def = &tp_song[0]; cur_meta = &tp_meta; cur_phrase = 0; eng_keys_trk = 4; eng_mute_trk = -1;
    sg.oct = fdiv((tp_meta.lo + tp_meta.hi) / 2 - 66 + 6, 12);
    au_done = 0; au_mute = 0; tp_dirty = 0;
    apply_mutes();
}
static void tp_poll(void)                       /* a change: built into the other half, swapped in where the tape is */
{
    if (!tp_dirty || eng_song_swap_busy()) return;
    tp_build(tp_cur ^ 1u);
    tp_cur ^= 1u;
    cur_def = &tp_song[tp_cur];
    eng_song_swap(&tp_song[tp_cur], tp_dirty & 0x1Fu);
    tp_dirty = 0;
}
static void tape_new(void)
{
    uint32_t t, x = fm1_ms * 2654435761u + 0x51EDu;
    memset(&tape, 0, sizeof tape);
    tape.magic = TAPE_MAGIC; tape.arc = ARC_MAJOR; tape.key = (uint8_t)((x >> 7) % 12u); tape.env = ENV_SUBURBS;
    tape.bpm = (uint8_t)(44100u * 60u / STATIONS[ST_CM(0)].spb);
    for (t = 0; t < 4u; t++) { tape.st[t] = 0; tape.seed[t] = x + t * 7919u; tp_gen(t); }
}
static void tape_save(void) { au_hold(); (void)slot_save(tp_index % TAPE_N, &tape, sizeof tape); au_mute = 0; }
static void tape_load(void) { if (slot_load(tp_index % TAPE_N, &tape, sizeof tape) != 0 || tape.magic != TAPE_MAGIC) tape_new(); }
static void tape_open(void)                     /* FOUR TRACK, from the title */
{
    tape_load();
    tp_lockt[0] = tp_lockt[1] = tp_lockt[2] = tp_lockt[3] = 1;   /* (every track locked in key, to start) */
    tp_fx_reset(); djf = 0; drv = 0; echo = 128;   /* (each track's effects as its station has them; the drive's own knobs left open) */
    tp_hn[0] = tp_hn[1] = tp_hn[2] = tp_hn[3] = 0; tp_savem = 0;
    tape_on = 1; tape_view = 0; tape_sel = 0; tp_pos = 3; tape_kv[0] = tape_kv[1] = tape_kv[2] = tape_kv[3] = 0; tape_alg = 0; tape_pre = 0;
    tp_mute = 0; tp_paused = 0; tp_menu = 0; au_gain = 230; tp_held = 0;
    tp_play();
    full_redraw = 1;
}
static void tp_leds(uint32_t on);
static void tp_glow_set(uint32_t want);
static void tape_close(void)                    /* back to the title: kept, and the radio on again */
{
    tp_leds(0); tp_glow_set(0);
    tape_save();
    tape_on = 0; tape_drive = 0; tape_view = 0; tp_mute = 0; tp_paused = 0; tp_menu = 0; eng_wow = 0; tp_rec = 0;
    eng_loop = 0; eng_trk_off = 0; eng_rate = 65536;
    play_song(ST_CM(station), PH_NONE);
    full_redraw = 1;
}
static void tp_station(uint32_t t, int32_t d)   /* a track's station: its instrument, and (generated) a new part in its style */
{
    tape.st[t] = (uint8_t)((tape.st[t] + NSTATIONS + (uint32_t)(d > 0 ? 1 : (int32_t)NSTATIONS - 1)) % NSTATIONS);
    tp_gen(t);                                  /* (the generated part follows the station; the loops keep their notes) */
    tp_dirty |= 1u << t | (t == 0u ? 0x10u : 0u);
}

static void tp_switch(int32_t d)                /* TAPE: the next tape (this one kept first) */
{
    tape_save();
    tp_index = (tp_index + TAPE_N + (d > 0 ? 1u : TAPE_N - 1u)) % TAPE_N;
    tape_load();
    tp_hn[0] = tp_hn[1] = tp_hn[2] = tp_hn[3] = 0;   /* (another tape: its own takes) */
    tp_mute = 0;
    tp_play();
}
static void tp_rekey(uint32_t key, uint32_t arc)   /* KEY, MODE: the generated parts written again in it; the loops moved along the scale */
{
    uint32_t old_key = tape.key, old_sc = tp_arc()->sc, t, s, i;
    tape.key = (uint8_t)(key % 12u); tape.arc = (uint8_t)arc;
    for (t = 0; t < 4u; t++) {
        uint8_t keep = tape.slot[t];
        if (!tp_is_kit(t)) for (s = 1; s <= 4u; s++) {
            tape.slot[t] = (uint8_t)s;
            for (i = 0; i < *tp_n(t); i++) {
                int32_t rem, dg = tp_deg_k(tp_nt(t)[i].p, old_key, old_sc, &rem), np = tp_pitch_of(dg) + rem;
                tp_nt(t)[i].p = (uint8_t)(np < 0 ? 0 : np > 127 ? 127 : np);
            }
        }
        tape.slot[t] = keep;
        tp_gen(t);
    }
    tp_dirty |= 0x1Fu;
}

/* ---- the drum machine's rows (TP_DRUM: up with the data) */
static const char *const TP_DRUM_NAME[4] = {"KICK", "SNARE", "HAT", "CLAP"};
static uint32_t tp_drum_row(uint32_t p) { return p == 35u || p == 36u ? 0u : p == 38u || p == 40u || p == 37u ? 1u : p == 42u || p == 44u || p == 46u ? 2u : 3u; }
static int tp_black(uint32_t k) { uint32_t n = (k + 5u) % 12u; return n == 1u || n == 3u || n == 6u || n == 8u || n == 10u; }
static int32_t tp_white_index(uint32_t k)       /* key k's place among the white keys (-1: a black key) */
{
    uint32_t i, w = 0;
    if (tp_black(k)) return -1;
    for (i = 0; i < k; i++) if (!tp_black(i)) w++;
    return (int32_t)w;
}
static void tp_leds(uint32_t on)                /* the drum machine: the white keys show the steps of the row, in the bar */
{
    uint32_t k, want = 0;
    if (on) {
        for (k = 0; k < 27u; k++) {
            int32_t w = tp_white_index(k), i;
            if (w < 0 || w >= 16) continue;
            for (i = 0; i < (int32_t)(*tp_n(TT_DRUM)); i++) {
                const tnote_t *q = &tp_nt(TT_DRUM)[i];
                if (q->s == tp_bar * 16u + (uint32_t)w && tp_drum_row(q->p) == tp_row) { want |= 1u << k; break; }
            }
        }
    }
    if (want == tp_led) return;
    for (k = 0; k < 27u; k++) if (((want ^ tp_led) >> k) & 1u) fm1_led_key(KEY_LED(k), (int)((want >> k) & 1u));
    tp_led = want;
}
static void tp_glow_set(uint32_t want)
{
    uint32_t k;
    if (want == tp_glow) return;
    for (k = 0; k < 27u; k++) if (((want ^ tp_glow) >> k) & 1u) fm1_led_key_glow(KEY_LED(k), (int)((want >> k) & 1u));
    tp_glow = want;
}
static uint32_t tp_keys_trk(void)
{
    uint32_t t = tp_rec ? tp_rec_trk % 4u : tape_sel % 4u;
    if (!tp_rec && !tape_view && (tp_pos < 3u || tp_is_kit(t))) t = TT_MEL;
    return t;
}
static void tp_glow_keys(void)                  /* (each pass, in FOUR TRACK) the keys in key, lit - on every screen, locked or not (not
                                                 * over the drum machine, whose keys show its steps) */
{
    uint32_t k, want = 0, t = tp_keys_trk();
    if (tape_on && !(tape_view && tp_is_kit(tape_sel % 4u)) && !(tp_rec && tp_is_kit(t))) {
        int32_t oct = tape_view ? tp_oct : sg.oct;
        for (k = 0; k < 27u; k++) {
            int32_t p = KEY_LO + (int32_t)k + 12 * oct, rem;
            (void)tp_deg_of(p, &rem);
            if (rem == 0) want |= 1u << k;
        }
    }
    tp_glow_set(want);
}
static int32_t tp_center(uint32_t t)            /* the middle of a track's notes (or its usual place) */
{
    uint32_t i, lo = 127, hi = 0;
    for (i = 0; i < (*tp_n(t)); i++) { if (tp_nt(t)[i].p < lo) lo = tp_nt(t)[i].p; if (tp_nt(t)[i].p > hi) hi = tp_nt(t)[i].p; }
    if (!(*tp_n(t))) return t == TT_BASS ? 43 : t == TT_CHORD ? 60 : 72;
    return (int32_t)(lo + hi) / 2;
}

/* ---- the controls
 * The four tracks: SELECT the track, ALGORITHM its station, PRESETS the tempo, PLAY play/pause, GLO into the
 * track, ENV LFO ARP SEQ mute the melody, bass, chords, drums; KNOB1 a new generated part, KNOB2 what the track plays
 * (generated, or its loop A-D), KNOB3 filter (or drive), KNOB4 echo (or wobble) - EDIT swaps KNOB3 and 4's jobs; SEL
 * every track from this one's station; HOME the menu (the road, the title). The keys play over the tape. */
static void tp_say(const char *s) { (void)put_s(tp_msg, s); tp_msg_t = fm1_ms | 1u; full_redraw = 1; }
static void tp_say_n(const char *s, int32_t v)
{
    char *q = put_s(tp_msg, s);
    if (v < 0) { *q++ = '-'; v = -v; }
    put_u(q, (uint32_t)v);
    tp_msg_t = fm1_ms | 1u; full_redraw = 1;
}
static void tp_take(uint32_t t)                 /* an edit to the generated part: it goes into the first empty loop, and that plays */
{
    uint32_t s, i, n;
    if (tape.slot[t]) return;
    for (s = 0; s < 4u; s++) if (!tape.nu[t][s]) break;
    if (s >= 4u) return;                        /* (all four full: the generated part itself, then) */
    n = tape.ng[t] < TP_USER ? tape.ng[t] : TP_USER;
    for (i = 0; i < n; i++) tape.usr[t][s][i] = tape.gen[t][i];
    tape.nu[t][s] = (uint8_t)n; tape.slot[t] = (uint8_t)(s + 1u);
}
static int32_t tp_center(uint32_t t);
static int32_t tp_white_index(uint32_t k);
static int tp_black(uint32_t k);
static int32_t tp_snap(int32_t p);
#define TP_LOOP (TP_STEPS * TP_STEP)
static uint32_t tp_loop_tick(void) { return eng_tick % TP_LOOP; }
static void tp_rec_note(uint32_t q, uint32_t end)   /* a key let go while recording: its note, onto the sixteenths */
{
    uint32_t t = tp_rec_trk, t0 = tp_rec_t0[q], s, len;
    if (end < t0) end += TP_LOOP;
    s = ((t0 + TP_STEP / 2u) / TP_STEP) % TP_STEPS;
    len = (end - t0 + TP_STEP / 2u) / TP_STEP;
    if (len < 1u || tp_is_kit(t)) len = 1u;
    tp_add(t, s, len, tp_rec_p[q], tp_is_kit(t) ? 104u : 96u);
}
static void tp_rec_stop(void)
{
    uint32_t q, now = tp_loop_tick();
    if (tp_rec == 2u) for (q = 0; q < 27u; q++) if ((tp_rec_held >> q) & 1u) tp_rec_note(q, now);
    for (q = 0; q < 27u; q++) if ((tp_rec_held >> q) & 1u) eng_live((int)tp_rec_trk, tp_rec_p[q], 0);
    if (tp_rec == 2u) tp_dirty |= 1u << tp_rec_trk;
    tp_rec = 0; tp_rec_held = 0;
    full_redraw = 1;
}
static void tp_say(const char *s);
static void tp_rec_arm(uint32_t t)              /* REC: onto the loop the track plays - or, generated, the first empty loop (none: A) */
{
    uint32_t s;
    char w[20], *q;
    if (!tape.slot[t]) {
        for (s = 0; s < 4u; s++) if (!tape.nu[t][s]) break;
        tape.slot[t] = (uint8_t)(s < 4u ? s + 1u : 1u);
        tp_dirty |= 1u << t;
    }
    tp_rec = 1; tp_rec_trk = t; tp_rec_last = tp_loop_tick(); tp_rec_held = 0;
    sg.oct = fdiv(tp_center(t) - 66 + 6, 12);  /* (the keys where the track sits; in a track, its own octave) */
    q = put_s(w, "REC ARMED  "); *q++ = (char)('A' + tape.slot[t] - 1u); *q = 0;
    tp_say(w);
}
static uint32_t tp_rec_pitch(uint32_t q)        /* the note key q records: a drum (the white keys and the black ones each kick, snare, hat, clap), or a pitch */
{
    if (tp_is_kit(tp_rec_trk)) {
        int32_t w = tp_white_index(q);
        uint32_t i, bi = 0;
        if (w >= 0) return TP_DRUM[(uint32_t)w % 4u];
        for (i = 0; i < q; i++) if (tp_black(i)) bi++;
        return TP_DRUM[bi % 4u];
    }
    {   int32_t p = KEY_LO + (int32_t)q + 12 * (tape_view ? tp_oct : sg.oct);
        if (tp_lock) p = tp_snap(p);
        return (uint32_t)(p < 0 ? 0 : p > 127 ? 127 : p);
    }
}
static void tp_pause(uint32_t on);
static void tp_rec_button(uint32_t t)           /* REC, on every screen: armed, or (armed or recording) stopped - it never clears anything */
{
    if (tp_rec) { tp_rec_stop(); tp_say("REC STOPPED"); }
    else { tp_rec_arm(t); if (tp_paused) tp_pause(0); }
}
static void tp_rec_keys(uint32_t pressed)       /* the keys while REC is on: they play the recording track, and from the top they're kept */
{
    uint32_t q, now = tp_loop_tick();
    for (q = 0; q < 27u; q++) {
        if (((tp_rec_held & ~keys_down()) >> q) & 1u) {
            eng_live((int)tp_rec_trk, tp_rec_p[q], 0);
            if (tp_rec == 2u) tp_rec_note(q, now);
            tp_rec_held &= ~(1u << q);
        }
        if ((pressed >> q) & 1u) {
            tp_rec_p[q] = (uint8_t)tp_rec_pitch(q); tp_rec_t0[q] = now; tp_rec_held |= 1u << q;
            eng_live((int)tp_rec_trk, tp_rec_p[q], tp_is_kit(tp_rec_trk) ? 104 : 96);
            if (tp_is_kit(tp_rec_trk)) eng_live((int)tp_rec_trk, tp_rec_p[q], 0);
        }
    }
}
static void tp_pause(uint32_t on)
{
    tp_paused = on;
    eng_rate = on ? 0 : 65536;
    apply_mutes();
    full_redraw = 1;
}
static void tp_mutes(uint32_t b)                /* ENV LFO ARP SEQ: the melody, bass, chords, drums in and out */
{
    uint32_t q;
    for (q = 0; q < 4u; q++) if (b & (1u << TP_MUTE_BTN[q])) { tp_mute ^= 1u << q; apply_mutes(); full_redraw = 1; dash_dirty = 1; }
}
static void tp_knobs(int fx_only)               /* KNOB3, KNOB4: filter and echo, or drive and wobble (EDIT); KNOB1, 2 on the tracks */
{
    uint32_t t = tape_sel % 4u;
    if (tape_kv[2]) {
        int32_t *v = !tp_fxalt ? &tp_flt[t] : &tp_drv[t];   /* (the chosen track's own: the others as they were) */
        if (!tp_fxalt) { *v += tape_kv[2] * 8; if (*v < -127) *v = -127; if (*v > 127) *v = 127; if (*v > -8 && *v < 8) *v = 0; tp_say_n("FILTER ", *v * 100 / 127); }
        else { *v += tape_kv[2] * 8; if (*v < 0) *v = 0; if (*v > 127) *v = 127; tp_say_n("DRIVE ", *v * 100 / 127); }
        tp_fx_send(t);
    }
    if (tape_kv[3]) {
        if (!tp_fxalt) { int32_t *v = &tp_ech[t]; *v += tape_kv[3] * 8; if (*v < 0) *v = 0; if (*v > 255) *v = 255; tp_say_n("ECHO ", *v * 100 / 255); }
        else { int32_t *v = &tp_wbt[t]; *v += tape_kv[3] * 4; if (*v < 0) *v = 0; if (*v > 60) *v = 60; tp_say_n("WOBBLE ", *v * 100 / 60); }
        tp_fx_send(t);
    }
    if (tp_pos < 3u && !tape_view) fx_only = 1;  /* (TAPE, KEY or MODE chosen: KNOB1 and 2 leave the tracks alone) */
    if (!fx_only && tape_kv[0] > 0) {           /* KNOB1 on: a new generated part (once, however far it's turned) - the one before kept */
        uint32_t k;
        if (tp_hn[t] == 8u) { for (k = 0; k < 7u; k++) tp_hist[t][k] = tp_hist[t][k + 1u]; tp_hn[t] = 7u; }
        tp_hist[t][tp_hn[t]++] = tape.seed[t];
        tape.seed[t] = tape.seed[t] * 1103515245u + 12345u + fm1_ms;
        tp_gen(t); tape.slot[t] = 0; tp_dirty |= 1u << t; tp_say("NEW TAKE");
    } else if (!fx_only && tape_kv[0] < 0) {    /* KNOB1 back: the take before (up to eight back) */
        if (tp_hn[t]) { tape.seed[t] = tp_hist[t][--tp_hn[t]]; tp_gen(t); tape.slot[t] = 0; tp_dirty |= 1u << t; tp_say("TAKE BEFORE"); }
        else tp_say("NO EARLIER TAKE");
    }
    if (!fx_only && tape_kv[1]) {               /* KNOB2: what the track plays - generated, or its loop A-D (an empty one: a blank loop) */
        int32_t s = (int32_t)tape.slot[t] + (tape_kv[1] > 0 ? 1 : -1);
        char w[16];
        if (s < 0) s = 4;
        if (s > 4) s = 0;
        tape.slot[t] = (uint8_t)s; tp_dirty |= 1u << t;
        if (s) { char *q = put_s(w, "LOOP "); *q++ = (char)('A' + s - 1); *q = 0; if (!tape.nu[t][s - 1]) put_s(q, " NEW"); tp_say(w); }
        else tp_say("GENERATED");
    }
    tape_kv[0] = tape_kv[1] = tape_kv[2] = tape_kv[3] = 0;
}
static void tape_input(uint32_t b, int32_t e, uint32_t edges)
{
    static uint32_t was;
    uint32_t t = tape_sel % 4u, q, pressed = (keys_down() & ~was) | edges;   /* (the keys just pressed: from what's held, as every platform reports it) */
    int32_t a = e;                              /* (below, a moves and e changes: SELECT moves, ALGORITHM changes - as the title, the shelf
                                                 * and the forks move with SELECT, and the options change with ALGORITHM) */
    e = tape_alg;
    was = keys_down();
    tape_alg = 0;
    if (tape_pre && tape_view) {                /* PRESETS, in a track: this bar copied onto the next (or the one before) - the drums' bar,
                                                 * or the piano roll's, where the cursor is (and the cursor goes with it) */
        uint32_t t1 = tape_sel % 4u, kit1 = tp_is_kit(t1), cb = kit1 ? tp_bar : tp_cursor / 16u;
        uint32_t nb = (cb + (tape_pre > 0 ? 1u : 3u)) % 4u, i, n;
        int32_t j;
        char w[16], *qq;
        tp_take(t1);
        for (j = (int32_t)(*tp_n(t1)) - 1; j >= 0; j--) if (tp_nt(t1)[j].s / 16u == nb) tp_del(t1, (uint32_t)j);
        n = *tp_n(t1);
        for (i = 0; i < n; i++) { tnote_t c = tp_nt(t1)[i]; if (c.s / 16u == cb) tp_add(t1, nb * 16u + c.s % 16u, c.len, c.p, c.v); }
        qq = put_s(w, "BAR "); *qq++ = (char)('1' + cb); qq = put_s(qq, " TO "); *qq++ = (char)('1' + nb); *qq = 0;
        if (kit1) tp_bar = nb; else tp_cursor = nb * 16u + tp_cursor % 16u;
        tp_dirty |= 1u << t1; full_redraw = 1; tp_say(w);
        tape_pre = 0;
    }
    if (tape_pre) {                             /* PRESETS: the tempo */
        int32_t v = (int32_t)tape.bpm + tape_pre * (tape_pre > 1 || tape_pre < -1 ? 4 : 2);   /* (turned briskly: further) */
        if (v < 40) v = 40;
        if (v > 160) v = 160;
        if ((uint32_t)v != tape.bpm) { tape.bpm = (uint8_t)v; tp_dirty |= 0x100u; tp_say_n("TEMPO ", v); }
        tape_pre = 0;
    }
    if (tp_savem) {                             /* SAVE's menu: SELECT (or ALGORITHM) the loop, PLAY, GLO or SAVE to save, HOME back */
        int32_t m = a + e;
        uint32_t ts = tape_sel % 4u;
        if (b & (1u << BTN_OCT_UP)) m++;
        if (b & (1u << BTN_OCT_DOWN)) m--;
        if (m) { tp_save_sel = (tp_save_sel + 4u + (m > 0 ? 1u : 3u)) % 4u; full_redraw = 1; }
        if (b & (1u << BTN_HOME)) { tp_savem = 0; full_redraw = 1; }
        else if (b & ((1u << BTN_PLAY) | (1u << BTN_GLO) | (1u << BTN_SAVE))) {
            uint32_t k = tp_save_sel % 4u, i, n = *tp_n(ts), cut = n > TP_USER;
            static tnote_t cp[TP_GEN];
            char w[24], *q;
            for (i = 0; i < n && i < TP_GEN; i++) cp[i] = tp_nt(ts)[i];   /* (a copy first: the loop may be the one playing) */
            if (cut) {                          /* (a loop holds fewer notes than a take: keep the first ones in time) */
                uint32_t j;
                for (i = 1; i < n; i++) { tnote_t v = cp[i]; j = i; while (j > 0 && cp[j - 1u].s > v.s) { cp[j] = cp[j - 1u]; j--; } cp[j] = v; }
                n = TP_USER;
            }
            for (i = 0; i < n; i++) tape.usr[ts][k][i] = cp[i];
            tape.nu[ts][k] = (uint8_t)n;
            tape.slot[ts] = (uint8_t)(k + 1u); tp_dirty |= 1u << ts;
            q = put_s(w, "SAVED TO LOOP "); *q++ = (char)('A' + k); *q = 0;
            tp_say(cut ? "LOOP FULL: TAKE CUT" : w);
            tp_savem = 0; full_redraw = 1;
        }
        tape_kv[0] = tape_kv[1] = tape_kv[2] = tape_kv[3] = 0;
        return;
    }
    if ((b & (1u << BTN_SAVE)) && !tp_menu && (tape_view || tp_pos >= 3u)) {   /* SAVE: the track as it plays now, into one of its loops */
        uint32_t ts = tape_sel % 4u, k;
        if (tp_rec) tp_rec_stop();
        tp_save_sel = 0;
        for (k = 0; k < 4u; k++) if (!tape.nu[ts][k]) { tp_save_sel = k; break; }   /* (the first empty one, to start) */
        tp_savem = 1; full_redraw = 1;
        tape_kv[0] = tape_kv[1] = tape_kv[2] = tape_kv[3] = 0;
        return;
    }
    if (tp_menu == 2u) {                        /* RESET, asked twice: NO (to start) or YES */
        int32_t m = a + e;
        if (b & (1u << BTN_OCT_UP)) m++;
        if (b & (1u << BTN_OCT_DOWN)) m--;
        if (m) { tp_menu_sel ^= 1u; full_redraw = 1; }
        if (b & (1u << BTN_HOME)) { tp_menu = 1; tp_menu_sel = 2; full_redraw = 1; }
        else if (b & ((1u << BTN_PLAY) | (1u << BTN_GLO))) {
            tp_menu = 0; full_redraw = 1;
            if (tp_menu_sel == 1u) {            /* a fresh tape in this slot: new parts, no loops, the effects and locks as they start */
                uint32_t k;
                if (tp_rec) tp_rec_stop();
                tape_new();
                tp_fx_reset(); tp_mute = 0; tp_pos = 3; tape_sel = 0;
                for (k = 0; k < 4u; k++) { tp_lockt[k] = 1; tp_hn[k] = 0; }
                tape_save();
                tp_play();
                tp_say("A FRESH TAPE");
            }
        }
        tape_kv[0] = tape_kv[1] = tape_kv[2] = tape_kv[3] = 0;
        return;
    }
    if (tp_menu) {                              /* HOME's menu: SELECT (or ALGORITHM) to move, PLAY or GLO to go, HOME back */
        int32_t m = a + e;
        if (b & (1u << BTN_OCT_UP)) m++;
        if (b & (1u << BTN_OCT_DOWN)) m--;
        if (m) { tp_menu_sel = (tp_menu_sel + 4u + (m > 0 ? 1u : 3u)) % 4u; full_redraw = 1; }
        if (b & (1u << BTN_HOME)) { tp_menu = 0; full_redraw = 1; }
        else if (b & ((1u << BTN_PLAY) | (1u << BTN_GLO))) {
            tp_menu = 0; full_redraw = 1;
            if (tp_menu_sel == 1u) { tape_save(); tape_on = 0; tape_drive = 1; tp_paused = 0; run_env = tape.env % NENV; fade_to(A_FREE); }   /* out on the road */
            else if (tp_menu_sel == 2u) { tp_menu = 2; tp_menu_sel = 0; }   /* reset: are you sure? */
            else if (tp_menu_sel == 3u) tape_close();   /* the title */
        }
        tape_kv[0] = tape_kv[1] = tape_kv[2] = tape_kv[3] = 0;
        return;
    }
    tp_mutes(b);
    if (b & (1u << BTN_PLAY)) tp_pause(!tp_paused);   /* PLAY: play / pause */
    if (b & (1u << BTN_EDIT)) { tp_fxalt ^= 1u; tp_say(tp_fxalt ? "K3 DRIVE K4 WOBBLE" : "K3 FILTER K4 ECHO"); }
    if (tape_view == 0u) {                      /* the four tracks */
        tp_knobs(0);
        if (a) { if (tp_rec) tp_rec_stop(); tp_pos = (tp_pos + 7u + (uint32_t)(a > 0 ? 1 : 6)) % 7u; if (tp_pos >= 3u) tape_sel = tp_pos - 3u; full_redraw = 1; }   /* SELECT: TAPE, KEY, MODE, a track */
        if (e) {                                /* ALGORITHM: changes what's chosen */
            if (tp_pos == 0u) tp_switch(e);
            else if (tp_pos == 1u) tp_rekey((uint32_t)((int32_t)tape.key + 12 + (e > 0 ? 1 : -1)) % 12u, tape.arc);
            else if (tp_pos == 2u) tp_rekey(tape.key, tape.arc == ARC_MINOR ? ARC_MAJOR : ARC_MINOR);
            else tp_station(t, e);
            full_redraw = 1;
        }
        if (b & (1u << BTN_OCT_UP)) { if (sg.oct < 2) sg.oct++; }
        if (b & (1u << BTN_OCT_DOWN)) { if (sg.oct > -2) sg.oct--; }
        if (b & (1u << BTN_SEL)) {              /* SEL: the whole radio - every track from this one's station */
            for (q = 0; q < 4u; q++) if (q != t) { tape.st[q] = tape.st[t]; tp_gen(q); }
            tp_dirty |= 0x1Fu; tp_say("WHOLE RADIO");
        }
        if ((b & (1u << BTN_REC)) && tp_pos >= 3u) tp_rec_button(t);   /* REC: armed (or stopped) */
        if (tp_rec) tp_rec_keys(pressed);       /* recording: the keys play the track, and (from the top) go into its loop */
        else for (q = 0; q < 27u; q++) {      /* the keys: the melody's instrument, to play over the tape */
            if (((tp_held & ~keys_down()) >> q) & 1u) { eng_live(4, tp_note_of[q], 0); tp_held &= ~(1u << q); }
            if ((pressed >> q) & 1u) { int32_t p = KEY_LO + (int32_t)q + 12 * sg.oct; if (tp_lock) p = tp_snap(p); tp_note_of[q] = (uint8_t)p; tp_held |= 1u << q; eng_live(4, p, 96); }
        }
        if ((b & (1u << BTN_GLO)) && tp_pos >= 3u) {   /* GLO: into the track (a recording goes on, in there) */
            for (q = 0; q < 27u; q++) if ((tp_held >> q) & 1u) eng_live(4, tp_note_of[q], 0);
            tape_view = 1; tp_cursor = 0; tp_bar = 0; tp_row = 0; tp_added = 0; tp_held = 0;
            tp_oct = fdiv(tp_center(t) - 66 + 6, 12);
            full_redraw = 1;
        }
        if (b & (1u << BTN_HOME)) { if (tp_rec) tp_rec_stop(); tp_menu = 1; tp_menu_sel = 0; full_redraw = 1; }   /* HOME: the menu */
        return;
    }
    /* in a track: SELECT moves (the cursor; the drums' bar), ALGORITHM the station, PRESETS the length (the drums: a bar
     * copied on); GLO or HOME back to the four tracks */
    if (tape_kv[1] && !tp_is_kit(t)) {          /* KNOB2, in the piano roll: the note's length */
        static const uint8_t LEN[8] = {1, 2, 3, 4, 6, 8, 12, 16};
        int32_t i = 0;
        while (i < 7 && LEN[i] < tp_len) i++;
        i += tape_kv[1] > 0 ? 1 : -1;
        if (i < 0) i = 0;
        if (i > 7) i = 7;
        tp_len = LEN[i]; full_redraw = 1;
    }
    tp_knobs(1);
    if (b & ((1u << BTN_HOME) | (1u << BTN_GLO))) { tape_view = 0; tp_leds(0); full_redraw = 1; return; }
    if (b & (1u << BTN_REC)) tp_rec_button(t);   /* REC: recording, here too */
    if (tp_rec) { tp_rec_keys(pressed); pressed = 0; }   /* (recording: the keys play into the loop, not onto the cursor) */
    if (tp_is_kit(t)) {                         /* the drum machine: the white keys the steps, the first four black keys the rows */
        uint32_t bi = 0;
        if (b & (1u << BTN_OCT_UP)) a++;
        if (b & (1u << BTN_OCT_DOWN)) a--;
        if (a) { tp_bar = (tp_bar + 4u + (uint32_t)(a > 0 ? 1 : 3)) % 4u; full_redraw = 1; }
        if (e) { tp_station(t, e); full_redraw = 1; if (!tp_is_kit(t)) return; }   /* ALGORITHM: the station (no kit: the piano roll, next pass) */
        for (q = 0; q < 27u; q++) {
            int32_t w = tp_white_index(q), i, found = -1;
            uint32_t s;
            if (w < 0) {                        /* a black key: the first four choose a row, and play it */
                if (((pressed >> q) & 1u) && bi < 4u) { tp_row = bi; eng_live(TT_DRUM, TP_DRUM[tp_row], 100); eng_live(TT_DRUM, TP_DRUM[tp_row], 0); full_redraw = 1; }
                bi++;
                continue;
            }
            if (!((pressed >> q) & 1u) || w >= 16) continue;
            tp_take(TT_DRUM);
            s = tp_bar * 16u + (uint32_t)w;
            for (i = 0; i < (int32_t)(*tp_n(TT_DRUM)); i++) if (tp_nt(TT_DRUM)[i].s == s && tp_drum_row(tp_nt(TT_DRUM)[i].p) == tp_row) { found = i; break; }
            if (found >= 0) {
                while (found >= 0) {
                    tp_del(TT_DRUM, (uint32_t)found); found = -1;
                    for (i = 0; i < (int32_t)(*tp_n(TT_DRUM)); i++) if (tp_nt(TT_DRUM)[i].s == s && tp_drum_row(tp_nt(TT_DRUM)[i].p) == tp_row) { found = i; break; }
                }
            } else { tp_add(TT_DRUM, s, 1, TP_DRUM[tp_row], tp_row == 2u ? 80u : 104u); eng_live(TT_DRUM, TP_DRUM[tp_row], 100); eng_live(TT_DRUM, TP_DRUM[tp_row], 0); }
            tp_dirty |= 1u << TT_DRUM; full_redraw = 1;
        }
        tp_leds(1);
        return;
    }
    /* the piano roll: a key adds (or takes away) its note at the cursor; OCT the keys' octave */
    if (b & (1u << BTN_OCT_UP)) { if (tp_oct < 2) tp_oct++; full_redraw = 1; }
    if (b & (1u << BTN_OCT_DOWN)) { if (tp_oct > -3) tp_oct--; full_redraw = 1; }
    if (a) { tp_cursor = (tp_cursor + TP_STEPS * 4u + (uint32_t)a) % TP_STEPS; full_redraw = 1; }
    if (e) { tp_station(t, e); full_redraw = 1; }   /* ALGORITHM: the track's station (its instrument) */
    if (b & (1u << BTN_FX)) {                   /* FX: a blank - what starts here cleared, and on by the length */
        int32_t i;
        tp_take(t);
        for (i = (int32_t)(*tp_n(t)) - 1; i >= 0; i--) if (tp_nt(t)[i].s == tp_cursor) tp_del(t, (uint32_t)i);
        tp_cursor = (tp_cursor + tp_len) % TP_STEPS; tp_dirty |= 1u << t; full_redraw = 1;
    }
    if (b & (1u << BTN_SEL)) { tp_lockt[t] ^= 1u; tp_say(tp_lockt[t] ? "IN KEY: LOCKED" : "IN KEY: OFF"); }   /* SEL: this track's in-key lock */
    for (q = 0; q < 27u; q++) {
        if (((tp_held & ~keys_down()) >> q) & 1u) { eng_live((int)t, tp_note_of[q], 0); tp_held &= ~(1u << q); }
        if ((pressed >> q) & 1u) {
            int32_t p = KEY_LO + (int32_t)q + 12 * tp_oct, i, found = -1;
            if (tp_lock) p = tp_snap(p);         /* (locked: the nearest note in key) */
            if (p < 24 || p > 108) continue;
            tp_take(t);
            for (i = 0; i < (int32_t)(*tp_n(t)); i++) if (tp_nt(t)[i].s == tp_cursor && tp_nt(t)[i].p == (uint32_t)p) { found = i; break; }
            if (found >= 0) tp_del(t, (uint32_t)found);
            else { tp_add(t, tp_cursor, tp_len, (uint32_t)p, 96); tp_added = 1; }
            tp_note_of[q] = (uint8_t)p; tp_held |= 1u << q;
            eng_live((int)t, p, 96);
            tp_dirty |= 1u << t; full_redraw = 1;
        }
    }
    if (tp_added && !keys_down() && !tp_rec) { tp_cursor = (tp_cursor + tp_len) % TP_STEPS; tp_added = 0; full_redraw = 1; }   /* (all let go: on past it) */
}
static void tape_tick(void)                     /* each pass: changes into the engine; the reels turning */
{
    static uint32_t last;
    uint32_t ph;
    if (tp_dirty & 0x100u) tp_dirty |= 1u;      /* (the tempo: a rebuild) */
    if (tp_msg_t && (int32_t)(fm1_ms - tp_msg_t) >= 1600) { tp_msg_t = 0; full_redraw = 1; }
    tp_glow_keys();
    if (tp_rec) {
        uint32_t now = tp_loop_tick();
        if (now < tp_rec_last) {                /* (round again) */
            if (tp_rec == 1u) { uint32_t q; tp_rec = 2u; for (q = 0; q < 27u; q++) tp_rec_t0[q] = 0; full_redraw = 1; }
            else { tp_rec_stop(); tp_say("RECORDED"); }
        }
        tp_rec_last = now;
    }
    tp_poll();
    ph = (eng_tick % (TP_STEPS * TP_STEP)) / (TP_STEP / 2u);
    if (tape_on && ph != last) { last = ph; full_redraw = 1; }
}

/* ---- the pictures */
static const uint16_t TP_COL[4] = {RGB(122, 148, 150), RGB(44, 102, 100), RGB(196, 160, 82), RGB(190, 100, 72)};
#define TP_PAPER RGB(239, 230, 208)
#define TP_CREAM RGB(246, 238, 220)
#define TP_TEAL RGB(40, 100, 104)
#define TP_INK RGB(38, 33, 28)
#define TP_SUB RGB(94, 85, 75)
#define TP_CORAL RGB(238, 122, 94)
static const int8_t TP_COS[24] = {100, 97, 87, 71, 50, 26, 0, -26, -50, -71, -87, -97, -100, -97, -87, -71, -50, -26, 0, 26, 50, 71, 87, 97};
static void tp_ring(int32_t cx, int32_t cy, int32_t r, int32_t th, uint16_t c, int32_t oy)
{
    int32_t dy, ri = r - th;
    for (dy = -r; dy <= r; dy++) {
        int32_t ho = (int32_t)isqrt32((uint32_t)(r * r - dy * dy));
        if (dy > -ri && dy < ri) {
            int32_t hi = (int32_t)isqrt32((uint32_t)(ri * ri - dy * dy));
            cv_rect(cx - ho, cy + dy + oy, ho - hi, 1, c); cv_rect(cx + hi + 1, cy + dy + oy, ho - hi, 1, c);
        } else cv_rect(cx - ho, cy + dy + oy, 2 * ho + 1, 1, c);
    }
}
static void tp_reel(int32_t cx, int32_t cy, int32_t r, uint32_t ang, uint16_t c, int32_t oy)
{
    uint32_t k;
    tp_ring(cx, cy, r, r > 9 ? 3 : 2, c, oy);
    for (k = 0; k < 3u; k++) {
        uint32_t a = (ang + k * 8u) % 24u, s = (a + 18u) % 24u;
        int32_t x = cx + TP_COS[a] * r * 48 / 10000, y = cy + TP_COS[s] * r * 48 / 10000;
        cv_disc(x, y, r > 9 ? 2 : 1, 999, c, oy);
    }
}
static uint32_t tp_step_now(void) { return (eng_tick % (TP_STEPS * TP_STEP)) / TP_STEP; }
static uint32_t tp_ang(uint32_t t)              /* a reel's turn: one round a beat (stopped when muted) */
{
    if (((tp_mute >> t) & 1u) || tp_paused) return t * 5u;
    return ((eng_tick % CM_PPQ) * 24u / CM_PPQ + t * 5u) % 24u;
}
static void tp_strip(uint32_t t, int32_t x0, int32_t y0, int32_t w, int32_t h, uint16_t lit, uint16_t dim, int32_t oy)
{
    uint32_t i, ph = tp_step_now();
    int32_t lo = 127, hi = 0, px;
    int kit = tp_is_kit(t);
    for (i = 0; i < (*tp_n(t)); i++) { if (tp_nt(t)[i].p < lo) lo = tp_nt(t)[i].p; if (tp_nt(t)[i].p > hi) hi = tp_nt(t)[i].p; }
    if (hi - lo < 8) { lo -= 4; hi += 4; }
    for (i = 0; i < (*tp_n(t)); i++) {
        const tnote_t *q = &tp_nt(t)[i];
        int32_t x = x0 + q->s * w / (int32_t)TP_STEPS, xe = x0 + (q->s + q->len) * w / (int32_t)TP_STEPS - 1, y;
        uint16_t c = q->s <= ph ? lit : dim;
        if (kit) { y = y0 + (int32_t)tp_drum_row(q->p) * h / 4; cv_rect(x, y + oy, 2, 2, c); }
        else { y = y0 + h - 2 - (q->p - lo) * (h - 2) / (hi - lo); cv_rect(x, y + oy, xe > x ? xe - x + 1 : 1, 2, c); }
    }
    px = x0 + (int32_t)ph * w / (int32_t)TP_STEPS;
    cv_rect(px, y0 - 1 + oy, 1, h + 2, TP_CREAM);
}
static int tp_kick_now(void)                    /* (the drums tile catching the kick) */
{
    uint32_t i, ph = tp_step_now();
    if (!tp_is_kit(TT_DRUM) || ((tp_mute >> TT_DRUM) & 1u) || tp_paused) return 0;
    for (i = 0; i < (*tp_n(TT_DRUM)); i++) if (tp_nt(TT_DRUM)[i].s == ph && tp_drum_row(tp_nt(TT_DRUM)[i].p) == 0u) return 1;
    return 0;
}
static void tp_tile(uint32_t t, int32_t x, int32_t y, int32_t oy)
{
    const int32_t w = 109, h = 84;
    int muted = (int)((tp_mute >> t) & 1u);
    uint16_t bg = TP_COL[t], cr = TP_CREAM;
    if (muted) { bg = mix565(bg, TP_PAPER, 150); cr = mix565(TP_CREAM, bg, 60); }
    else if (t == TT_DRUM && tp_kick_now()) bg = mix565(bg, TP_CREAM, 30);
    if (tp_rec && t == tp_rec_trk) cv_rect(x - 3, y - 3 + oy, w + 6, h + 6, TP_CORAL);
    else if (t == tape_sel % 4u && tp_pos >= 3u) cv_rect(x - 3, y - 3 + oy, w + 6, h + 6, TP_INK);
    cv_rect(x, y + oy, w, h, bg);
    cv_tmix(x + 6, y + 3 + oy, &FONT_Q, TT_NAME[t], cr, 256);
    cv_text(x + 7, y + 30 + oy, &FONT_S, ST_NAME[tape.st[t] % NSTATIONS], mix565(cr, bg, 30));
    {   char w[12], *q;
        if (tape.slot[t]) { q = put_s(w, "LOOP "); *q++ = (char)('A' + tape.slot[t] - 1u); *q = 0; } else put_s(w, "GENERATED");
        cv_text(x + 7, y + 44 + oy, &FONT_S, w, mix565(cr, bg, 128));
    }
    tp_reel(x + w - 17, y + 15, 11, tp_ang(t), cr, oy);
    tp_strip(t, x + 7, y + 64, w - 14, 15, cr, mix565(cr, bg, 140), oy);
}
static const char *const NOTE_NM[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
static void tape_main_draw(uint32_t y0, int32_t ox)
{
    int32_t oy = -(int32_t)y0;
    char s[32], *q;
    (void)ox;
    cv_rect(0, oy, 240, 240, TP_PAPER);
    if (y0 < 30u) {
        cv_tmix(8, 3 + oy, &FONT_Q, "FOUR TRACK", TP_TEAL, 256);
        {   /* TAPE, KEY, MODE, on the right: SELECT chooses them as it does the tracks, ALGORITHM changes them; the one chosen underlined */
            int32_t x[3], w[3], k;
            const char *mode = tp_arc()->sc == SC_MAJOR ? "major" : "minor";
            q = put_s(s, "Tape 0"); *q++ = (char)('1' + tp_index % TAPE_N); *q = 0;
            w[0] = (int32_t)text_w(&FONT_T, s); w[1] = (int32_t)text_w(&FONT_T, NOTE_NM[tape.key % 12u]); w[2] = (int32_t)text_w(&FONT_T, mode);
            x[2] = 232 - w[2]; x[1] = x[2] - 5 - w[1]; x[0] = x[1] - 12 - w[0];
            cv_tmix(x[0], 5 + oy, &FONT_T, s, tp_pos == 0u ? TP_TEAL : TP_SUB, 256);
            cv_tmix(x[1], 5 + oy, &FONT_T, NOTE_NM[tape.key % 12u], tp_pos == 1u ? TP_TEAL : TP_SUB, 256);
            cv_tmix(x[2], 5 + oy, &FONT_T, mode, tp_pos == 2u ? TP_TEAL : TP_SUB, 256);
            for (k = 0; k < 3; k++) if (tp_pos == (uint32_t)k) cv_rect(x[k], 22 + oy, w[k], 2, TP_TEAL);
        }
    }
    if (y0 + 20u > 27u && y0 < 116u) { tp_tile(TT_MEL, 8, 30, oy); tp_tile(TT_BASS, 123, 30, oy); }
    if (y0 + 20u > 115u && y0 < 204u) { tp_tile(TT_CHORD, 8, 118, oy); tp_tile(TT_DRUM, 123, 118, oy); }
    if (y0 + 20u > 205u) {                      /* the help: what does what (a word over it for a moment; REC's state in red) */
        uint16_t c1 = TP_TEAL;
        const char *l1 = "GLO OPEN  REC RECORD";
        if (tp_rec == 1u) { l1 = "REC: FROM THE TOP"; c1 = TP_CORAL; }
        else if (tp_rec == 2u) { l1 = "RECORDING"; c1 = TP_CORAL; }
        if (tp_msg_t) { l1 = tp_msg; c1 = TP_TEAL; }
        cv_text(6, 207 + oy, &FONT_S, l1, c1);
        if (tp_rec == 2u) {                     /* (the pass: four boxes, the bar it's on lit) */
            uint32_t k, bar = tp_step_now() / 16u;
            for (k = 0; k < 4u; k++) cv_rect(94 + (int32_t)k * 10, 211 + oy, 8, k <= bar ? 6 : 1, TP_CORAL);
        }
        if (tp_paused) put_s(s, "PAUSED"); else { q = put_u(s, tape.bpm); put_s(q, " BPM"); }
        cv_text(234 - (int32_t)text_w(&FONT_S, s), 207 + oy, &FONT_S, s, tp_paused ? TP_CORAL : TP_TEAL);
        cv_text(6, 223 + oy, &FONT_S, tp_fxalt ? "K1 NEW K2 LOOP K3 DRV K4 WOB" : "K1 NEW K2 LOOP K3 FLT K4 ECHO", TP_SUB);
    }
}
static void tape_track_draw(uint32_t y0, int32_t ox)
{
    int32_t oy = -(int32_t)y0, i, k;
    uint32_t t = tape_sel % 4u, ph = tp_step_now();
    uint16_t bg = TP_COL[t], cr = TP_CREAM, dim = mix565(TP_CREAM, bg, 140);
    char s[40], *q;
    (void)ox;
    cv_rect(0, oy, 240, 240, bg);
    if (y0 < 48u) {
        cv_tmix(9, 3 + oy, &FONT_P, TT_NAME[t], cr, 256);
        q = put_s(s, ST_NAME[tape.st[t] % NSTATIONS]); q = put_s(q, "  "); put_s(q, TP_INST[tape.st[t] % NSTATIONS][t]);
        cv_text(10, 31 + oy, &FONT_S, s, mix565(cr, bg, 30));
        if (tape.slot[t]) { char w[4]; w[0] = (char)('A' + tape.slot[t] - 1u); w[1] = 0; cv_tmix(186, 3 + oy, &FONT_P, w, cr, 256); }
        tp_reel(216, 18, 12, tp_ang(t), cr, oy);
    }
    if (tp_is_kit(t)) {                         /* the drum machine */
        const int32_t gx = 56, gy = 64;
        if (y0 + 20u > 50u && y0 < 72u) {
            for (k = 0; k < 4; k++) {            /* the four bars: the one open framed, the playhead's lit */
                int32_t x = 10 + k * 56;
                cv_rect(x, 50 + oy, 52, 1, (uint32_t)k == tp_bar ? cr : dim); cv_rect(x, 56 + oy, 52, 1, (uint32_t)k == tp_bar ? cr : dim);
                if ((uint32_t)k == ph / 16u) cv_rect(x + (int32_t)(ph % 16u) * 52 / 16, 51 + oy, 3, 5, cr);
            }
        }
        for (i = 0; i < 4; i++) {
            int32_t y = gy + i * 34;
            if (y0 + 20u <= (uint32_t)y || y0 >= (uint32_t)(y + 24)) continue;
            if ((uint32_t)i == tp_row) cv_rect(4, y + 1 + oy, 50, 20, mix565(bg, TP_INK, 50));
            cv_text(9, y + 3 + oy, &FONT_S, TP_DRUM_NAME[i], cr);
            for (k = 0; k < 16; k++) {
                int32_t cx = gx + k * 11 + (k / 4) * 2 + 4, cy = y + 11, j, on = 0;
                uint32_t st = tp_bar * 16u + (uint32_t)k;
                for (j = 0; j < (int32_t)(*tp_n(TT_DRUM)); j++) if (tp_nt(TT_DRUM)[j].s == st && tp_drum_row(tp_nt(TT_DRUM)[j].p) == (uint32_t)i) { on = 1; break; }
                if (on) cv_disc(cx, cy, 4, 999, cr, oy);
                else tp_ring(cx, cy, 4, 1, dim, oy);
                if (st == ph) cv_rect(cx - 1, cy + 7 + oy, 3, 2, cr);
            }
        }
        if (y0 + 20u > 205u) {
            q = put_s(s, "BAR "); q = put_u(q, tp_bar + 1u); put_s(q, " OF 4");
            cv_text(9, 205 + oy, &FONT_S, s, cr);
            cv_text(9, 222 + oy, &FONT_S, tp_msg_t ? tp_msg : tp_rec == 1u ? "REC: FROM THE TOP" : tp_rec == 2u ? "RECORDING" : tp_paused ? "PAUSED" : "PRESETS: COPY THE BAR ON",
                    (tp_rec || tp_paused) && !tp_msg_t ? TP_CORAL : dim);
        }
        return;
    }
    {   /* the piano roll: the bar with the cursor, twelve notes of the scale around the keys' octave */
        const int32_t gx = 34, gy = 76, cw = 12, rh = 10;
        int32_t rows[12], rem, base = tp_deg_of(KEY_LO + 12 * tp_oct + 4, &rem), r;
        uint32_t bar = tp_cursor / 16u;
        for (r = 0; r < 12; r++) rows[r] = tp_pitch_of(base + r);
        if (y0 + 20u > 50u && y0 < 72u) {
            for (k = 0; k < 4; k++) {
                int32_t x = 10 + k * 56;
                uint16_t c = (uint32_t)k == bar ? cr : dim;
                cv_rect(x, 51 + oy, 52, 1, c); cv_rect(x, 67 + oy, 52, 1, c); cv_rect(x, 51 + oy, 1, 17, c); cv_rect(x + 51, 51 + oy, 1, 17, c);
            }
            tp_strip(t, 12, 53, 220, 13, cr, dim, oy);
        }
        if (y0 + 20u > (uint32_t)gy - 4u && y0 < (uint32_t)(gy + 12 * rh + 4)) {
            for (r = 0; r < 12; r++) {
                int32_t y = gy + (11 - r) * rh;
                if (pc12(rows[r] - (int32_t)tape.key) == 0) cv_rect(gx, y + oy, 16 * cw, rh, mix565(bg, TP_INK, 30));
                if (pc12(rows[r] - (int32_t)tape.key) == 0 || r == 11) cv_text(10, y - 3 + oy, &FONT_S, NOTE_NM[pc12(rows[r])], pc12(rows[r] - (int32_t)tape.key) == 0 ? cr : dim);
            }
            for (k = 0; k <= 16; k++) cv_rect(gx + k * cw, gy + oy, 1, 12 * rh, mix565(bg, TP_CREAM, k % 4 == 0 ? 90 : 30));
            {   /* the cursor: a cap over its column and a foot, as long as a note would be */
                int32_t c0 = (int32_t)(tp_cursor % 16u), c1 = c0 + (int32_t)tp_len;
                if (c1 > 16) c1 = 16;
                cv_rect(gx + c0 * cw, gy - 3 + oy, (c1 - c0) * cw + 1, 2, cr);
                cv_rect(gx + c0 * cw, gy + 12 * rh + 1 + oy, (c1 - c0) * cw + 1, 2, cr);
            }
            for (i = 0; i < (int32_t)(*tp_n(t)); i++) {
                const tnote_t *n = &tp_nt(t)[i];
                int32_t s0 = (int32_t)n->s - (int32_t)bar * 16, s1 = s0 + n->len, y, rr = -1;
                if (s1 <= 0 || s0 >= 16) continue;
                if (s0 < 0) s0 = 0;
                if (s1 > 16) s1 = 16;
                for (r = 0; r < 12; r++) if (rows[r] == (int32_t)n->p) rr = r;
                if (rr < 0) { rr = (int32_t)n->p < rows[0] ? 0 : (int32_t)n->p > rows[11] ? 11 : -1;
                    if (rr < 0) for (r = 0; r < 12; r++) if (rows[r] <= (int32_t)n->p) rr = r; }
                y = gy + (11 - rr) * rh;
                cv_rect(gx + s0 * cw + 1, y + 1 + oy, (s1 - s0) * cw - 1, rh - 2, ((int32_t)n->p == rows[rr]) ? cr : dim);
            }
            if (ph / 16u == bar) cv_rect(gx + (int32_t)(ph % 16u) * cw, gy - 3 + oy, 2, 12 * rh + 6, TP_CORAL);   /* the playhead */
        }
        if (y0 + 20u > 205u) {
            {   static const char *const LN[17] = {"", "1/16", "1/8", "3/16", "1/4", "", "3/8", "", "1/2", "", "", "", "3/4", "", "", "", "BAR"};
                q = put_s(s, "BAR "); q = put_u(q, bar + 1u); q = put_s(q, "  LEN "); put_s(q, LN[tp_len % 17u]);
                cv_text(9, 205 + oy, &FONT_S, s, cr);
                cv_text(231 - (int32_t)text_w(&FONT_S, tp_lock ? "IN KEY" : "FREE"), 205 + oy, &FONT_S, tp_lock ? "IN KEY" : "FREE", tp_lock ? cr : dim);
            }
            cv_text(9, 222 + oy, &FONT_S, tp_msg_t ? tp_msg : tp_rec == 1u ? "REC: FROM THE TOP" : tp_rec == 2u ? "RECORDING" : tp_paused ? "PAUSED" : "K2 LEN  PRESETS COPY BAR",
                    (tp_rec || tp_paused) && !tp_msg_t ? TP_CORAL : dim);
        }
    }
}
static void tape_draw(uint32_t y0, int32_t ox)
{
    if (tape_view) tape_track_draw(y0, ox); else tape_main_draw(y0, ox);
    if (tp_savem && y0 + 20u > 62u && y0 < 178u) {   /* SAVE's menu: the four loops, the used ones marked */
        int32_t oy = -(int32_t)y0, k;
        uint32_t ts = tape_sel % 4u;
        cv_rect(30, 64 + oy, 180, 112, TP_INK);
        cv_rect(32, 66 + oy, 176, 108, TP_PAPER);
        cv_text(40, 70 + oy, &FONT_S, "SAVE TO", TP_SUB);
        for (k = 0; k < 4; k++) {
            char w[20], *q = put_s(w, "LOOP ");
            uint16_t c = (uint32_t)k == tp_save_sel ? TP_TEAL : TP_SUB;
            *q++ = (char)('A' + k); *q = 0;
            if (tape.nu[ts][k]) put_s(q, " (USED)");
            if ((uint32_t)k == tp_save_sel) cv_text(40, 90 + k * 20 + oy, &FONT_S, ">", c);
            cv_text(54, 90 + k * 20 + oy, &FONT_S, w, c);
        }
    }
    if (tp_menu == 1u && y0 + 20u > 72u && y0 < 168u) {   /* HOME's menu */
        static const char *const M[4] = {"BACK TO THE TAPE", "TAKE IT TO THE ROAD", "RESET THE TAPE", "TITLE"};
        int32_t oy = -(int32_t)y0, k;
        cv_rect(30, 72 + oy, 180, 94, TP_INK);
        cv_rect(32, 74 + oy, 176, 90, TP_PAPER);
        for (k = 0; k < 4; k++) {
            uint16_t c = (uint32_t)k == tp_menu_sel ? TP_TEAL : TP_SUB;
            if ((uint32_t)k == tp_menu_sel) cv_text(40, 80 + k * 20 + oy, &FONT_S, ">", c);
            cv_text(54, 80 + k * 20 + oy, &FONT_S, M[k], c);
        }
    }
    if (tp_menu == 2u && y0 + 20u > 72u && y0 < 168u) {   /* RESET: sure? */
        static const char *const M[2] = {"NO, KEEP IT", "YES, START AGAIN"};
        int32_t oy = -(int32_t)y0, k;
        char w[24], *q = put_s(w, "RESET TAPE 0");
        *q++ = (char)('1' + tp_index % TAPE_N); put_s(q, "?");
        cv_rect(30, 72 + oy, 180, 94, TP_INK);
        cv_rect(32, 74 + oy, 176, 90, TP_PAPER);
        cv_text(40, 80 + oy, &FONT_S, w, TP_CORAL);
        cv_text(40, 98 + oy, &FONT_S, "LOOPS WILL BE LOST", TP_SUB);
        for (k = 0; k < 2; k++) {
            uint16_t c = (uint32_t)k == tp_menu_sel ? TP_TEAL : TP_SUB;
            if ((uint32_t)k == tp_menu_sel) cv_text(40, 122 + k * 20 + oy, &FONT_S, ">", c);
            cv_text(54, 122 + k * 20 + oy, &FONT_S, M[k], c);
        }
    }
}
static void tp_btn_leds(void)                   /* the buttons that do something here, lit: the mutes (lit = playing), GLO, PLAY */
{
    uint32_t q;
    for (q = 0; q < 4u; q++) fm1_led_key(TP_MUTE_BTN[q], !((tp_mute >> q) & 1u));
    fm1_led_key(BTN_GLO, tape_on != 0u);
    fm1_led_key(BTN_PLAY, !tp_paused);
    fm1_led_key(BTN_FX, 0);
}

static uint32_t tp_mute_mask(void)              /* the tape's tracks silenced: the drive's mute buttons (GLO, ENV, LFO, SEQ) */
{
    uint32_t t, off = 0;
    for (t = 0; t < 4u; t++) if (((tp_mute >> t) & 1u) || tp_paused) off |= 1u << t;
    return off;
}
static void tp_dash(int32_t oy)                 /* on the road: the radio's display shows the tape - four lights in the tracks' colours, the bar */
{
    char s[12], *q;
    uint32_t t, bar = tp_step_now() / 16u;
    {   char nm[8] = "TAPE 01"; nm[6] = (char)('1' + tp_index % TAPE_N); cv_text(111, 178 + oy, &FONT_S, nm, C_VFD); }
    q = put_u(s, tape.bpm); (void)q;
    seven(176, 195 + oy, 9, s, C_VFD);
    for (t = 0; t < 4u; t++) {
        uint16_t c = (tp_mute >> t) & 1u ? RGB(40, 60, 64) : TP_COL[t];
        cv_rect(112 + (int32_t)t * 12, 196 + oy, 9, 6, c);
    }
    for (t = 0; t < 4u; t++) cv_rect(112 + (int32_t)t * 12, 203 + oy, 9, 1, t <= bar ? C_VFD : RGB(30, 60, 62));
}
