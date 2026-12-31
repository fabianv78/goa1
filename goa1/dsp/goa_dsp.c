/* SPDX-License-Identifier: MPL-2.0 */
/* GOA-1's sound engine (goa_dsp.h). Compiled apart at -O2 (fm1.toml o2). */
#include "goa_dsp.h"
#include "fastmath.h"

#ifdef PLAT_HOST
#define GOA_POOL
#else
#define GOA_POOL __attribute__((section(".pool")))   /* big zeroed buffers: fm1-base's POOL region */
#endif

#define FS GOA_FS
#define INV_FS (1.0f / GOA_FS)

goa_t goa;

const char *const GOA_SCALE_NAME[GOA_NSCALES] = {"PHRYGIAN", "PHRYG DOM", "HARM MIN", "HUNGARIAN", "DBL HARM", "MINOR"};
const int8_t GOA_SCALE[GOA_NSCALES][7] = {
    {0, 1, 3, 5, 7, 8, 10},      /* the Goa scale: the flat second over the root */
    {0, 1, 4, 5, 7, 8, 10},      /* Phrygian dominant: the eastern one */
    {0, 2, 3, 5, 7, 8, 11},      /* harmonic minor */
    {0, 2, 3, 6, 7, 8, 11},      /* Hungarian minor */
    {0, 1, 4, 5, 7, 8, 11},      /* double harmonic */
    {0, 2, 3, 5, 7, 8, 10},      /* natural minor */
};

const uint8_t GOA_NSOUND[NLANES] = {1, 4, 4, 4};

static goa_step_t pat[GOA_STEPS], lpat[GOA_STEPS];
static uint8_t drum[NLANES][GOA_STEPS];
void goa_set_patterns(const goa_step_t *acid, const goa_step_t *lead, const uint8_t d[NLANES][GOA_STEPS])
{
    uint32_t i, l;
    for (i = 0; i < GOA_STEPS; i++) {
        pat[i] = acid[i];
        lpat[i] = lead[i];
        for (l = 0; l < NLANES; l++)
            drum[l][i] = d[l][i];
    }
}

uint8_t goa_bass_preset(uint32_t style, uint32_t step)
{
    uint32_t q = step & 3u;
    return (style == BASS_ROLL ? q != 0u : style == BASS_GALLOP ? q >= 2u : q == 2u) ? BS_ROOT : 0;
}

int32_t goa_degree_note(int32_t deg)
{
    int32_t o = deg >= 0 ? deg / 7 : -((-deg + 6) / 7), i = deg - 7 * o;
    return GOA_SCALE[goa.scale % GOA_NSCALES][i] + 12 * o;
}

/* ------------------------------------------------------------------ helpers --- */
static uint32_t rnd_state = 0x9E3779B9u;
static inline float noise(void)
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return (float)(int32_t)rnd_state * 4.656612873e-10f;
}
static inline float blep(float t, float dt)    /* polyBLEP residual */
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}
static inline float decay_k(float seconds) { return fm_expf(-INV_FS / seconds); }   /* per-sample decay to 1/e */
static inline float hz_note(float note) { return 440.0f * fm_exp2f((note - 69.0f) * (1.0f / 12.0f)); }

typedef struct { float ic1, ic2; } svf_t;       /* TPT state-variable filter (Zavalishin) */
typedef struct { float a1, a2, a3, k; } svf_c;
static inline void svf_set(svf_c *c, float fc, float q, float fs)
{
    float g = fm_tanf(FM_PI * fm_clampf(fc, 20.0f, 0.45f * fs) / fs);
    c->k = 1.0f / q;
    c->a1 = 1.0f / (1.0f + g * (g + c->k));
    c->a2 = g * c->a1;
    c->a3 = g * c->a2;
}
/* mode 0 low, 1 band, 2 high */
static inline float svf_run(svf_t *s, const svf_c *c, float x, int mode)
{
    float v3 = x - s->ic2, v1 = c->a1 * s->ic1 + c->a2 * v3, v2 = s->ic2 + c->a2 * s->ic1 + c->a3 * v3;
    s->ic1 = 2.0f * v1 - s->ic1;
    s->ic2 = 2.0f * v2 - s->ic2;
    return mode == 0 ? v2 : mode == 1 ? v1 : x - c->k * v1 - v2;
}

/* ------------------------------------------------------------------- voices --- */
static struct {                  /* ACID */
    float ph, pitch, pitch_t;
    int sliding, gate;
    float s[4], fb_hp, fb_x;     /* the ladder; the resonance path's high-pass */
    float envf, enva, glvl;      /* filter envelope, amp envelope, the gate's smoothed level */
    float acc, wow;              /* this note's accent (0/1); the accent "wow" (builds up over accents) */
    float dc_x, dc_y, last;
    int32_t midi;                /* the note sent out (-1 none) */
} av;

static struct {                  /* LEAD */
    float ph1, ph2, dt1, dt2, pitch, pitch_t, env, fenv, alvl, acc;
    svf_t f;
    svf_c c;
    uint32_t cnt;                /* samples until the pitch and the filter are worked out again */
    int sliding;
    int32_t midi;                /* the note sent out (-1 none) */
} ld;

