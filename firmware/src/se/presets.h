/* Instruments, drum kits and mix styles. (At most two oscillators a voice: thick enough, and half the cost of three.) A MIDI track named "role:<preset>" plays <preset>; a song's
 * "style:<name>" text event picks the master effects. Add a style of music = add presets here.
 *
 * Time codes (a, d, r, fd, pd, idx_d, glide...): T = 2^(code/8) ms.  24=8ms 40=32ms 48=64ms 56=128ms
 * 64=256ms 72=512ms 80=1s 88=2s 96=4s.  Levels 0..255.  cut: filter cutoff as a MIDI note (127 = open). */

enum { K_SUB, K_FM, K_ORGAN, K_PLUCK, K_KIT };
enum { W_SAW, W_SQR, W_TRI, W_SINE };
enum { CAB_NONE, CAB_GTR, CAB_BODY, CAB_LP, CAB_AMP };

typedef struct {
    const char *name;
    uint8_t kind;
    /* subtractive */
    uint8_t wave, nosc, detune, sub;            /* detune: 1/16 semitone spread; sub: sine an octave down */
    uint8_t a, d, s, r;
    uint8_t cut, res; int8_t fenv; uint8_t fd, ktrk, velcut;
    uint8_t vrate, vdepth, vdelay;              /* vibrato: 0.1 Hz, 1/16 st, time code */
    int8_t penv; uint8_t pd;                    /* pitch envelope: semitones, time code */
    uint8_t level, bendr, mono, glide;
    /* FM (2 pairs on one carrier) */
    uint8_t ratio, idx, idx_end, idx_d, ratio2, idx2, idx2_d, mix2;   /* ratios Q4 (16 = 1.0), index /16 */
    uint8_t trem_rate, trem_depth;
    /* organ */
    uint8_t db[4], perc, click;                 /* drawbars 16' 8' 4' 2 2/3' */
    /* plucked string */
    uint8_t bright, damp, stiff, pick, mute;
    uint8_t shape, pickup;                      /* plectrum: 0 noise burst .. 255 smooth; pickup tap (0 off, ~40 bridge, ~110 neck) */
    /* track insert */
    uint8_t drive, cab, cabcut;
    /* drum kit */
    uint8_t kit;
} preset_t;

typedef struct {
    uint16_t k_f0, k_f1; uint8_t k_pd, k_ad, k_click, k_drive, k_lvl;     /* kick: Hz start/end */
    uint16_t s_tone; uint8_t s_td, s_nd, s_lo, s_hi, s_noise, s_gate, s_lvl, brush;
    uint8_t h_cd, h_od, h_hp, h_lvl;
    uint8_t c_d, c_lvl;
    uint8_t cr_d, cr_lvl;
    uint8_t t_d, t_lvl;
    uint8_t t_sweep;                            /* tom pitch drop, 1/16 octave-ish (0 = 8, short) */
} kit_t;

