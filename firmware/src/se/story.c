/* The story runtime: runs the script kit's compiled scenes (firmware/gen/story.h, from tools/story2c.py).
 *
 * The rules are the script kit's: a scene's text and effect lines are decided by the state you walk in with, then
 * its effects apply; choices are tested when they are shown. The game decides where the road goes (stage 1 plays a
 * fixed run of scenes); this file keeps the state and says what a scene shows. */
#include <stdint.h>

typedef struct { uint8_t kind, who, tones; uint16_t text, cond, fx; } st_item_t;
typedef struct { uint16_t text, cond, fx, target; uint8_t tones; } st_choice_t;
typedef struct {
    uint16_t id; uint8_t type; uint16_t bg, when, item0, nitem, ch0, nch, div_target, div_fx; uint8_t once, prio, weight;
} st_scene_t;
enum { STT_SPINE, STT_SCENE, STT_TOWN, STT_ROAD, STT_ENDING, STT_BROADCAST, STT_POSTCARD };   /* (the kit's scene types, in order) */

#include "story.h"

typedef struct {
    int16_t num[ST_NNUM];
    uint8_t en[ST_NENUM > 0 ? ST_NENUM : 1];
    uint8_t flag[(ST_NFLAG + 7) / 8 + 1];
    uint8_t unl[(ST_NUNL + 7) / 8 + 1];
    uint8_t vis[(ST_NSCENE + 7) / 8];
    uint16_t listened[5];                       /* per station: how long it has played (in half-minutes) */
    uint8_t tone;                               /* the station playing now (sets a scene's tone) */
} st_state_t;

static st_state_t ss;
static uint32_t st_rnd = 0x2545F491u;

static const char *st_str(uint16_t i) { return ST_TEXT + ST_STR[i]; }
static int bit_get(const uint8_t *b, uint32_t i) { return (b[i >> 3] >> (i & 7u)) & 1; }
static void bit_put(uint8_t *b, uint32_t i, int v) { if (v) b[i >> 3] |= (uint8_t)(1u << (i & 7u)); else b[i >> 3] &= (uint8_t)~(1u << (i & 7u)); }

static void st_reset(void)
{
    uint32_t i;
    memset(&ss, 0, sizeof ss);
    for (i = 0; i < ST_NNUM; i++) ss.num[i] = ST_NUM_DEF[i][2];
    for (i = 0; i < ST_NENUM; i++) ss.en[i] = ST_ENUM_DEF[i][1];
}

static uint32_t st_favourite(void)              /* the station listened to most (the one on now wins a tie) */
{
    uint32_t i, top = 0, best = ss.tone;
    for (i = 0; i < 5u; i++) if (ss.listened[i] > top) top = ss.listened[i];
    if (top == 0 || ss.listened[ss.tone] == top) return ss.tone;
    for (i = 0; i < 5u; i++) if (ss.listened[i] == top) { best = i; break; }
    return best;
}

static int st_cmp(int32_t a, uint32_t op, int32_t b)
{
    switch (op) {
    case 0: return a >= b;
    case 1: return a <= b;
    case 2: return a > b;
    case 3: return a < b;
    case 4: return a == b;
    default: return a != b;
    }
}

static int st_test(uint16_t at)                 /* OR of ANDs; 0 = no condition */
{
    const uint8_t *p = ST_CODE + at;
    int ok = 1;
    if (!at) return 1;
    for (;;) {
        uint32_t k = *p;
        if (k == 0xFFu) return ok;
        if (k == 0xFEu) { if (ok) return 1; ok = 1; p++; continue; }
        {
            uint32_t a = p[1], op = p[2];
            int32_t v = (int16_t)(p[3] | p[4] << 8);
            int r;
            switch (k) {
            case 1: r = st_cmp(ss.num[a], op, v); break;
            case 2: r = bit_get(ss.flag, a); break;
            case 3: r = !bit_get(ss.flag, a); break;
            case 4: r = bit_get(ss.unl, a); break;
            case 5: r = !bit_get(ss.unl, a); break;
            case 6: r = bit_get(ss.vis, a); break;
            case 7: r = !bit_get(ss.vis, a); break;
            case 8: {
                uint32_t e = a == 250u ? ss.tone : a == 251u ? st_favourite() : ss.en[a];
                r = ((uint32_t)v >> e) & 1u;
                break;
            }
            case 9: r = st_cmp(ss.listened[a], op, v); break;
            default: r = 0; break;
            }
            if (!r) ok = 0;
        }
        p += 5;
    }
}