static struct { float ph, f0, sweep, penv, aenv, vel; } pc;  /* PERC */
static struct { float ph, penv, aenv, click, vel; } kk;          /* KICK */
static struct { float ph, freq, aenv, alvl, fenv, vel; svf_t f; } bs;   /* BASS */
static struct { svf_t hp; svf_c hpc; float ce, oe, cv, ov, clv; svf_t cl; svf_c clc; float clap, clap_t; } hh;   /* HATS */
static struct { svf_t f; float amt; } rs;                    /* the riser */

/* the delay: ping-pong, int16 at 1/8192 (+-4), 0.74 s */
#define DLY_N 32768u
static int16_t dly_l[DLY_N] GOA_POOL, dly_r[DLY_N] GOA_POOL;
static struct { uint32_t w; float d; float lp_l, lp_r, hp_l, hp_r, hx_l, hx_r; } dl;

/* the transport */
static struct {
    float tick_pos;              /* samples into the current 1/96 note (24 ppqn) */
    uint32_t tick;               /* ticks since the start */
    int32_t step, astep;
    uint32_t bar;
    uint32_t rel_tick;           /* the acid's note-off tick (0: none due) */
    uint32_t lead_rel;           /* the lead's */
    uint8_t start_req, stop_req, running;
    float lfo;
} tr;

/* the smoothed controls */
static struct { float cut, reso, env, dly; } sm;

/* ---------------------------------------------------------------- triggers --- */
static void acid_release(void)
{
    av.gate = 0;
    av.sliding = 0;
    if (av.midi >= 0) {
        goa_midi(0x08u | 0x80u << 8 | (uint32_t)av.midi << 16);
        av.midi = -1;
    }
    goa.acid_note = -1;
}

static void acid_step(void)
{
    uint32_t len = goa.length < 4u ? 4u : goa.length > GOA_STEPS ? GOA_STEPS : goa.length;
    int32_t a = (tr.astep + 1) % (int32_t)len, prev = tr.astep;
    goa_step_t s = pat[a];
    int slide_in = prev >= 0 && (pat[prev].fl & ST_SLIDE) && (pat[prev].fl & ST_GATE) && av.gate;
    tr.astep = a;
    goa.acid_step = a;
    if (!(s.fl & ST_GATE) || !goa.on[TR_ACID]) {
        if (av.gate)
            acid_release();
        tr.rel_tick = 0;
        return;
    }
    {
        int32_t note = goa.root + 12 * goa.acid_oct + goa_degree_note(s.deg), old = av.midi;
        note = note < 24 ? 24 : note > 96 ? 96 : note;
        av.pitch_t = (float)note;
        if (slide_in) {                          /* legato: no new envelope, the pitch glides */
            av.sliding = 1;
        } else {
            av.pitch = av.pitch_t;
            av.sliding = 0;
            av.envf = 1.0f;
            av.enva = 1.0f;
            av.acc = (s.fl & ST_ACC) ? 1.0f : 0.0f;
            if (s.fl & ST_ACC)
                av.wow = fm_minf(av.wow * 0.75f + 1.0f, 2.2f);
        }
        av.gate = 1;
        goa_midi(0x09u | 0x90u << 8 | (uint32_t)note << 16 | ((s.fl & ST_ACC) ? 120u : 88u) << 24);
        if (old >= 0 && old != note)
            goa_midi(0x08u | 0x80u << 8 | (uint32_t)old << 16);
        av.midi = note;
        goa.acid_note = note;
    }
    /* the gate: half a step, unless this step slides into a played next one */
    {
        int32_t nx = (a + 1) % (int32_t)len;
        if ((s.fl & ST_SLIDE) && (pat[nx].fl & ST_GATE))
            tr.rel_tick = 0;
        else
            tr.rel_tick = tr.tick + 3u;
    }
}

static void lead_release(void)                   /* the note out; the pluck itself rings on */
{
    if (ld.midi >= 0) {
        goa_midi(0x08u | 0x81u << 8 | (uint32_t)ld.midi << 16);
        ld.midi = -1;
    }
}

static void lead_step(uint32_t i)
{
    goa_step_t s = lpat[i], pv = lpat[(i + GOA_STEPS - 1u) % GOA_STEPS];
    int32_t note, old = ld.midi;
    tr.lead_rel = 0;
    if (!(s.fl & ST_GATE) || !goa.on[TR_LEAD]) {
        lead_release();
        return;
    }
    note = goa.root + 24 + goa_degree_note(s.deg);
    note = note < 24 ? 24 : note > 108 ? 108 : note;
    ld.pitch_t = (float)note;
    if ((pv.fl & ST_SLIDE) && (pv.fl & ST_GATE) && old >= 0) {   /* the pitch glides, the pluck goes on */
        ld.sliding = 1;
        ld.env = fm_maxf(ld.env, 0.6f);
    } else {
        ld.sliding = 0;
        ld.pitch = ld.pitch_t;
        ld.env = 1.0f;
        ld.fenv = 1.0f;
        ld.acc = (s.fl & ST_ACC) ? 1.0f : 0.0f;
    }
    ld.cnt = 0;
    goa_midi(0x09u | 0x91u << 8 | (uint32_t)note << 16 | ((s.fl & ST_ACC) ? 120u : 88u) << 24);
    if (old >= 0 && old != note)
        goa_midi(0x08u | 0x81u << 8 | (uint32_t)old << 16);
    ld.midi = note;
    if (!((s.fl & ST_SLIDE) && (lpat[(i + 1u) % GOA_STEPS].fl & ST_GATE)))
        tr.lead_rel = tr.tick + 3u;
}