enum { KIT_LINN, KIT_CR78, KIT_DUSTY, KIT_808, KIT_909, KIT_BRUSH, KIT_ROCK, KIT_SIMMONS };
static const kit_t KITS[] = {
    /* LINN: synthwave, punchy kick, big gated snare */
    {170, 48, 38, 62, 70, 40, 230,   200, 46, 50, 70, 105, 200, 58, 230, 0,   40, 66, 100, 110,   56, 180,   88, 120,   62, 200},
    /* CR78: soft, round, short */
    {120, 52, 34, 56, 20, 0, 210,    260, 40, 46, 76, 100, 140, 0, 170, 0,    34, 56, 104, 90,    52, 170,   80, 90,    56, 170},
    /* DUSTY: boom-bap, thick and dull */
    {110, 46, 42, 64, 50, 60, 240,   180, 50, 54, 64, 95, 210, 0, 220, 0,     38, 60, 96, 95,     56, 180,   80, 90,    60, 180},
    /* 808: long boom kick, snappy snare/clap */
    {130, 44, 44, 78, 30, 20, 230,   240, 40, 48, 78, 108, 150, 0, 190, 0,    34, 62, 104, 100,   58, 210,   84, 90,    64, 190},
    /* 909: house kick, bright hats */
    {200, 50, 36, 64, 90, 50, 240,   210, 42, 50, 80, 110, 190, 0, 200, 0,    38, 64, 108, 120,   58, 220,   90, 130,   60, 190},
    /* BRUSH: country train beat */
    {90, 50, 36, 52, 10, 0, 170,     200, 30, 56, 70, 100, 230, 0, 200, 1,    36, 58, 100, 80,    52, 140,   86, 100,   58, 180},
    /* ROCK: acoustic-ish, hard */
    {120, 50, 34, 58, 100, 30, 240,  190, 46, 58, 68, 108, 210, 0, 240, 0,    40, 66, 100, 110,   56, 180,   92, 150,   64, 220},
    /* SIMMONS: big electronic toms with a long downward sweep */
    {170, 48, 38, 62, 70, 40, 230,   200, 46, 50, 70, 105, 200, 58, 230, 0,   40, 66, 100, 110,   56, 180,   88, 120,   72, 235, 22},
};

