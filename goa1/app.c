/* SPDX-License-Identifier: MPL-2.0 */
/* GOA-1: the app. The panel, the screen, the bank of grooves; the sound is dsp/goa_dsp.c.
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in scope.
 *
 *   PLAY            start / stop                     MASTER     volume
 *   FX SEL ENV LFO  KICK BASS HATS ACID on / off      ALGO       tempo
 *   SEQ             a new acid line                   PRESET     groove 1..16 (at the next bar while playing)
 *   ARP             mutate the line (a few steps)     SELECT     page: ACID TONE SPACE MIX GROOVE
 *   REC (hold)      BUILD: the riser                  K1..K4     the page's four controls
 *   GLO (hold)      THROW: the acid into the delay    keys       the root (the whole groove moves)
 *   OCT- / OCT+     the acid's octave                 SAVE       the groove into its slot
 *   EDIT            step edit: K1 step, K2 note, K3 accent, K4 slide, keys play notes in, REC rest
 *   HOME            back to the ACID page (and out of EDIT)
 */
#include "fastmath.h"
#include "dsp/goa_dsp.h"

/* ---------------------------------------------------------------- controls --- */
enum { C_CUT, C_RESO, C_ENV, C_DEC, C_ACC, C_DRV, C_SLD, C_WAVE, C_DMIX, C_DFB, C_DTIME, C_PSY,
       C_LK, C_LB, C_LH, C_LA, C_SCALE, C_LEN, C_BASS, C_WILD, NCTL };
enum { K_CONT, K_LIST, K_NUM };
typedef struct {
    const char *name;
    uint8_t kind, lo, hi;                /* K_CONT 0..64; K_LIST an index into names; K_NUM lo..hi */
    const char *const *names;
} ctl_t;
static const char *const WAVE_NAMES[] = {"SAW", "SQUARE"};
static const char *const DTIME_NAMES[] = {"1/16", "1/8", "3/16", "1/4"};
static const char *const BASS_NAMES[] = {"ROLL", "GALLOP", "OFFBEAT"};
static const ctl_t CTL[NCTL] = {
    {"CUTOFF", K_CONT, 0, 64, 0},   {"RESO", K_CONT, 0, 64, 0},      {"ENV MOD", K_CONT, 0, 64, 0},
    {"DECAY", K_CONT, 0, 64, 0},    {"ACCENT", K_CONT, 0, 64, 0},    {"DRIVE", K_CONT, 0, 64, 0},
    {"SLIDE", K_CONT, 0, 64, 0},    {"WAVE", K_LIST, 0, 1, WAVE_NAMES},
    {"DELAY", K_CONT, 0, 64, 0},    {"FEEDBK", K_CONT, 0, 64, 0},    {"TIME", K_LIST, 0, 3, DTIME_NAMES},
    {"PSY LFO", K_CONT, 0, 64, 0},
    {"KICK", K_CONT, 0, 64, 0},     {"BASS", K_CONT, 0, 64, 0},      {"HATS", K_CONT, 0, 64, 0},
    {"ACID", K_CONT, 0, 64, 0},
    {"SCALE", K_LIST, 0, GOA_NSCALES - 1, GOA_SCALE_NAME}, {"LENGTH", K_NUM, 4, 16, 0},
    {"BASS", K_LIST, 0, 2, BASS_NAMES}, {"WILD", K_CONT, 0, 64, 0},
};
#define NPAGES 5
static const char *const PAGE_NAME[NPAGES] = {"ACID", "TONE", "SPACE", "MIX", "GROOVE"};
static const uint8_t PAGE_CTL[NPAGES][4] = {
    {C_CUT, C_RESO, C_ENV, C_DEC},
    {C_ACC, C_DRV, C_SLD, C_WAVE},
    {C_DMIX, C_DFB, C_DTIME, C_PSY},
    {C_LK, C_LB, C_LH, C_LA},
    {C_SCALE, C_LEN, C_BASS, C_WILD},
};

/* ------------------------------------------------------------------- bank --- */
#define NSLOTS 16
#define BANK_MAGIC 0x474F4131u           /* "GOA1" */
typedef struct {                         /* one groove: the acid line and every control */
    goa_step_t pat[GOA_STEPS];
    uint8_t v[NCTL];
    uint8_t bpm;                         /* 100 .. 180 */
    int8_t root;                         /* the acid's root, MIDI 38 .. 49 */
    int8_t oct;                          /* -1 .. +1 */
    uint8_t on;                          /* bit TR_*: the part plays */
    uint32_t seed;                       /* the generator's last seed */
} scene_t;
typedef struct {
    uint32_t magic;
    uint8_t cur;                         /* the slot in use */
    uint8_t theme;
    uint8_t rsv[2];
    scene_t sc[NSLOTS];
} bank_t;
_Static_assert(sizeof(bank_t) <= PLAT_STORE_MAX, "the bank fits one store object");