static void bass_step(uint32_t s)
{
    static const int8_t DEG[5] = {0, 0, 1, 4, 7};    /* BS_* */
    uint32_t own = goa.bass_style == BASS_SEQ, d = own ? drum[LN_BASS][s] : goa_bass_preset(goa.bass_style, s);
    int32_t n = goa.root - 12;
    if (!(d & DS_SOUND))
        return;
    n += goa_degree_note(DEG[(d & DS_SOUND) % 5u]);
    if (!own && (tr.bar & 3u) == 3u && s == 15u)     /* the styles: every fourth bar's last 16th up the octave */
        n += 12;
    bs.freq = hz_note((float)n);
    bs.aenv = 1.0f;
    bs.fenv = 1.0f;
    bs.vel = (d & DS_ACC) ? 1.35f : 1.0f;
}

static void perc_step(uint32_t d)
{
    static const float F0[5] = {0.0f, 92.0f, 138.0f, 205.0f, 170.0f}, SWEEP[5] = {0.0f, 0.8f, 0.8f, 0.8f, 13.0f};
    uint32_t k = (d & DS_SOUND) % 5u;
    if (!k)
        return;
    pc.f0 = F0[k];
    pc.sweep = SWEEP[k];
    pc.ph = 0.0f;
    pc.penv = 1.0f;
    pc.aenv = 1.0f;
    pc.vel = (d & DS_ACC) ? 1.35f : 0.9f;
}

static void drum_step(void)
{
    int32_t s = (tr.step + 1) & 15, q = s & 3;
    uint32_t d;
    tr.step = s;
    goa.step = s;
    if (s == 0 && tr.tick > 0u)
        goa.bar = ++tr.bar;
    d = drum[LN_KICK][s];
    if ((d & DS_SOUND) && goa.on[TR_KICK]) {
        kk.penv = 1.0f;
        kk.aenv = 1.0f;
        kk.click = 1.0f;
        kk.ph = 0.0f;
        kk.vel = (d & DS_ACC) ? 1.25f : 1.0f;
    }
    if (goa.on[TR_BASS])
        bass_step((uint32_t)s);
    d = drum[LN_HATS][s];
    if ((d & DS_SOUND) && goa.on[TR_HATS]) {
        uint32_t k = d & DS_SOUND;
        float v = (d & DS_ACC) ? 1.5f : 1.0f;
        if (k == HS_OPEN) {                      /* the open hat (it chokes the closed one) */
            hh.oe = 1.0f;
            hh.ce = 0.0f;
            hh.ov = v;
        } else if (k != HS_CLAP) {
            hh.ce = 1.0f;
            hh.cv = (q == 0 ? 0.55f : 0.35f) * v;
        }
        if (k == HS_CLAP || k == HS_BOTH) {
            hh.clap = 1.0f;
            hh.clap_t = 0.0f;
            hh.clv = v;
        }
    }
    if (goa.on[TR_PERC])
        perc_step(drum[LN_PERC][s]);
    lead_step((uint32_t)s);
    acid_step();
}

static void tick(void)
{
    goa_midi(0x0Fu | 0xF8u << 8);                /* MIDI clock, 24 a quarter note */
    if (tr.rel_tick && tr.tick == tr.rel_tick) {
        tr.rel_tick = 0;
        acid_release();
    }
    if (tr.lead_rel && tr.tick == tr.lead_rel) {
        tr.lead_rel = 0;
        lead_release();
    }
    if (tr.tick % 6u == 0u)
        drum_step();
    tr.tick++;
}

/* ------------------------------------------------------------------- render --- */
static void zero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    while (n--)
        *b++ = 0;
}

