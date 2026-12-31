/* SPDX-License-Identifier: MPL-2.0 */
/* GOA-1's sound engine: a Goa trance groove for the M-VAVE FM-1.
 *
 *   ACID  a 303-style voice: polyBLEP saw / square, a 4-pole resonant ladder (2x oversampled, saturated
 *         feedback with a high-passed resonance path), filter envelope, accent (with the "wow" that builds
 *         up over consecutive accents), slide, drive. A tempo-synced ping-pong delay on its send.
 *   KICK  a punchy sine kick with a pitch sweep and a soft clip
 *   BASS  the rolling 16th bass between the kicks (ROLL x-b-b-b, GALLOP x--bb, OFFBEAT x-b-, or its own steps)
 *   HATS  closed, open and clap, a step each
 *   LEAD  a pluck two octaves over the root: two detuned saws, a low-pass with its own envelope, into the delay
 *   PERC  tuned toms (LOW, MID, HIGH) and a ZAP
 *   BUILD a riser (noise sweep, the acid opening up) while it is held; THROW sends the acid into the delay
 *
 * The UI (app.c) writes the parameters at any time (single 32-bit or 8-bit stores); the render reads them once a
 * block. The patterns are copied in under plat_lock by the UI (goa_set_patterns). Everything is float: the FM-1's
 * FPU is single precision, and floats keep the DSP clear of felucca-bsp docs/CPU.md's 64-bit multiply issue. */
#pragma once
#include <stdint.h>

#define GOA_FS 44117.647f        /* the FM-1's physical rate (felucca-bsp docs/BOARD_IO.md), for exact tempo */
#define GOA_STEPS 16

enum { ST_GATE = 1, ST_ACC = 2, ST_SLIDE = 4 };
typedef struct {
    int8_t deg;                  /* scale degree from the root: 0 = root, 7 = the octave above (7-note scales) */
    uint8_t fl;                  /* ST_* */
} goa_step_t;

enum { TR_KICK, TR_BASS, TR_HATS, TR_ACID, TR_LEAD, TR_PERC, NTR };   /* saved as bits (app.c scene_t on): add at the end */
enum { BASS_ROLL, BASS_GALLOP, BASS_OFFBEAT, BASS_SEQ, NBASS };       /* BASS_SEQ: the bass lane's own steps */

/* the lanes of plain steps: a byte a step, the sound (0 none, 1 .. GOA_NSOUND[lane]) and DS_ACC */
enum { LN_KICK, LN_BASS, LN_HATS, LN_PERC, NLANES };
enum { DS_SOUND = 7, DS_ACC = 8 };
enum { BS_ROOT = 1, BS_2ND, BS_5TH, BS_OCT };
enum { HS_CLOSED = 1, HS_OPEN, HS_CLAP, HS_BOTH };   /* HS_BOTH: closed and clap */
enum { PS_LOW = 1, PS_MID, PS_HIGH, PS_ZAP };
extern const uint8_t GOA_NSOUND[NLANES];
enum { DLY_16, DLY_8, DLY_8D, DLY_4, NDLY };
enum { WAVE_SAW, WAVE_SQR };

#define GOA_NSCALES 6
extern const char *const GOA_SCALE_NAME[GOA_NSCALES];
extern const int8_t GOA_SCALE[GOA_NSCALES][7];

typedef struct {
    /* the controls (0..1 unless noted), written by the UI */
    volatile uint8_t playing;
    volatile float bpm;          /* 100 .. 180 */
    volatile float cutoff, reso, envmod, decay;
    volatile float accent, drive, slide;
    volatile uint8_t wave;       /* WAVE_* */
    volatile float dly_mix, dly_fb, psy;
    volatile uint8_t dly_time;   /* DLY_* */
    volatile float lead_bright, lead_decay;
    volatile float lvl[NTR];
    volatile uint8_t bass_style; /* BASS_* */
    volatile uint8_t on[NTR];    /* 0 = muted */
    volatile uint8_t scale;      /* GOA_SCALE row */
    volatile int8_t root;        /* MIDI note of the acid's root, 33 .. 47; the bass plays an octave lower */
    volatile int8_t acid_oct;    /* -1 .. +1 */
    volatile uint8_t length;     /* 4 .. 16: the acid's loop, against the drums' 16 (polymeter) */
    volatile uint8_t build;      /* REC held: the riser */
    volatile uint8_t throw_;     /* GLO held: the delay throw */
    /* the state, read by the UI */
    volatile int32_t step;       /* the drums' 16th, 0..15 (-1 stopped) */
    volatile int32_t acid_step;  /* the acid's step, 0..length-1 (-1 stopped) */
    volatile int32_t acid_note;  /* MIDI note sounding (-1 none) */
    volatile uint32_t bar;
    volatile float build_amt;
    volatile float meter;        /* the output's peak over the last block, 0..1+ */
} goa_t;
extern goa_t goa;

void goa_init(void);
/* the UI's copies (GOA_STEPS each), taken under plat_lock by the caller */
void goa_set_patterns(const goa_step_t *acid, const goa_step_t *lead, const uint8_t drum[NLANES][GOA_STEPS]);
uint8_t goa_bass_preset(uint32_t style, uint32_t step);   /* the bass step of ROLL, GALLOP or OFFBEAT */
void goa_start(void);                               /* from the top at the next block */
void goa_stop(void);
/* n stereo frames of Q23 into lr, gain the output level (MASTER, 0..~8.4e6 for full scale) */
void goa_render(int32_t *lr, uint32_t n, float gain);
int32_t goa_degree_note(int32_t deg);               /* a degree -> semitones from the root, in the current scale */

/* the app gives the engine its MIDI out (clock, start / stop, the acid's notes on channel 1, the lead's on 2) */
void goa_midi(uint32_t pkt);

/* the pattern generator: a Goa acid line from a seed. density 0..1, spread 0..1 (how far it wanders) */
void goa_generate(goa_step_t *p, uint32_t seed, float density, float spread);
void goa_mutate(goa_step_t *p, uint32_t seed, uint32_t len);
void goa_generate_lead(goa_step_t *p, uint32_t seed);
void goa_default_drum(uint32_t lane, uint8_t *p);                   /* the classic groove (PERC: empty) */
void goa_generate_drum(uint32_t lane, uint8_t *p, uint32_t seed);
void goa_mutate_drum(uint32_t lane, uint8_t *p, uint32_t seed);