static bank_t bank;                      /* what is saved */
static scene_t cur;                      /* what plays: the slot's groove as edited */
static uint8_t dirty;                    /* cur differs from bank.sc[bank.cur] */
static volatile uint8_t panic;

static float cont(uint32_t c) { return (float)cur.v[c] * (1.0f / 64.0f); }

/* the groove into the engine */
static void apply(void)
{
    uint32_t t, f;
    goa.cutoff = cont(C_CUT);
    goa.reso = cont(C_RESO);
    goa.envmod = cont(C_ENV);
    goa.decay = cont(C_DEC);
    goa.accent = cont(C_ACC);
    goa.drive = cont(C_DRV);
    goa.slide = cont(C_SLD);
    goa.wave = cur.v[C_WAVE];
    goa.dly_mix = cont(C_DMIX);
    goa.dly_fb = cont(C_DFB);
    goa.dly_time = cur.v[C_DTIME];
    goa.psy = cont(C_PSY);
    goa.lvl[TR_KICK] = cont(C_LK);
    goa.lvl[TR_BASS] = cont(C_LB);
    goa.lvl[TR_HATS] = cont(C_LH);
    goa.lvl[TR_ACID] = cont(C_LA);
    goa.scale = cur.v[C_SCALE];
    goa.length = cur.v[C_LEN];
    goa.bass_style = cur.v[C_BASS];
    goa.bpm = (float)cur.bpm;
    goa.root = cur.root;
    goa.acid_oct = cur.oct;
    for (t = 0; t < NTR; t++)
        goa.on[t] = (uint8_t)((cur.on >> t) & 1u);
    f = plat_lock();
    goa_set_pattern(cur.pat);
    plat_unlock(f);
}

static void pattern_to_engine(void)
{
    uint32_t f = plat_lock();
    goa_set_pattern(cur.pat);
    plat_unlock(f);
}

static void scene_check(scene_t *s)      /* a groove from the flash, made safe whatever it holds */
{
    uint32_t i;
    for (i = 0; i < NCTL; i++)
        s->v[i] = (uint8_t)clamp(s->v[i], CTL[i].lo, CTL[i].hi);
    for (i = 0; i < GOA_STEPS; i++) {
        s->pat[i].deg = (int8_t)clamp(s->pat[i].deg, -7, 14);
        s->pat[i].fl &= ST_GATE | ST_ACC | ST_SLIDE;
    }
    s->bpm = (uint8_t)clamp(s->bpm, 100, 180);
    s->root = (int8_t)clamp(s->root, 38, 49);
    s->oct = (int8_t)clamp(s->oct, -1, 1);
    s->on &= (1u << NTR) - 1u;
}

static float wild(void) { return cont(C_WILD); }

/* the factory grooves: sixteen ready to play, in the classic keys and scales */
static void scene_factory(scene_t *s, uint32_t i)
{
    static const int8_t ROOT[NSLOTS] = {40, 42, 40, 38, 43, 40, 45, 41, 40, 42, 44, 39, 40, 47, 43, 40};
    static const uint8_t SCALE[NSLOTS] = {0, 1, 0, 2, 0, 4, 0, 3, 1, 0, 2, 0, 5, 1, 4, 0};
    static const uint8_t BPM[NSLOTS] = {145, 142, 148, 138, 145, 150, 140, 146, 144, 147, 139, 145, 136, 149, 143, 145};
    static const uint8_t DEF[NCTL] = {18, 46, 36, 22, 40, 18, 18, 0, 26, 34, 2, 12, 56, 46, 34, 52, 0, 16, 0, 26};
    uint32_t c;
    for (c = 0; c < NCTL; c++)
        s->v[c] = DEF[c];
    s->v[C_SCALE] = SCALE[i];
    s->v[C_WAVE] = (uint8_t)((i % 5u) == 3u);
    s->v[C_CUT] = (uint8_t)(14u + (i * 7u) % 14u);
    s->v[C_RESO] = (uint8_t)(40u + (i * 5u) % 18u);
    s->v[C_DRV] = (uint8_t)(10u + (i * 11u) % 30u);
    s->v[C_BASS] = (uint8_t)(i % 7u == 5u ? BASS_GALLOP : BASS_ROLL);
    s->v[C_LEN] = (uint8_t)(i == 6u ? 12u : i == 11u ? 14u : 16u);
    s->v[C_DTIME] = (uint8_t)(i % 4u == 1u ? DLY_8 : DLY_8D);
    s->bpm = BPM[i];
    s->root = ROOT[i];
    s->oct = 0;
    s->on = (1u << NTR) - 1u;
    s->seed = 1000u + i * 37u;
    goa_generate(s->pat, s->seed, 0.35f + 0.04f * (float)(i % 6u), s->v[C_WILD] * (1.0f / 64.0f));
}