void goa_init(void)                              /* everything from silence (a restart on the host keeps RAM) */
{
    uint32_t i;
    zero((void *)&goa, sizeof goa);
    zero(&tr, sizeof tr);
    zero(&av, sizeof av);
    zero(&ld, sizeof ld);
    zero(&pc, sizeof pc);
    zero(&kk, sizeof kk);
    zero(&bs, sizeof bs);
    zero(&hh, sizeof hh);
    zero(&rs, sizeof rs);
    zero(&dl, sizeof dl);
    zero(dly_l, sizeof dly_l);
    zero(dly_r, sizeof dly_r);
    goa.bpm = 145.0f;
    goa.cutoff = 0.32f;
    goa.reso = 0.72f;
    goa.envmod = 0.55f;
    goa.decay = 0.35f;
    goa.accent = 0.6f;
    goa.drive = 0.3f;
    goa.slide = 0.3f;
    goa.wave = WAVE_SAW;
    goa.dly_mix = 0.3f;
    goa.dly_fb = 0.45f;
    goa.dly_time = DLY_8D;
    goa.psy = 0.2f;
    goa.lvl[TR_KICK] = 0.85f;
    goa.lvl[TR_BASS] = 0.7f;
    goa.lvl[TR_HATS] = 0.45f;
    goa.lvl[TR_ACID] = 0.65f;
    goa.lvl[TR_LEAD] = 0.6f;
    goa.lvl[TR_PERC] = 0.6f;
    goa.lead_bright = 0.45f;
    goa.lead_decay = 0.4f;
    goa.bass_style = BASS_ROLL;
    for (i = 0; i < NTR; i++)
        goa.on[i] = 1;
    goa.scale = 0;
    goa.root = 40;                               /* E2: the bass on E1 */
    goa.length = 16;
    goa.step = goa.acid_step = goa.acid_note = -1;
    av.midi = ld.midi = -1;
    sm.cut = goa.cutoff;
    sm.reso = goa.reso;
    sm.env = goa.envmod;
    svf_set(&hh.hpc, 7200.0f, 0.8f, FS);
    svf_set(&hh.clc, 1250.0f, 1.6f, FS);
    hh.clap_t = 1.0f;                            /* no clap until one is played */
}

void goa_start(void) { tr.start_req = 1; }
void goa_stop(void) { tr.stop_req = 1; }