static void st_apply(uint16_t at)
{
    const uint8_t *p = ST_CODE + at;
    if (!at) return;
    while (*p) {
        uint32_t op = p[0], a = p[1];
        int32_t v = (int16_t)(p[2] | p[3] << 8);
        switch (op) {
        case 1: bit_put(ss.flag, a, 1); break;
        case 2: bit_put(ss.flag, a, 0); break;
        case 3: bit_put(ss.unl, a, 1); break;
        case 4: ss.en[a] = (uint8_t)v; break;
        case 5: ss.en[a] = (uint8_t)((ss.en[a] + 1u) % ST_ENUM_DEF[a][0]); break;
        case 6: st_rnd = st_rnd * 1664525u + 1013904223u; ss.en[a] = (uint8_t)((st_rnd >> 16) % ST_ENUM_DEF[a][0]); break;
        case 7: case 8: {
            int32_t nv = op == 7 ? ss.num[a] + v : v;
            if (nv < ST_NUM_DEF[a][0]) nv = ST_NUM_DEF[a][0];
            if (nv > ST_NUM_DEF[a][1]) nv = ST_NUM_DEF[a][1];
            ss.num[a] = (int16_t)nv;
            break;
        }
        }
        p += 4;
    }
}

static int st_shows(uint8_t tones, uint16_t cond)
{
    return (!tones || ((tones >> ss.tone) & 1u)) && st_test(cond);
}

/* ---- a scene, as shown: the lines decided on entry, page by page, then the choices */
#define ST_MAXL 48
static uint16_t sc_line[ST_MAXL];               /* item indices that show, 0xFFFF = a page break */
static uint32_t sc_nline, sc_id;
static uint16_t sc_ch[6];                       /* the choices that show */
static uint32_t sc_nch;

static void st_enter(uint32_t id)
{
    const st_scene_t *sc = &ST_SCENE[id];
    uint32_t i;
    uint16_t fx[16];
    uint32_t nfx = 0;
    sc_id = id; sc_nline = 0;
    for (i = 0; i < sc->nitem; i++) {
        const st_item_t *it = &ST_ITEM[sc->item0 + i];
        if (it->kind == 3) { if (sc_nline && sc_line[sc_nline - 1] != 0xFFFFu && sc_nline < ST_MAXL) sc_line[sc_nline++] = 0xFFFFu; continue; }
        if (!st_shows(it->tones, it->cond)) continue;
        if (it->kind == 2) { if (nfx < 16u) fx[nfx++] = it->fx; }
        else if (sc_nline < ST_MAXL) sc_line[sc_nline++] = (uint16_t)(sc->item0 + i);
    }
    while (sc_nline && sc_line[sc_nline - 1] == 0xFFFFu) sc_nline--;
    bit_put(ss.vis, id, 1);
    for (i = 0; i < nfx; i++) st_apply(fx[i]);
    sc_nch = 0;
    for (i = 0; i < sc->nch && sc_nch < 6u; i++) {
        const st_choice_t *c = &ST_CHOICE[sc->ch0 + i];
        if (st_shows(c->tones, c->cond)) sc_ch[sc_nch++] = (uint16_t)(sc->ch0 + i);
    }
}

/* The road picks the next scene, as the script kit's preview does: of the types in `types` (bits), the scenes whose
 * when: is true (a scene with no when: is never picked by the road) and that aren't once-only and already seen; the
 * highest priority wins; among equals, at random, weighted. `skip`: one scene not to pick. -> the scene, or 0xFFFF. */
static uint32_t st_pick(uint32_t types, uint32_t skip)
{
    uint32_t i, best = 0, tot = 0, r;
    for (i = 0; i < ST_NSCENE; i++) {           /* the best priority on offer */
        const st_scene_t *c = &ST_SCENE[i];
        if (!((types >> c->type) & 1u) || !c->when || i == skip || (c->once && bit_get(ss.vis, i)) || !st_test(c->when)) continue;
        if (c->prio > best) { best = c->prio; tot = 0; }
        if (c->prio == best) tot += c->weight ? c->weight : 1u;
    }
    if (!tot) return 0xFFFFu;
    st_rnd ^= st_rnd << 13; st_rnd ^= st_rnd >> 17; st_rnd ^= st_rnd << 5;
    r = st_rnd % tot;
    for (i = 0; i < ST_NSCENE; i++) {
        const st_scene_t *c = &ST_SCENE[i];
        uint32_t w;
        if (!((types >> c->type) & 1u) || !c->when || i == skip || (c->once && bit_get(ss.vis, i)) || c->prio != best || !st_test(c->when)) continue;
        w = c->weight ? c->weight : 1u;
        if (r < w) return i;
        r -= w;
    }
    return 0xFFFFu;
}

static uint32_t st_choose(uint32_t k)           /* -> the next scene, ST_ROAD or ST_END */
{
    const st_scene_t *sc = &ST_SCENE[sc_id];
    if (k < sc_nch) { const st_choice_t *c = &ST_CHOICE[sc_ch[k]]; st_apply(c->fx); return c->target; }
    st_apply(sc->div_fx);
    return sc->div_target;
}