static void bank_factory(void)
{
    uint32_t i;
    bank.magic = BANK_MAGIC;
    bank.cur = 0;
    bank.theme = APP_PALETTE;
    for (i = 0; i < NSLOTS; i++)
        scene_factory(&bank.sc[i], i);
}

static void bank_load(void)
{
    uint32_t i;
    if (plat_store_load(OBJ_BANK, &bank, sizeof bank) != (int)sizeof bank || bank.magic != BANK_MAGIC) {
        bank_factory();
        return;
    }
    bank.cur %= NSLOTS;
    for (i = 0; i < NSLOTS; i++)
        scene_check(&bank.sc[i]);
}

static int scene_same(const scene_t *a, const scene_t *b)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    uint32_t i;
    for (i = 0; i < sizeof(scene_t); i++)
        if (x[i] != y[i])
            return 0;
    return 1;
}

static void mark(void) { dirty = !scene_same(&cur, &bank.sc[bank.cur]); }

void app_init(void)
{
    goa_init();
    bank_load();
    cur = bank.sc[bank.cur];
    apply();
}

/* ------------------------------------------------------------- sound, MIDI --- */
void goa_midi(uint32_t pkt) { plat_midi_send(pkt, TO_USB); }

static volatile int32_t midi_root = -1;  /* a note in: the new root (the UI takes it) */
static volatile uint8_t midi_play = 0;   /* 1 start, 2 stop (the UI takes it) */

static void midi_in(void)                /* audio interrupt */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24;
        if ((st & 0xF0u) == 0x90u && d2)
            midi_root = (int32_t)d1;
        else if (st == 0xFAu)
            midi_play = 1;
        else if (st == 0xFCu)
            midi_play = 2;
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    midi_in();
    if (panic) {
        uint32_t i;
        for (i = 0; i < 2u * n; i++)
            lr[i] = 0;
        return;
    }
    goa_render(lr, n, (float)master_q12 * (8300000.0f / 4096.0f));
}

void app_panic(void)
{
    panic = 1;
    goa_stop();
}

/* --------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];
    uint32_t msg_until;
    uint32_t btn;
    uint32_t keys;
    uint8_t page, edit, cursor;
    int32_t pending;                     /* a slot to load at the next bar (-1 none) */
    uint32_t pending_bar;
    uint32_t rec_t;                      /* REC down (edit: a tap is a rest) */
    uint8_t r_head, r_pat, r_trk, r_page;   /* the bands to draw again */
    int32_t shown_step, shown_astep, shown_bar;
    uint8_t shown_build, shown_play;
    uint32_t turned_at[4];
} ui;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}
static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}
static const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1100u;
    ui.r_head = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static void value_text(uint32_t c, char *t)
{
    if (CTL[c].kind == K_LIST)
        t[0] = 0, text_cat(t, CTL[c].names[cur.v[c]]);
    else if (CTL[c].kind == K_NUM)
        int_text(cur.v[c], t);
    else
        int_text((int32_t)cur.v[c] * 100 / 64, t);
}

static void ctl_turn(uint32_t c, int32_t e)
{
    char t[16];
    int32_t v = clamp((int32_t)cur.v[c] + e, CTL[c].lo, CTL[c].hi);
    if (v == cur.v[c])
        return;
    cur.v[c] = (uint8_t)v;
    apply();
    mark();
    ui.r_page = 1;
    if (c == C_SCALE || c == C_LEN)
        ui.r_pat = ui.r_head = 1;
    value_text(c, t);
    if (ann_on())
        app_say(CTL[c].name, t);
}

static void slot_load(uint32_t s)
{
    bank.cur = (uint8_t)(s % NSLOTS);
    cur = bank.sc[bank.cur];
    apply();
    dirty = 0;
    ui.r_head = ui.r_pat = ui.r_trk = ui.r_page = 1;
}

static void new_line(void)
{
    cur.seed = cur.seed * 1103515245u + 12345u + plat_ms();
    goa_generate(cur.pat, cur.seed, 0.3f + 0.5f * wild(), wild());
    pattern_to_engine();
    mark();
    ui.r_pat = 1;
    app_say("NEW", "ACID LINE");
}