#define P_DEF .ktrk = 0, .level = 160, .nosc = 1
static const preset_t PRESETS[] = {
    /* ---- synthwave */
    {.name = "saw_bass", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 2, .a = 0, .d = 60, .s = 150, .r = 40,
     .cut = 52, .res = 70, .fenv = 40, .fd = 50, .ktrk = 128, .velcut = 10, .level = 190},
    {.name = "saw_pad", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 3, .a = 72, .d = 80, .s = 220, .r = 76,
     .cut = 82, .res = 30, .fenv = 12, .fd = 80, .ktrk = 64, .level = 100},
    {.name = "arp_pluck", .kind = K_SUB, .wave = W_SQR, .nosc = 2, .detune = 1, .a = 0, .d = 52, .s = 0, .r = 44,
     .cut = 66, .res = 90, .fenv = 40, .fd = 46, .ktrk = 128, .level = 140},
    {.name = "square_lead", .kind = K_SUB, .wave = W_SQR, .nosc = 2, .detune = 1, .a = 8, .d = 72, .s = 200, .r = 56,
     .cut = 90, .res = 40, .fenv = 10, .fd = 64, .ktrk = 128, .vrate = 55, .vdepth = 4, .vdelay = 72, .mono = 1,
     .glide = 36, .level = 130},
    {.name = "fat_saw_lead", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 3, .sub = 90, .a = 6, .d = 80,
     .s = 220, .r = 66, .cut = 104, .res = 20, .fenv = 14, .fd = 70, .ktrk = 96, .vrate = 52, .vdepth = 4,
     .vdelay = 76, .mono = 1, .glide = 30, .level = 125},
    /* ---- chillwave */
    {.name = "warm_pad", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 4, .sub = 50, .a = 80, .d = 88, .s = 230,
     .r = 84, .cut = 76, .res = 20, .fenv = 8, .fd = 88, .ktrk = 64, .level = 120},
    {.name = "soft_bass", .kind = K_SUB, .wave = W_TRI, .nosc = 1, .sub = 120, .a = 4, .d = 64, .s = 160, .r = 48,
     .cut = 68, .res = 10, .fenv = 12, .fd = 56, .ktrk = 128, .level = 200},
    {.name = "glass", .kind = K_FM, .ratio = 56, .idx = 11, .idx_end = 2, .idx_d = 60, .a = 0, .d = 84, .s = 0,
     .r = 64, .level = 140},
    {.name = "dream_lead", .kind = K_SUB, .wave = W_TRI, .nosc = 1, .detune = 0, .a = 40, .d = 80, .s = 220, .r = 72,   /* (one oscillator, a gentler vibrato: cleaner) */
     .cut = 100, .res = 20, .ktrk = 64, .vrate = 50, .vdepth = 3, .vdelay = 64, .mono = 1, .glide = 56, .level = 170},
    /* ---- lofi / r&b keys */
    {.name = "rhodes", .kind = K_FM, .ratio = 16, .idx = 28, .idx_end = 7, .idx_d = 62, .ratio2 = 224, .idx2 = 22,
     .idx2_d = 30, .mix2 = 90, .a = 0, .d = 90, .s = 0, .r = 54, .trem_rate = 45, .trem_depth = 40, .level = 165},
    {.name = "upright", .kind = K_PLUCK, .bright = 30, .damp = 160, .stiff = 150, .pick = 64, .mute = 200,
     .cab = CAB_LP, .cabcut = 74, .level = 240},
    {.name = "vibes", .kind = K_FM, .ratio = 64, .idx = 14, .idx_end = 2, .idx_d = 56, .a = 0, .d = 92, .s = 0,
     .r = 64, .trem_rate = 55, .trem_depth = 35, .level = 140},   /* (tremolo was 60: wobbly up high) */
    {.name = "808", .kind = K_SUB, .wave = W_SINE, .nosc = 1, .penv = 5, .pd = 40, .a = 0, .d = 86, .s = 170, .r = 56,
     .cut = 127, .level = 150, .bendr = 12, .mono = 1, .drive = 16, .cab = CAB_NONE},
    {.name = "silk", .kind = K_SUB, .wave = W_TRI, .nosc = 2, .detune = 1, .a = 24, .d = 80, .s = 210, .r = 64,
     .cut = 96, .res = 10, .ktrk = 64, .vrate = 52, .vdepth = 5, .vdelay = 60, .mono = 1, .glide = 50, .level = 160},
    {.name = "air", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 5, .a = 84, .d = 88, .s = 230, .r = 84,
     .cut = 80, .res = 10, .ktrk = 64, .level = 80},
    /* ---- dance */
    {.name = "house_organ", .kind = K_ORGAN, .db = {60, 255, 170, 120}, .click = 120, .a = 0, .d = 64, .s = 120,
     .r = 44, .level = 130},
    {.name = "house_bass", .kind = K_SUB, .wave = W_SAW, .nosc = 1, .sub = 150, .a = 0, .d = 56, .s = 60, .r = 36,
     .cut = 60, .res = 80, .fenv = 30, .fd = 50, .ktrk = 128, .level = 200},
    {.name = "pluck_lead", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 2, .a = 0, .d = 52, .s = 0, .r = 48,
     .cut = 70, .res = 70, .fenv = 44, .fd = 46, .ktrk = 128, .level = 140},
    /* ---- country */
    {.name = "acoustic", .kind = K_PLUCK, .bright = 190, .damp = 236, .stiff = 70, .pick = 40, .mute = 60,
     .cab = CAB_BODY, .level = 230},
    {.name = "country_bass", .kind = K_PLUCK, .bright = 60, .damp = 205, .stiff = 140, .pick = 80, .mute = 220,
     .cab = CAB_LP, .cabcut = 82, .level = 240},
    {.name = "steel", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 1, .a = 52, .d = 88, .s = 220, .r = 72,
     .cut = 86, .res = 30, .ktrk = 64, .vrate = 50, .vdepth = 3, .vdelay = 68, .bendr = 2, .mono = 1, .level = 130},
    {.name = "tele", .kind = K_PLUCK, .bright = 235, .damp = 214, .stiff = 40, .pick = 30, .mute = 160, .drive = 30,
     .cab = CAB_GTR, .cabcut = 102, .level = 170},
    /* ---- rock */
    {.name = "crunch", .kind = K_PLUCK, .bright = 170, .damp = 230, .stiff = 70, .pick = 40, .mute = 220,
     .shape = 160, .pickup = 45, .drive = 70, .cab = CAB_AMP, .cabcut = 88, .level = 130},
    {.name = "pick_bass", .kind = K_PLUCK, .bright = 120, .damp = 218, .stiff = 110, .pick = 50, .mute = 200, .drive = 0,
     .cab = CAB_LP, .cabcut = 90, .level = 240},
    {.name = "lead_gtr", .kind = K_PLUCK, .bright = 180, .damp = 246, .stiff = 60, .pick = 40, .mute = 140, .bendr = 2,
     .shape = 180, .pickup = 90, .vrate = 55, .vdepth = 3, .vdelay = 72, .drive = 90, .cab = CAB_AMP, .cabcut = 84,
     .level = 120},
    /* ---- darkwave / post-punk */
    {.name = "post_bass", .kind = K_PLUCK, .bright = 175, .damp = 226, .stiff = 80, .pick = 40, .mute = 200, .drive = 24,
     .cab = CAB_LP, .cabcut = 104, .level = 230},
    {.name = "cold_lead", .kind = K_SUB, .wave = W_TRI, .nosc = 2, .detune = 1, .a = 26, .d = 80, .s = 210, .r = 72,
     .cut = 74, .res = 8, .ktrk = 96, .vrate = 45, .vdepth = 3, .vdelay = 74, .mono = 1, .glide = 40, .level = 120},
    /* ---- city pop / french house */
    {.name = "string_pad", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 4, .a = 60, .d = 80, .s = 220, .r = 72,
     .cut = 90, .res = 10, .ktrk = 64, .vrate = 48, .vdepth = 2, .vdelay = 60, .level = 95},
    {.name = "brass", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 2, .a = 10, .d = 64, .s = 170, .r = 46,
     .cut = 66, .res = 20, .fenv = 36, .fd = 60, .ktrk = 96, .velcut = 12, .level = 125},
    {.name = "slap_bass", .kind = K_PLUCK, .bright = 248, .damp = 222, .stiff = 30, .pick = 20, .mute = 230, .drive = 14,
     .cab = CAB_LP, .cabcut = 110, .level = 240},
    {.name = "clean_gtr", .kind = K_PLUCK, .bright = 225, .damp = 226, .stiff = 40, .pick = 25, .mute = 210,
     .cab = CAB_GTR, .cabcut = 110, .level = 170},
    /* ---- dub */
    {.name = "skank_organ", .kind = K_ORGAN, .db = {0, 255, 120, 180}, .click = 160, .a = 0, .d = 52, .s = 0, .r = 30,
     .level = 140},
    {.name = "melodica", .kind = K_SUB, .wave = W_SQR, .nosc = 2, .detune = 1, .a = 30, .d = 80, .s = 220, .r = 52,
     .cut = 88, .res = 30, .ktrk = 96, .vrate = 52, .vdepth = 3, .vdelay = 64, .level = 120},
    {.name = "dub_bass", .kind = K_SUB, .wave = W_TRI, .nosc = 1, .sub = 160, .a = 4, .d = 72, .s = 200, .r = 44,
     .cut = 52, .res = 0, .ktrk = 64, .level = 220},
    /* ---- ambient */
    {.name = "drone", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 2, .sub = 100, .a = 96, .d = 96, .s = 230,
     .r = 96, .cut = 56, .res = 40, .ktrk = 64, .vrate = 2, .vdepth = 3, .level = 110},
    /* ---- trap */
    {.name = "deep_lead", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 4, .sub = 90, .a = 2, .d = 72, .s = 170, .r = 50,   /* (UNDERPASS's lead: low, a little grit, filtered) */
     .cut = 62, .res = 50, .fenv = 28, .fd = 56, .ktrk = 96, .velcut = 12, .level = 190},
    {.name = "dark_bell", .kind = K_FM, .ratio = 46, .idx = 22, .idx_end = 3, .idx_d = 58, .a = 0, .d = 80, .s = 0,
     .r = 60, .level = 135},
    /* ---- surf */
    {.name = "surf_gtr", .kind = K_PLUCK, .bright = 200, .damp = 238, .stiff = 50, .pick = 30, .mute = 140,
     .shape = 170, .pickup = 38, .drive = 14, .cab = CAB_AMP, .cabcut = 100, .vrate = 60, .vdepth = 2, .vdelay = 64,
     .level = 170},
    {.name = "surf_rhythm", .kind = K_PLUCK, .bright = 170, .damp = 234, .stiff = 60, .pick = 40, .mute = 120,
     .shape = 190, .pickup = 100, .cab = CAB_AMP, .cabcut = 96, .trem_rate = 62, .trem_depth = 110, .level = 170},
    {.name = "farfisa", .kind = K_ORGAN, .db = {0, 200, 220, 160}, .click = 60, .a = 0, .d = 70, .s = 200, .r = 30,
     .level = 115},
    /* ---- shoegaze */
    {.name = "fuzz_gtr", .kind = K_PLUCK, .bright = 210, .damp = 240, .stiff = 60, .pick = 50, .mute = 110, .drive = 255,
     .cab = CAB_GTR, .cabcut = 84, .bendr = 1, .level = 110},
    {.name = "fuzz_swell", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 3, .a = 74, .d = 88, .s = 230, .r = 78,
     .cut = 96, .res = 10, .ktrk = 64, .drive = 220, .cab = CAB_GTR, .cabcut = 90, .level = 100},
    /* ---- americana (country, reworked) */
    {.name = "fingerpick", .kind = K_PLUCK, .bright = 150, .damp = 240, .stiff = 90, .pick = 60, .mute = 40,
     .cab = CAB_BODY, .level = 220},
    {.name = "steel_swell", .kind = K_SUB, .wave = W_SAW, .nosc = 2, .detune = 1, .a = 70,   /* (attack ~0.43 s: was 76, ~0.72 s) */
     .d = 90, .s = 230, .r = 80,
     .cut = 80, .res = 20, .ktrk = 64, .vrate = 45, .vdepth = 3, .vdelay = 72, .bendr = 2, .mono = 1, .level = 120},
    /* ---- plain leads: a piano (the hammer's brightness falling away) and a soft, straight tone (no vibrato, no glide) */
    {.name = "piano", .kind = K_PLUCK, .bright = 70, .damp = 236, .stiff = 190, .pick = 28, .mute = 150,   /* (a struck string: soft, acoustic) */
     .cab = CAB_LP, .cabcut = 96, .level = 220},
    {.name = "piano_fm", .kind = K_FM, .ratio = 16, .idx = 18, .idx_end = 2, .idx_d = 46, .ratio2 = 48, .idx2 = 6,   /* (the softer FM one, to compare) */
     .idx2_d = 30, .mix2 = 40, .a = 0, .d = 90, .s = 0, .r = 44, .level = 185},
    {.name = "rhodes_still", .kind = K_FM, .ratio = 16, .idx = 28, .idx_end = 7, .idx_d = 62, .ratio2 = 224, .idx2 = 22,   /* (the Rhodes, barely trembling) */
     .idx2_d = 30, .mix2 = 90, .a = 0, .d = 90, .s = 0, .r = 54, .trem_rate = 40, .trem_depth = 8, .level = 165},
    {.name = "soft_lead", .kind = K_SUB, .wave = W_TRI, .nosc = 1, .a = 12, .d = 80, .s = 190, .r = 64,
     .cut = 88, .res = 10, .ktrk = 96, .level = 150},
    {.name = "marimba", .kind = K_FM, .ratio = 64, .idx = 10, .idx_end = 1, .idx_d = 40, .a = 0, .d = 66, .s = 0,
     .r = 44, .level = 140},
    /* ---- (candidates) minimalism, desert blues */
    {.name = "soft_organ", .kind = K_ORGAN, .db = {40, 220, 90, 0}, .click = 20, .a = 20, .d = 70, .s = 220, .r = 50,   /* (mellow: held chords) */
     .level = 110},
    {.name = "skin", .kind = K_SUB, .wave = W_SINE, .nosc = 1, .penv = 3, .pd = 28, .a = 0, .d = 50, .s = 0, .r = 40,   /* (a hand drum: a sine that drops) */
     .cut = 127, .level = 190},
    {.name = "desert_gtr", .kind = K_PLUCK, .bright = 200, .damp = 236, .stiff = 50, .pick = 35, .mute = 150,   /* (electric, a little dirt, bends) */
     .shape = 170, .pickup = 50, .drive = 40, .cab = CAB_AMP, .cabcut = 96, .bendr = 2, .vrate = 55, .vdepth = 2, .vdelay = 72, .level = 160},
    /* ---- drum kits */
    {.name = "linn", .kind = K_KIT, .kit = KIT_LINN, .drive = 20, .level = 200},
    {.name = "cr78", .kind = K_KIT, .kit = KIT_CR78, .cab = CAB_LP, .cabcut = 100, .level = 200},
    {.name = "dusty", .kind = K_KIT, .kit = KIT_DUSTY, .drive = 40, .cab = CAB_LP, .cabcut = 88, .level = 210},
    {.name = "kit808", .kind = K_KIT, .kit = KIT_808, .level = 200},
    {.name = "909", .kind = K_KIT, .kit = KIT_909, .drive = 20, .level = 200},
    {.name = "brush", .kind = K_KIT, .kit = KIT_BRUSH, .cab = CAB_LP, .cabcut = 104, .level = 200},
    {.name = "rock", .kind = K_KIT, .kit = KIT_ROCK, .drive = 30, .level = 210},
    {.name = "simmons", .kind = K_KIT, .kit = KIT_SIMMONS, .drive = 16, .level = 210},
    {.name = "studio", .kind = K_KIT, .kit = KIT_ROCK, .cab = CAB_LP, .cabcut = 112, .level = 200},
    {.name = "dubkit", .kind = K_KIT, .kit = KIT_DUSTY, .cab = CAB_LP, .cabcut = 100, .level = 210},
    {.name = "surfkit", .kind = K_KIT, .kit = KIT_ROCK, .cab = CAB_LP, .cabcut = 104, .level = 200},
    {.name = "roomkit", .kind = K_KIT, .kit = KIT_ROCK, .drive = 8, .cab = CAB_LP, .cabcut = 108, .level = 205},
};
#define NPRESET (sizeof PRESETS / sizeof PRESETS[0])