void goa_render(int32_t *lr, uint32_t n, float gain)
{
    uint32_t i;
    float tick_len, k_dec, k_acc_dec, k_wow, k_glide, k_aamp, k_kp, k_ka, k_ba, k_bf, k_ce, k_oe, k_cl1, k_cl2;
    float k_le, k_lf, k_pp, k_pa, dly_target, fb, send_lvl, lead_send, lv_k, lv_b, lv_h, lv_a, lv_l, lv_p, peak = 0.0f, drive, sqr;
    svf_c rsc;
    /* the transport's requests */
    if (tr.stop_req) {
        tr.stop_req = 0;
        if (tr.running)
            goa_midi(0x0Fu | 0xFCu << 8);
        tr.running = 0;
        acid_release();
        lead_release();
        goa.playing = 0;
        goa.step = goa.acid_step = -1;
    }
    if (tr.start_req) {
        tr.start_req = 0;
        tr.running = 1;
        tr.tick = 0;
        tr.step = tr.astep = -1;
        tr.bar = 0;
        goa.bar = 0;
        tr.rel_tick = tr.lead_rel = 0;
        tr.lfo = 0.75f;                          /* the LFO starts at its low point: the sweep opens over the bars */
        tr.tick_pos = 1e9f;                      /* the first tick at once */
        goa.playing = 1;
        goa_midi(0x0Fu | 0xFAu << 8);
    }
    /* the controls, once a block */
    tick_len = FS * 60.0f / (fm_clampf(goa.bpm, 60.0f, 200.0f) * 24.0f);
    k_dec = decay_k(0.12f + goa.decay * goa.decay * 2.2f);   /* filter decay 0.12 .. 2.3 s */
    k_acc_dec = decay_k(0.16f);                  /* accented notes: the short envelope */
    k_wow = decay_k(0.35f);
    k_glide = 1.0f - decay_k(0.012f + goa.slide * 0.14f);
    k_aamp = decay_k(1.6f);
    k_kp = decay_k(0.011f);
    k_ka = decay_k(0.075f + 0.18f * (145.0f / fm_maxf(goa.bpm, 60.0f)) * 0.6f);
    k_ba = decay_k(0.075f);
    k_bf = decay_k(0.035f);
    k_ce = decay_k(0.022f);
    k_oe = decay_k(0.13f);
    k_le = decay_k(0.05f + goa.lead_decay * goa.lead_decay * 0.9f);
    k_lf = decay_k(0.03f + goa.lead_decay * goa.lead_decay * 0.45f);
    k_pp = decay_k(0.03f);
    k_pa = decay_k(0.1f);
    k_cl1 = decay_k(0.0035f);
    k_cl2 = decay_k(0.085f);
    {
        static const float D16[NDLY] = {1.0f, 2.0f, 3.0f, 4.0f};
        dly_target = fm_minf(D16[goa.dly_time % NDLY] * tick_len * 6.0f, (float)(DLY_N - 4u));
        if (dl.d < 1.0f)
            dl.d = dly_target;
    }
    fb = goa.throw_ ? fm_maxf(goa.dly_fb, 0.82f) : goa.dly_fb * 0.92f;
    send_lvl = goa.throw_ ? 1.0f : goa.dly_mix;
    lv_k = goa.lvl[TR_KICK] * goa.lvl[TR_KICK] * 1.1f;
    lv_b = goa.lvl[TR_BASS] * goa.lvl[TR_BASS] * 0.9f;
    lv_h = goa.lvl[TR_HATS] * goa.lvl[TR_HATS] * 1.1f;
    lv_a = goa.lvl[TR_ACID] * goa.lvl[TR_ACID] * 1.1f;
    lv_l = goa.lvl[TR_LEAD] * goa.lvl[TR_LEAD] * 1.4f;
    lv_p = goa.lvl[TR_PERC] * goa.lvl[TR_PERC] * 1.1f;
    lead_send = goa.dly_mix * lv_l;
    drive = goa.drive;
    sqr = goa.wave == WAVE_SQR ? 1.0f : 0.0f;
    /* BUILD: up over ~8 s while held, down in ~0.3 s */
    goa.build_amt = goa.build ? fm_minf(goa.build_amt + (float)n * INV_FS / 8.0f, 1.0f)
                              : fm_maxf(goa.build_amt - (float)n * INV_FS / 0.3f, 0.0f);
    rs.amt = goa.build_amt;
    svf_set(&rsc, 350.0f * fm_exp2f(rs.amt * 4.6f), 3.0f, FS);

    for (i = 0; i < n; i++) {
        float acid = 0.0f, kick, bass, hats_l, hats_r, clap, lead = 0.0f, perc = 0.0f, riser, L, R, dlo_l, dlo_r, duck;
        if (tr.running) {
            tr.tick_pos += 1.0f;
            if (tr.tick_pos >= tick_len) {
                tr.tick_pos = tr.tick_pos > 2.0f * tick_len ? 0.0f : tr.tick_pos - tick_len;
                tick();
            }
            tr.lfo += 1.0f / (tick_len * 192.0f);   /* two bars a cycle */
            if (tr.lfo >= 1.0f)
                tr.lfo -= 1.0f;
        }
        sm.cut += (goa.cutoff - sm.cut) * 0.0015f;
        sm.reso += (goa.reso - sm.reso) * 0.0015f;
        sm.env += (goa.envmod - sm.env) * 0.0015f;

        /* ---- ACID ---- */
        if (av.sliding)
            av.pitch += (av.pitch_t - av.pitch) * k_glide;
        av.glvl += ((av.gate ? 1.0f : 0.0f) - av.glvl) * 0.012f;   /* ~2 ms: no clicks at the gate's edges */
        if (av.glvl > 1e-4f || av.gate) {
            float f = hz_note(av.pitch), dt = f * INV_FS, t = av.ph, osc, oct, fc, g, G, k, out = 0.0f;
            int os;
            av.ph += dt;
            if (av.ph >= 1.0f)
                av.ph -= 1.0f;
            osc = 2.0f * t - 1.0f - blep(t, dt);
            if (sqr > 0.0f) {
                float t2 = t + 0.5f;
                if (t2 >= 1.0f)
                    t2 -= 1.0f;
                osc = (t < 0.5f ? 0.9f : -0.9f) + 0.9f * (blep(t, dt) - blep(t2, dt));
            }
            /* the cutoff, in octaves over 60 Hz */
            oct = sm.cut * 6.6f + av.envf * sm.env * 5.2f + av.wow * av.acc * goa.accent * 1.8f +
                  goa.psy * 1.6f * fm_sin_turns(tr.lfo) + rs.amt * 3.0f;
            fc = 60.0f * fm_exp2f(fm_clampf(oct, -1.0f, 8.1f));
            g = fm_tanf(FM_PI * 0.5f * fm_minf(fc, 17000.0f) * INV_FS);   /* 2x oversampled */
            G = g / (1.0f + g);
            k = fm_minf(sm.reso * 3.95f + rs.amt * 0.35f + av.acc * goa.accent * 0.3f, 4.4f);
            for (os = 0; os < 2; os++) {
                float x, v, y;
                av.fb_hp = 0.9895f * (av.fb_hp + av.s[3] - av.fb_x);   /* ~150 Hz: the thin 303 resonance */
                av.fb_x = av.s[3];
                x = fm_tanhf(0.9f * osc - k * av.fb_hp);
                v = (x - av.s[0]) * G; y = v + av.s[0]; av.s[0] = y + v; x = y;
                v = (x - av.s[1]) * G; y = v + av.s[1]; av.s[1] = y + v; x = y;
                v = (x - av.s[2]) * G; y = v + av.s[2]; av.s[2] = y + v; x = y;
                v = (x - av.s[3]) * G; y = v + av.s[3]; av.s[3] = y + v;
                out += y;
            }
            out *= 0.5f * (1.0f + 0.22f * k);
            out *= av.glvl * av.enva * (0.62f + 0.55f * av.acc * goa.accent);
            out = fm_tanhf(out * (1.0f + 7.0f * drive)) * (1.0f - 0.45f * drive);
            av.dc_y = 0.9975f * (av.dc_y + out - av.dc_x);   /* ~18 Hz DC block */
            av.dc_x = out;
            acid = av.dc_y;
            av.envf *= av.acc > 0.0f ? k_acc_dec : k_dec;
            av.enva *= k_aamp;
        }
        av.wow *= k_wow;

        /* ---- KICK ---- */
        {
            float f = 46.0f + 300.0f * kk.penv * kk.penv;
            kk.ph += f * INV_FS;
            if (kk.ph >= 1.0f)
                kk.ph -= 1.0f;
            kick = fm_tanhf(1.9f * fm_sin_turns(kk.ph) * kk.aenv) + 0.35f * noise() * kk.click;
            kick *= kk.vel;
            kk.penv *= k_kp;
            kk.aenv *= k_ka;
            kk.click *= 0.93f;
            duck = 1.0f - 0.55f * kk.aenv;       /* a little pump on the acid */
        }

        /* ---- BASS ---- */
        if (bs.aenv > 1e-4f) {
            float dt = bs.freq * INV_FS, t = bs.ph, o;
            svf_c c;
            bs.ph += dt;
            if (bs.ph >= 1.0f)
                bs.ph -= 1.0f;
            o = 2.0f * t - 1.0f - blep(t, dt);
            svf_set(&c, 110.0f + 1500.0f * bs.fenv * bs.fenv, 0.9f, FS);
            o = svf_run(&bs.f, &c, o, 0);
            bs.alvl += (bs.aenv - bs.alvl) * 0.08f;   /* ~0.3 ms attack */
            bass = fm_tanhf(1.6f * o * bs.alvl * bs.vel);
            bs.aenv *= k_ba;
            bs.fenv *= k_bf;
        } else {
            bass = 0.0f;
            bs.alvl = 0.0f;
        }

        /* ---- HATS + CLAP ---- */
        {
            float nz = noise(), h = svf_run(&hh.hp, &hh.hpc, nz, 2), cn = svf_run(&hh.cl, &hh.clc, noise(), 1);
            float closed = h * hh.ce * hh.cv, open = h * hh.oe * 0.42f * hh.ov;
            hats_l = closed * 0.8f + open * 1.0f;
            hats_r = closed * 1.0f + open * 0.75f;
            hh.ce *= k_ce;
            hh.oe *= k_oe;
            if (hh.clap > 0.0f || hh.clap_t < 0.03f) {   /* three quick bursts, then the tail */
                float t0 = hh.clap_t;
                hh.clap_t += INV_FS;
                if ((t0 < 0.010f && hh.clap_t >= 0.010f) || (t0 < 0.020f && hh.clap_t >= 0.020f))
                    hh.clap = 1.0f;
                hh.clap *= hh.clap_t < 0.022f ? k_cl1 : k_cl2;
                if (hh.clap < 1e-4f)
                    hh.clap = 0.0f;
            }
            clap = cn * hh.clap * 1.3f * hh.clv;
        }

        /* ---- LEAD ---- */
        if (ld.env > 1e-4f) {
            float a, b;
            if (ld.cnt == 0u) {                  /* every 16 samples: the pitch and the filter */
                float f;
                ld.cnt = 16;
                if (ld.sliding)
                    ld.pitch += (ld.pitch_t - ld.pitch) * 0.03f;   /* ~12 ms */
                f = hz_note(ld.pitch) * INV_FS;
                ld.dt1 = f * 1.0045f;
                ld.dt2 = f * 0.9955f;
                svf_set(&ld.c, 260.0f * fm_exp2f(fm_minf(goa.lead_bright * 4.2f + ld.fenv * (2.2f + ld.acc * 0.8f), 5.9f)),
                        1.5f, FS);
            }
            ld.cnt--;
            a = 2.0f * ld.ph1 - 1.0f - blep(ld.ph1, ld.dt1);
            b = 2.0f * ld.ph2 - 1.0f - blep(ld.ph2, ld.dt2);
            ld.ph1 += ld.dt1;
            if (ld.ph1 >= 1.0f)
                ld.ph1 -= 1.0f;
            ld.ph2 += ld.dt2;
            if (ld.ph2 >= 1.0f)
                ld.ph2 -= 1.0f;
            ld.alvl += (ld.env - ld.alvl) * 0.03f;   /* ~0.8 ms attack */
            lead = svf_run(&ld.f, &ld.c, 0.5f * (a + b), 0) * ld.alvl * (0.75f + 0.4f * ld.acc);
            ld.env *= k_le;
            ld.fenv *= k_lf;
        }

        /* ---- PERC ---- */
        if (pc.aenv > 1e-4f) {
            pc.ph += pc.f0 * (1.0f + pc.sweep * pc.penv * pc.penv) * INV_FS;
            if (pc.ph >= 1.0f)
                pc.ph -= 1.0f;
            perc = fm_tanhf(1.5f * fm_sin_turns(pc.ph) * pc.aenv) * pc.vel;
            pc.penv *= k_pp;
            pc.aenv *= k_pa;
        }

        /* ---- the riser ---- */
        riser = rs.amt > 0.0f ? svf_run(&rs.f, &rsc, noise(), 1) * rs.amt * rs.amt * 0.5f : 0.0f;

        /* ---- the delay (the acid's send on the left, the lead's on the right) ---- */
        {
            float rp, fr, a, b, in_l, in_r;
            uint32_t ri;
            dl.d += (dly_target - dl.d) * 0.0004f;
            rp = (float)dl.w - dl.d + (float)DLY_N;
            ri = (uint32_t)rp;
            fr = rp - (float)ri;
            a = (float)dly_l[ri & (DLY_N - 1u)];
            b = (float)dly_l[(ri + 1u) & (DLY_N - 1u)];
            dlo_l = (a + (b - a) * fr) * (1.0f / 8192.0f);
            a = (float)dly_r[ri & (DLY_N - 1u)];
            b = (float)dly_r[(ri + 1u) & (DLY_N - 1u)];
            dlo_r = (a + (b - a) * fr) * (1.0f / 8192.0f);
            /* the repeats darken and thin out: a low-pass (~3.4 kHz) and a high-pass (~180 Hz) in the loop */
            dl.lp_l += (dlo_l - dl.lp_l) * 0.38f;
            dl.lp_r += (dlo_r - dl.lp_r) * 0.38f;
            dl.hp_l = 0.9746f * (dl.hp_l + dl.lp_l - dl.hx_l);
            dl.hx_l = dl.lp_l;
            dl.hp_r = 0.9746f * (dl.hp_r + dl.lp_r - dl.hx_r);
            dl.hx_r = dl.lp_r;
            in_l = fm_tanhf(acid * send_lvl * lv_a + dl.hp_r * fb);   /* ping-pong: the left feeds the right */
            in_r = fm_tanhf(lead * lead_send + dl.hp_l * fb);
            dly_l[dl.w] = (int16_t)(fm_clampf(in_l, -3.99f, 3.99f) * 8192.0f);
            dly_r[dl.w] = (int16_t)(fm_clampf(in_r, -3.99f, 3.99f) * 8192.0f);
            dl.w = (dl.w + 1u) & (DLY_N - 1u);
        }

        /* ---- the mix ---- */
        {
            float a = (acid * lv_a + lead * lv_l) * duck, p = perc * lv_p, wet = 1.25f * duck;
            L = kick * lv_k + bass * lv_b + (hats_l + clap) * lv_h + a + dlo_l * wet + riser + p * 0.8f;
            R = kick * lv_k + bass * lv_b + (hats_r + clap) * lv_h + a + dlo_r * wet + riser * 0.9f + p;
            L = fm_tanhf(L * 0.75f);
            R = fm_tanhf(R * 0.75f);
            peak = fm_maxf(peak, fm_maxf(fm_fabsf(L), fm_fabsf(R)));
            lr[2u * i] = (int32_t)(L * gain);
            lr[2u * i + 1u] = (int32_t)(R * gain);
        }
    }
    av.s[0] = fm_flush(av.s[0]);
    av.s[1] = fm_flush(av.s[1]);
    av.s[2] = fm_flush(av.s[2]);
    av.s[3] = fm_flush(av.s[3]);
    goa.meter = peak;
}