static void mutate(void)
{
    cur.seed = cur.seed * 1664525u + 1013904223u + plat_ms();
    goa_mutate(cur.pat, cur.seed, cur.v[C_LEN]);
    pattern_to_engine();
    mark();
    ui.r_pat = 1;
    app_say("MUTATE", "");
}

static void set_root(int32_t note)       /* any note: its pitch class, in the acid's window (D2 .. C#3) */
{
    int32_t r = 38 + ((note - 38) % 12 + 12) % 12;
    if (r == cur.root)
        return;
    cur.root = (int8_t)r;
    goa.root = cur.root;
    mark();
    ui.r_head = 1;
    if (!goa.playing || ann_on())
        app_say("ROOT", NOTE_NAME[r % 12]);
}

/* edit: a key's note to the nearest scale degree at or below it, around the keyboard's middle (E4 = the root) */
static int32_t note_degree(int32_t keynote)
{
    int32_t want = keynote - (cur.root + 24), d, best = 0;
    for (d = -7; d <= 14; d++)
        if (goa_degree_note(d) <= want)
            best = d;
    return best;
}

static void transport(int play)
{
    if (play) {
        goa_start();
        app_say("PLAY", "");
    } else {
        goa_stop();
        app_say("STOP", "");
    }
    ui.r_head = 1;
}