typedef struct {
    const char *sname;
    uint8_t rsize, rdamp, rlvl;                 /* reverb */
    uint8_t dly_q4, dfb, dlp, dlvl;             /* delay: time in 1/16 beats, feedback, loop low-pass code, level */
    uint8_t crate, cdepth, clvl;                /* chorus: 0.1 Hz, depth, level */
    uint8_t pump;                               /* sidechain ducking from the kick, 0..255 */
    uint8_t wow, flutter;                       /* tape: wow depth (samples), flutter depth (1/16 samples) */
    uint8_t bits, hold;                         /* bit depth, sample-and-hold factor */
    uint8_t lp;                                 /* master low-pass code (127 open) */
    uint8_t crackle, hiss;
    uint8_t drive;                              /* master saturation */
    uint8_t gain;                               /* master gain, 128 = 1.0 (0 = 1.0) */
    uint8_t spring;                             /* reverb through a spring tank */
} style_t;

static const style_t STYLES[] = {
    {.sname = "synthwave", .rsize = 222, .rdamp = 90, .rlvl = 100, .dly_q4 = 12, .dfb = 90, .dlp = 92, .dlvl = 90,
     .crate = 6, .cdepth = 60, .clvl = 100, .pump = 70, .bits = 16, .hold = 1, .lp = 127, .drive = 30, .gain = 150},
    {.sname = "chillwave", .rsize = 236, .rdamp = 150, .rlvl = 130, .dly_q4 = 12, .dfb = 100, .dlp = 72, .dlvl = 90,
     .crate = 4, .cdepth = 45, .clvl = 90, .pump = 50, .wow = 28, .flutter = 0, .bits = 16, .hold = 1, .lp = 114,
     .hiss = 0, .drive = 30, .gain = 130},
    {.sname = "lofi", .rsize = 190, .rdamp = 170, .rlvl = 80, .dly_q4 = 8, .dfb = 70, .dlp = 60, .dlvl = 70,
     .crate = 5, .cdepth = 40, .clvl = 60, .pump = 40, .wow = 40, .flutter = 10, .bits = 12, .hold = 2, .lp = 92,
     .crackle = 0, .hiss = 0, .drive = 40, .gain = 150},
    {.sname = "rnb", .rsize = 226, .rdamp = 110, .rlvl = 110, .dly_q4 = 8, .dfb = 80, .dlp = 80, .dlvl = 80,
     .crate = 5, .cdepth = 50, .clvl = 80, .bits = 16, .hold = 1, .lp = 127, .drive = 25},
    {.sname = "dance", .rsize = 200, .rdamp = 100, .rlvl = 70, .dly_q4 = 12, .dfb = 80, .dlp = 90, .dlvl = 70,
     .crate = 6, .cdepth = 40, .clvl = 60, .pump = 130, .bits = 16, .hold = 1, .lp = 127, .drive = 40, .gain = 140},
    {.sname = "country", .rsize = 170, .rdamp = 120, .rlvl = 60, .dly_q4 = 4, .dfb = 30, .dlp = 80, .dlvl = 70,
     .bits = 16, .hold = 1, .lp = 127, .drive = 20, .gain = 200},
    {.sname = "rock", .rsize = 200, .rdamp = 110, .rlvl = 80, .dly_q4 = 8, .dfb = 70, .dlp = 80, .dlvl = 70,
     .bits = 16, .hold = 1, .lp = 127, .drive = 50, .gain = 105},
    {.sname = "darkwave", .rsize = 210, .rdamp = 100, .rlvl = 90, .dly_q4 = 12, .dfb = 80, .dlp = 90, .dlvl = 70,
     .crate = 5, .cdepth = 80, .clvl = 140, .bits = 16, .hold = 1, .lp = 127, .drive = 40, .gain = 120},
    {.sname = "citypop", .rsize = 200, .rdamp = 90, .rlvl = 80, .dly_q4 = 6, .dfb = 60, .dlp = 100, .dlvl = 50,
     .crate = 7, .cdepth = 60, .clvl = 110, .bits = 16, .hold = 1, .lp = 127, .drive = 25, .gain = 200},
    {.sname = "dub", .rsize = 200, .rdamp = 60, .rlvl = 110, .dly_q4 = 12, .dfb = 178, .dlp = 72, .dlvl = 110,
     .crate = 4, .cdepth = 40, .clvl = 60, .bits = 16, .hold = 1, .lp = 118, .drive = 40, .gain = 110, .spring = 1},
    {.sname = "ambient", .rsize = 246, .rdamp = 130, .rlvl = 150, .dly_q4 = 8, .dfb = 150, .dlp = 70, .dlvl = 100,
     .crate = 3, .cdepth = 90, .clvl = 120, .wow = 8, .flutter = 0, .bits = 16, .hold = 1, .lp = 112,   /* (wow was 30, flutter 2: the lead warbled) */
     .drive = 20, .gain = 170},
    {.sname = "frenchhouse", .rsize = 190, .rdamp = 100, .rlvl = 60, .dly_q4 = 12, .dfb = 70, .dlp = 90, .dlvl = 60,
     .crate = 6, .cdepth = 50, .clvl = 80, .pump = 170, .bits = 16, .hold = 1, .lp = 127, .drive = 60, .gain = 105},
    {.sname = "trap", .rsize = 215, .rdamp = 110, .rlvl = 90, .dly_q4 = 12, .dfb = 80, .dlp = 80, .dlvl = 70,
     .crate = 5, .cdepth = 50, .clvl = 70, .bits = 16, .hold = 1, .lp = 127, .drive = 30, .gain = 120},
    {.sname = "surf", .rsize = 205, .rdamp = 40, .rlvl = 120, .dly_q4 = 4, .dfb = 40, .dlp = 90, .dlvl = 50,
     .bits = 16, .hold = 1, .lp = 127, .drive = 30, .gain = 140, .spring = 1},
    {.sname = "shoegaze", .rsize = 240, .rdamp = 120, .rlvl = 140, .dly_q4 = 12, .dfb = 100, .dlp = 80, .dlvl = 80,
     .crate = 4, .cdepth = 120, .clvl = 130, .bits = 16, .hold = 1, .lp = 114, .drive = 60, .gain = 75},
    {.sname = "italo", .rsize = 214, .rdamp = 90, .rlvl = 90, .dly_q4 = 12, .dfb = 80, .dlp = 90, .dlvl = 70,
     .crate = 6, .cdepth = 60, .clvl = 110, .pump = 90, .bits = 16, .hold = 1, .lp = 127, .drive = 30, .gain = 170},
    {.sname = "bedroom", .rsize = 230, .rdamp = 140, .rlvl = 120, .dly_q4 = 12, .dfb = 90, .dlp = 72, .dlvl = 80,   /* (chillwave, steadier: less wobble) */
     .crate = 3, .cdepth = 20, .clvl = 50, .pump = 40, .wow = 2, .flutter = 0, .bits = 16, .hold = 1, .lp = 116, .drive = 25, .gain = 180},
    {.sname = "berlin", .rsize = 240, .rdamp = 120, .rlvl = 130, .dly_q4 = 12, .dfb = 115, .dlp = 80, .dlvl = 85,   /* (sequencers, a long echo - a little drier: was 150, 105) */
     .crate = 3, .cdepth = 70, .clvl = 100, .bits = 16, .hold = 1, .lp = 120, .drive = 20, .gain = 250},
    {.sname = "americana", .rsize = 225, .rdamp = 110, .rlvl = 100, .dly_q4 = 12, .dfb = 70, .dlp = 80, .dlvl = 60,
     .crate = 3, .cdepth = 40, .clvl = 50, .bits = 16, .hold = 1, .lp = 124, .drive = 15, .gain = 255},
    {.sname = "motorik", .rsize = 190, .rdamp = 110, .rlvl = 70, .dly_q4 = 6, .dfb = 50, .dlp = 90, .dlvl = 50,   /* (dry and driving) */
     .crate = 5, .cdepth = 40, .clvl = 60, .bits = 16, .hold = 1, .lp = 127, .drive = 35, .gain = 150},
    {.sname = "minimal", .rsize = 236, .rdamp = 120, .rlvl = 120, .dly_q4 = 6, .dfb = 40, .dlp = 90, .dlvl = 30,   /* (a hall: the patterns blur together) */
     .bits = 16, .hold = 1, .lp = 124, .drive = 10, .gain = 255},
    {.sname = "desert", .rsize = 214, .rdamp = 100, .rlvl = 90, .dly_q4 = 3, .dfb = 40, .dlp = 84, .dlvl = 60,   /* (a slapback on the guitars) */
     .crate = 3, .cdepth = 30, .clvl = 40, .bits = 16, .hold = 1, .lp = 124, .drive = 30, .gain = 160},
};
#define NSTYLE (sizeof STYLES / sizeof STYLES[0])