/* ---------------------------------------------------------------- generator --- */
static uint32_t gen_s;
static uint32_t gen_rnd(void)
{
    gen_s ^= gen_s << 13;
    gen_s ^= gen_s >> 17;
    gen_s ^= gen_s << 5;
    return gen_s;
}
static float gen_f(void) { return (float)(gen_rnd() >> 8) * (1.0f / 16777216.0f); }

/* a degree for a Goa acid line: mostly the root and the flat second, the octave, the fifth; spread reaches further */
static int8_t gen_degree(float spread)
{
    static const int8_t DEG[] = {0, 1, 7, 2, 4, 3, 5, 8, -1, 6, 9, -3};
    static const float W[] = {30, 14, 11, 7, 9, 6, 5, 4, 4, 3, 2, 2};
    float sum = 0.0f, r, w[12];
    uint32_t i;
    for (i = 0; i < 12u; i++) {
        w[i] = W[i] * (i < 2u ? 1.0f - 0.5f * spread : 0.6f + 1.2f * spread);
        sum += w[i];
    }
    r = gen_f() * sum;
    for (i = 0; i < 12u; i++) {
        r -= w[i];
        if (r <= 0.0f)
            return DEG[i];
    }
    return 0;
}

void goa_generate(goa_step_t *p, uint32_t seed, float density, float spread)
{
    uint32_t i, accents = 0;
    gen_s = seed * 2654435761u + 0x6D2B79F5u;
    if (!gen_s)
        gen_s = 1;
    for (i = 0; i < GOA_STEPS; i++) {
        float pg = 0.42f + 0.55f * density + ((i & 3u) == 0u ? 0.15f : 0.0f);
        p[i].fl = 0;
        if (i == 0u || gen_f() < pg)
            p[i].fl |= ST_GATE;
        p[i].deg = (i > 0u && gen_f() < 0.3f) ? p[i - 1u].deg : gen_degree(spread);
        if (i == 0u)
            p[i].deg = 0;
        if (gen_f() < ((i & 3u) == 0u ? 0.32f : 0.18f)) {
            p[i].fl |= ST_ACC;
            accents++;
        }
        if (gen_f() < 0.13f + 0.12f * spread)
            p[i].fl |= ST_SLIDE;
    }
    if (!accents)
        p[(gen_rnd() >> 4) % GOA_STEPS].fl |= ST_ACC;
}