static void input(void)
{
    uint32_t btn = plat_buttons(), keys = plat_keys(), pressed = btn & ~ui.btn, released = ui.btn & ~btn, k;
    int32_t e;
    static const uint8_t MUTE_BTN[NTR] = {B_FX, B_SEL, B_ENV, B_LFO};
    static const char *const TR_NAME[NTR] = {"KICK", "BASS", "HATS", "ACID"};

    if (midi_root >= 0) {                /* MIDI in: a note moves the root, start / stop the transport */
        set_root(midi_root);
        midi_root = -1;
    }
    if (midi_play) {
        transport(midi_play == 1);
        midi_play = 0;
    }
    for (k = 0; k < NTR; k++)            /* the parts on and off */
        if (pressed >> MUTE_BTN[k] & 1u) {
            cur.on ^= 1u << k;
            goa.on[k] = (uint8_t)((cur.on >> k) & 1u);
            mark();
            ui.r_trk = 1;
            app_say(TR_NAME[k], goa.on[k] ? "ON" : "OFF");
        }
    if (pressed >> B_PLAY & 1u)
        transport(!goa.playing);
    if (pressed >> B_SEQ & 1u)
        new_line();
    if (pressed >> B_ARP & 1u)
        mutate();
    if (pressed >> B_EDIT & 1u) {
        ui.edit = (uint8_t)!ui.edit;
        ui.r_pat = ui.r_page = 1;
        app_say("EDIT", ui.edit ? "ON" : "OFF");
    }
    if (pressed >> B_HOME & 1u) {
        ui.page = 0;
        ui.edit = 0;
        ui.r_pat = ui.r_page = 1;
    }
    if (pressed >> B_SAVE & 1u) {
        bank.sc[bank.cur] = cur;
        if (plat_store_save(OBJ_BANK, &bank, sizeof bank) == 0) {
            dirty = 0;
            app_say("SAVED", "");
        } else {
            app_say("SAVE", "FAILED");
        }
    }
    if (pressed >> B_OCTDN & 1u || pressed >> B_OCTUP & 1u) {
        int32_t o = clamp(cur.oct + (pressed >> B_OCTUP & 1u ? 1 : -1), -1, 1);
        char t[4] = {o < 0 ? '-' : '+', (char)('0' + (o < 0 ? -o : o)), 0, 0};
        cur.oct = (int8_t)o;
        goa.acid_oct = cur.oct;
        mark();
        app_say("OCTAVE", t);
    }
    /* REC: held, the BUILD; in EDIT a tap makes the step a rest (or plays it again) */
    if (pressed >> B_REC & 1u)
        ui.rec_t = plat_ms();
    if (btn >> B_REC & 1u)
        goa.build = (uint8_t)(!ui.edit || plat_ms() - ui.rec_t > 400u);
    if (released >> B_REC & 1u) {
        if (ui.edit && plat_ms() - ui.rec_t <= 400u) {
            cur.pat[ui.cursor].fl ^= ST_GATE;
            pattern_to_engine();
            mark();
            ui.r_pat = 1;
            app_say("STEP", cur.pat[ui.cursor].fl & ST_GATE ? "ON" : "REST");
        }
        goa.build = 0;
    }
    goa.throw_ = (uint8_t)(btn >> B_GLO & 1u);

    /* the keys: the root, or in EDIT the cursor's note */
    for (k = 0; k < NKEYS; k++)
        if ((keys >> k & 1u) && !(ui.keys >> k & 1u)) {
            int32_t note = 53 + (int32_t)k;
            if (ui.edit) {
                goa_step_t *s = &cur.pat[ui.cursor];
                s->deg = (int8_t)note_degree(note);
                s->fl |= ST_GATE;
                pattern_to_engine();
                mark();
                ui.cursor = (uint8_t)((ui.cursor + 1u) % cur.v[C_LEN]);
                ui.r_pat = ui.r_page = 1;
            } else {
                set_root(note);
            }
        }

    /* the encoders */
    if ((e = plat_enc(EN_ALGO)) != 0) {  /* tempo */
        char t[8];
        cur.bpm = (uint8_t)clamp(cur.bpm + e, 100, 180);
        goa.bpm = (float)cur.bpm;
        mark();
        ui.r_head = 1;
        int_text(cur.bpm, t);
        if (ann_on())
            app_say("TEMPO", t);
    }
    if ((e = plat_enc(EN_PRESET)) != 0) {
        if (btn >> B_GLO & 1u) {         /* GLO held: the screen's colours */
            bank.theme = (uint8_t)((bank.theme + (uint32_t)(e > 0 ? 1 : NPALETTES - 1)) % NPALETTES);
            palette_set(bank.theme);
            ui.r_head = ui.r_pat = ui.r_trk = ui.r_page = 1;
            app_say("THEME", PALETTES[bank.theme].name);
        } else {
            int32_t s = ((ui.pending >= 0 ? ui.pending : (int32_t)bank.cur) + e) % NSLOTS;
            char t[8];
            if (s < 0)
                s += NSLOTS;
            int_text(s + 1, t);
            if (goa.playing) {           /* at the next bar: the groove changes on the one */
                ui.pending = s;
                ui.pending_bar = goa.bar;
                app_say("NEXT", t);
            } else {
                slot_load((uint32_t)s);
                app_say("GROOVE", t);
            }
        }
    }
    if ((e = plat_enc(EN_SELECT)) != 0 && !ui.edit) {
        ui.page = (uint8_t)((ui.page + (uint32_t)(e > 0 ? 1 : NPAGES - 1)) % NPAGES);
        ui.r_page = 1;
        if (ann_on())
            app_say("PAGE", PAGE_NAME[ui.page]);
    }
    for (k = 0; k < 4u; k++) {
        if ((e = plat_enc(EN_K1 + (int)k)) == 0)
            continue;
        ui.turned_at[k] = plat_ms();
        if (ui.edit) {                   /* K1 step, K2 note, K3 accent, K4 slide */
            goa_step_t *s = &cur.pat[ui.cursor];
            if (k == 0u)
                ui.cursor = (uint8_t)((ui.cursor + cur.v[C_LEN] * 4u + (uint32_t)e) % cur.v[C_LEN]);
            else if (k == 1u) {
                s->deg = (int8_t)clamp(s->deg + e, -7, 14);
                s->fl |= ST_GATE;
            } else if (k == 2u)
                s->fl = (uint8_t)(e > 0 ? s->fl | ST_ACC : s->fl & ~ST_ACC);
            else
                s->fl = (uint8_t)(e > 0 ? s->fl | ST_SLIDE : s->fl & ~ST_SLIDE);
            pattern_to_engine();
            mark();
            ui.r_pat = ui.r_page = 1;
        } else {
            ctl_turn(PAGE_CTL[ui.page][k], e);
        }
    }

    /* a pending groove: on the bar */
    if (ui.pending >= 0 && (!goa.playing || goa.bar != ui.pending_bar)) {
        char t[8];
        int_text(ui.pending + 1, t);
        slot_load((uint32_t)ui.pending);
        ui.pending = -1;
        if (ann_on())
            app_say("GROOVE", t);
    }
    if (btn != ui.btn)
        ui.r_trk = 1;
    ui.btn = btn;
    ui.keys = keys;
}

static void lights(void)
{
    uint32_t lit = 0, dimb, lk = 0, dk = 0, k;
    int32_t n = goa.acid_note;
    static const uint8_t MUTE_BTN[NTR] = {B_FX, B_SEL, B_ENV, B_LFO};
    for (k = 0; k < NTR; k++)
        if (cur.on >> k & 1u)
            lit |= 1u << MUTE_BTN[k];
    if (ui.edit)
        lit |= 1u << B_EDIT;
    if (dirty)
        lit |= 1u << B_SAVE;
    if (goa.throw_)
        lit |= 1u << B_GLO;
    if (goa.build)
        lit |= 1u << B_REC;
    if (goa.playing && (goa.step & 3) == 0)   /* PLAY: green, lit on the beat */
        lit |= LED_PLAY_GREEN;
    dimb = ((1u << NB) - 1u) | (goa.playing ? LED_PLAY_GREEN : 0u);
    for (k = 0; k < NKEYS; k++)          /* the root's keys glow */
        if ((53 + (int32_t)k) % 12 == cur.root % 12)
            dk |= 1u << k;
    if (ui.edit) {                       /* the cursor's note */
        const goa_step_t *s = &cur.pat[ui.cursor];
        int32_t kn = cur.root + 24 + goa_degree_note(s->deg) - 53;
        if ((s->fl & ST_GATE) && kn >= 0 && kn < NKEYS)
            lk |= 1u << kn;
    } else if (n >= 0) {                 /* the acid's note, two octaves up on the keys */
        int32_t kn = n + 24 - 12 * cur.oct - 53;
        if (kn >= 0 && kn < NKEYS)
            lk |= 1u << kn;
    }
    plat_lights(lit, lk, dimb, dk, 1);
}