void goa_mutate(goa_step_t *p, uint32_t seed, uint32_t len)
{
    uint32_t n, k;
    gen_s = seed * 2246822519u + 0x85EBCA6Bu;
    if (!gen_s)
        gen_s = 1;
    if (len < 1u || len > GOA_STEPS)
        len = GOA_STEPS;
    n = 2u + (gen_rnd() >> 7) % 2u;
    for (k = 0; k < n; k++) {
        uint32_t i = (gen_rnd() >> 5) % len;
        float r = gen_f();
        if (r < 0.5f)
            p[i].deg = (int8_t)(gen_f() < 0.35f ? 0 : p[i].deg + (gen_f() < 0.5f ? -1 : 1));
        else if (r < 0.75f)
            p[i].fl ^= ST_ACC;
        else if (r < 0.9f)
            p[i].fl ^= ST_SLIDE;
        else if (i != 0u)
            p[i].fl ^= ST_GATE;
        if (p[i].deg < -7)
            p[i].deg = -7;
        if (p[i].deg > 14)
            p[i].deg = 14;
    }
}

/* the lead: chord tones over half a bar, then the same again with a few changes */
void goa_generate_lead(goa_step_t *p, uint32_t seed)
{
    static const int8_t DEG[8] = {0, 2, 4, 7, 4, 9, 2, 1};
    uint32_t i;
    gen_s = seed * 3266489917u + 0x27D4EB2Fu;
    if (!gen_s)
        gen_s = 1;
    for (i = 0; i < GOA_STEPS; i++) {
        if (i >= 8u && gen_f() < 0.7f) {
            p[i] = p[i - 8u];
            continue;
        }
        p[i].deg = DEG[(gen_rnd() >> 6) & 7u];
        p[i].fl = gen_f() < ((i & 3u) == 0u ? 0.35f : 0.5f) ? ST_GATE : 0;
        if (gen_f() < 0.2f)
            p[i].fl |= ST_ACC;
        if (gen_f() < 0.08f)
            p[i].fl |= ST_SLIDE;
    }
    p[2].fl |= ST_GATE;                          /* never an empty line */
}

void goa_default_drum(uint32_t lane, uint8_t *p)
{
    uint32_t i;
    for (i = 0; i < GOA_STEPS; i++) {
        uint32_t q = i & 3u;
        p[i] = lane == LN_KICK ? q == 0u
             : lane == LN_BASS ? goa_bass_preset(BASS_ROLL, i)
             : lane == LN_HATS ? (q == 2u ? HS_OPEN : i == 4u || i == 12u ? HS_BOTH : HS_CLOSED)
             : 0;
    }
}

void goa_generate_drum(uint32_t lane, uint8_t *p, uint32_t seed)
{
    uint32_t i, r;
    gen_s = seed * 668265263u + 0x165667B1u + lane;
    if (!gen_s)
        gen_s = 1;
    goa_default_drum(lane, p);
    r = gen_rnd() >> 8;
    for (i = 0; i < GOA_STEPS; i++) {
        float x = gen_f();
        uint32_t q = i & 3u;
        if (lane == LN_KICK) {                   /* four on the floor, now and then a pick-up */
            if ((i == 14u && (r & 1u)) || (i == 11u && (r & 6u) == 0u))
                p[i] = 1;
        } else if (lane == LN_BASS) {
            if (p[i] && x < 0.12f)
                p[i] = 0;
            else if (p[i] && x < 0.36f)
                p[i] = (uint8_t)(BS_2ND + (gen_rnd() >> 9) % 3u);
        } else if (lane == LN_HATS) {
            if (p[i] == HS_CLOSED && x < 0.35f)
                p[i] = 0;
            else if (q != 2u && x > 0.93f)
                p[i] = HS_CLAP;
        } else if (x < (q == 0u ? 0.1f : 0.38f)) {
            p[i] = (uint8_t)(PS_LOW + (gen_rnd() >> 9) % 4u);
        }
        if (p[i] && lane != LN_KICK && gen_f() < 0.15f)
            p[i] |= DS_ACC;
    }
    if (lane == LN_PERC && !(p[3] & DS_SOUND))
        p[3] = PS_HIGH;                          /* never an empty lane */
}

void goa_mutate_drum(uint32_t lane, uint8_t *p, uint32_t seed)
{
    uint32_t k;
    gen_s = seed * 374761393u + 0x9E3779B1u;
    if (!gen_s)
        gen_s = 1;
    for (k = 0; k < 2u; k++) {
        uint32_t i = 1u + (gen_rnd() >> 5) % (GOA_STEPS - 1u);   /* the one stays */
        if ((p[i] & DS_SOUND) && gen_f() < 0.5f)
            p[i] = 0;
        else
            p[i] = (uint8_t)(1u + (gen_rnd() >> 9) % GOA_NSOUND[lane]);
    }
}