/* ------------------------------------------------------------------ screen --- */
static void draw_head(void)
{
    char t[24];
    uint32_t now = plat_ms();
    int32_t x;
    cv_begin(240, 30, C_BLACK);
    if (now < ui.msg_until) {
        x = cv_text(8, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        t[0] = 'G';
        int_text(bank.cur + 1, t + 1);
        if (bank.cur < 9u)
            t[2] = t[1], t[1] = '0', t[3] = 0;
        x = cv_text(8, 6, &FONT_B, t, dirty ? C_AMB : C_HI);
        if (ui.pending >= 0) {
            char p[8] = ">";
            int_text(ui.pending + 1, p + 1);
            x = cv_text(x + 4, 10, &FONT_XS, p, C_WHITE);
        }
        x = cv_text(x + 10, 6, &FONT_B, NOTE_NAME[cur.root % 12], C_WHITE);
        cv_text(x + 6, 10, &FONT_XS, GOA_SCALE_NAME[cur.v[C_SCALE]], C_GRAY);
        int_text(cur.bpm, t);
        x = 232 - text_w(&FONT_XS, "BPM");
        cv_text(x, 10, &FONT_XS, "BPM", C_GRAY);
        cv_text(x - 4 - text_w(&FONT_B, t), 6, &FONT_B, t, C_WHITE);
    }
    if (goa.playing) {                   /* a small triangle at the left edge while it plays */
        int32_t r;
        for (r = 0; r < 9; r++)
            cv_rect(0, 10 + r, r < 5 ? r + 1 : 9 - r, 1, C_HI);
    }
    cv_rect(0, 29, 240, 1, C_LINE);
    cv_blit(0, 0);
}

/* the acid line: 16 columns; a note's height its pitch, accents bright and tall, slides joined, rests a dot */
#define PX0 8
#define PW 14
#define PY 4
#define PH 78
static int32_t deg_y(int32_t deg) { return PY + PH - 6 - (deg + 7) * (PH - 8) / 21; }

static void draw_pat(void)
{
    char t[8];
    int32_t i, len = cur.v[C_LEN], as = goa.playing ? goa.acid_step : -1;
    cv_begin(240, 104, C_BLACK);
    for (i = 0; i < GOA_STEPS; i++) {
        int32_t x = PX0 + i * PW;
        if (i == as)
            cv_rect(x, PY, PW - 1, PH, C_LINE);
        if ((i & 3) == 0)
            cv_rect(x, PY + PH + 2, 1, 5, C_DIM);
    }
    {                                    /* the root's line */
        int32_t y = deg_y(0) + 2;
        for (i = 0; i < 232; i += 4)
            cv_rect(PX0 + i, y, 2, 1, C_LINE);
    }
    for (i = 0; i < GOA_STEPS; i++) {
        const goa_step_t *s = &cur.pat[i];
        int32_t x = PX0 + i * PW, y = deg_y(s->deg), on = i < len;
        uint16_t c = !on ? C_LINE : (s->fl & ST_ACC) ? C_HI : C_AMB;
        if (i == as && on)
            c = C_WHITE;
        if (!(s->fl & ST_GATE)) {
            cv_rect(x + 5, PY + PH - 4, 3, 3, on ? C_DIM : C_LINE);
            continue;
        }
        if (s->fl & ST_ACC)
            cv_rect(x + 1, y - 2, PW - 3, 8, c);
        else
            cv_rect(x + 2, y, PW - 5, 4, c);
        if ((s->fl & ST_SLIDE) && i + 1 < len && (cur.pat[i + 1].fl & ST_GATE)) {
            int32_t y2 = deg_y(cur.pat[i + 1].deg);
            cv_line(x + PW - 3, y + 2, x + PW + 2, y2 + 2, on ? C_GRAY : C_LINE);
        }
    }
    if (ui.edit) {                       /* the cursor */
        int32_t x = PX0 + ui.cursor * PW;
        cv_rect(x, PY + PH + 1, PW - 1, 2, C_WHITE);
        cv_rect(x, PY - 2, PW - 1, 1, C_WHITE);
    }
    /* under the steps: the bar counter and the length */
    cv_text(PX0, PY + PH + 8, &FONT_XS, "BAR", C_GRAY);
    int_text(goa.playing ? (int32_t)goa.bar + 1 : 0, t);
    cv_text(PX0 + 30, PY + PH + 8, &FONT_XS, t, C_AMB);
    {                                    /* the audio load (of the render's budget) and any dropouts: check it first */
        char c[16] = "CPU ";
        int_text((int32_t)plat_cpu_pct(), t);
        text_cat(c, t);
        text_cat(c, "%");
        if (plat_xruns()) {
            text_cat(c, " X");
            int_text((int32_t)plat_xruns(), t);
            text_cat(c, t);
        }
        cv_text(PX0 + 70, PY + PH + 8, &FONT_XS, c, plat_xruns() ? C_WHITE : C_DIM);
    }
    if (len < GOA_STEPS) {
        char l[12] = "LEN ";
        int_text(len, t);
        text_cat(l, t);
        cv_text(200 - text_w(&FONT_XS, l) + 32, PY + PH + 8, &FONT_XS, l, C_AMB);
    }
    cv_blit(0, 30);
}

static void draw_trk(void)
{
    static const char *const TR_NAME[NTR] = {"KICK", "BASS", "HATS", "ACID"};
    uint32_t i;
    cv_begin(240, 22, C_BLACK);
    for (i = 0; i < NTR; i++) {
        int32_t x = 4 + (int32_t)i * 47, on = (int32_t)(cur.on >> i & 1u);
        cv_rect(x, 1, 44, 18, on ? C_HI : C_LINE);
        cv_text(x + (44 - text_w(&FONT_XS, TR_NAME[i])) / 2, 3, &FONT_XS, TR_NAME[i], on ? C_BLACK : C_GRAY);
    }
    {                                    /* BUILD / THROW */
        int32_t x = 192;
        if (goa.build_amt > 0.0f) {
            int32_t w = (int32_t)(goa.build_amt * 44.0f);
            cv_rect(x, 1, 44, 18, C_LINE);
            cv_rect(x, 1, w, 18, C_WHITE);
            cv_text(x + 4, 3, &FONT_XS, "BUILD", w > 20 ? C_BLACK : C_GRAY);
        } else if (goa.throw_) {
            cv_rect(x, 1, 44, 18, C_WHITE);
            cv_text(x + 3, 3, &FONT_XS, "THROW", C_BLACK);
        } else {
            char t[4] = {cur.oct < 0 ? '-' : '+', (char)('0' + (cur.oct < 0 ? -cur.oct : cur.oct)), 0, 0};
            cv_text(x + 2, 3, &FONT_XS, "OCT", C_GRAY);
            cv_text(x + 28, 3, &FONT_XS, t, C_AMB);
        }
    }
    cv_blit(0, 134);
}

static void draw_page(void)
{
    char t[16];
    uint32_t i, now = plat_ms();
    cv_begin(240, 82, C_BLACK);
    cv_rect(0, 0, 240, 1, C_LINE);
    if (ui.edit) {
        const goa_step_t *s = &cur.pat[ui.cursor];
        static const char *const EN[4] = {"STEP", "NOTE", "ACCENT", "SLIDE"};
        cv_text(8, 6, &FONT_XS, "EDIT", C_WHITE);
        cv_text(48, 6, &FONT_XS, "KEYS: NOTES   REC: REST", C_GRAY);
        for (i = 0; i < 4u; i++) {
            int32_t x = 4 + (int32_t)i * 59;
            cv_text(x + 2, 28, &FONT_XS, EN[i], C_GRAY);
            if (i == 0u)
                int_text(ui.cursor + 1, t);
            else if (i == 1u) {
                if (s->fl & ST_GATE) {
                    int32_t nn = cur.root + 12 * cur.oct + goa_degree_note(s->deg);
                    t[0] = 0;
                    text_cat(t, NOTE_NAME[nn % 12]);
                    int_text(nn / 12 - 1, t + (t[1] == '#' ? 2 : 1));
                } else {
                    t[0] = 0;
                    text_cat(t, "REST");
                }
            } else {
                t[0] = 0;
                text_cat(t, (s->fl & (i == 2u ? ST_ACC : ST_SLIDE)) ? "ON" : "OFF");
            }
            cv_text(x + 2, 46, &FONT_B, t, C_HI);
        }
        cv_blit(0, 158);
        return;
    }
    for (i = 0; i < NPAGES; i++) {       /* the pages, the one shown lit */
        int32_t x = 8 + (int32_t)i * 46;
        cv_text(x, 5, &FONT_XS, PAGE_NAME[i], i == ui.page ? C_WHITE : C_DIM);
        if (i == ui.page)
            cv_rect(x, 21, text_w(&FONT_XS, PAGE_NAME[i]), 2, C_HI);
    }
    for (i = 0; i < 4u; i++) {
        uint32_t c = PAGE_CTL[ui.page][i];
        int32_t x = 4 + (int32_t)i * 59, lit = ui.turned_at[i] && now - ui.turned_at[i] < 500u;
        int32_t w;
        cv_text(x + 2, 30, &FONT_XS, CTL[c].name, lit ? C_WHITE : C_GRAY);
        value_text(c, t);
        cv_text(x + 2, 46, &FONT_B, t, C_HI);
        w = (int32_t)(cur.v[c] - CTL[c].lo) * 52 / (int32_t)(CTL[c].hi - CTL[c].lo);
        cv_rect(x + 2, 70, 52, 4, C_LINE);
        cv_rect(x + 2, 70, w, 4, lit ? C_WHITE : C_HI);
    }
    cv_blit(0, 158);
}

static void speak(void)
{
    char t[64];
    if (ann_on() && ann_where()) {
        t[0] = 0;
        text_cat(t, APP_NAME ". PAGE ");
        text_cat(t, PAGE_NAME[ui.page]);
        text_cat(t, goa.playing ? ". PLAYING" : ". STOPPED");
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

void app_input_only(void) { input(); }

void app_ui_init(void)
{
    palette_set(bank.theme);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.pending = -1;
    ui.shown_step = ui.shown_astep = ui.shown_bar = -2;
    ui.r_head = ui.r_pat = ui.r_trk = ui.r_page = 1;
}

void app_frame(void)
{
    static uint32_t lit_until, msg_on;
    uint32_t now = plat_ms(), k;
    uint8_t b = (uint8_t)(goa.build_amt * 32.0f) | (uint8_t)(goa.throw_ << 6);
    input();
    speak();
    lights();
    if (goa.acid_step != ui.shown_astep || (int32_t)goa.bar != ui.shown_bar) {
        ui.shown_astep = goa.acid_step;
        ui.shown_bar = (int32_t)goa.bar;
        ui.r_pat = 1;
    }
    if (goa.playing != ui.shown_play) {
        ui.shown_play = goa.playing;
        ui.r_head = ui.r_pat = 1;
    }
    if (b != ui.shown_build) {
        ui.shown_build = b;
        ui.r_trk = 1;
    }
    for (k = 0; k < 4u; k++)             /* a knob's light goes out */
        if (ui.turned_at[k] && now - ui.turned_at[k] < 600u && now > lit_until)
            lit_until = ui.turned_at[k] + 500u;
    if (lit_until && now >= lit_until) {
        lit_until = 0;
        ui.r_page = 1;
    }
    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0;
        ui.r_head = 1;
    }
    if (ui.msg_until != msg_on) {
        msg_on = ui.msg_until;
        ui.r_head = 1;
    }
    if (ui.r_head) {
        ui.r_head = 0;
        draw_head();
    }
    if (ui.r_pat) {
        ui.r_pat = 0;
        draw_pat();
    }
    if (ui.r_trk) {
        ui.r_trk = 0;
        draw_trk();
    }
    if (ui.r_page) {
        ui.r_page = 0;
        draw_page();
    }
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "playing"))
        *got = goa.playing;
    else if (!strcmp(what, "root"))
        *got = cur.root;
    else if (!strcmp(what, "slot"))
        *got = bank.cur;
    else if (!strcmp(what, "dirty"))
        *got = dirty;
    else if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "edit"))
        *got = ui.edit;
    else if (!strcmp(what, "bpm"))
        *got = cur.bpm;
    else if (!strcmp(what, "on"))
        *got = cur.on;
    else if (!strcmp(what, "cut"))
        *got = cur.v[C_CUT];
    else if (!strcmp(what, "oct"))
        *got = cur.oct;
    else
        return 0;
    return 1;
}
#endif
