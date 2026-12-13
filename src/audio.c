#include "audio.h"
#include <math.h>
#ifdef __3DS__
#include <3ds.h>
#else
#include <pspaudio.h>
#include <pspkernel.h>
#endif
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

enum { RATE = 22050, BLOCK = 2048, EFFECT_VOICES = 5, MUSIC_VOICES = 7, QUEUE_LENGTH = 32, MIX_SAMPLES = BLOCK / 2 };
typedef enum { SINE, BELL, PLUCK, NOISE, DRUM, TIMBER, KOTO, EPIANO, HAT } Wave;
typedef struct { const uint8_t *start, *end; } Clip;

#define DECLARE_CLIP(name) extern const uint8_t audio_clip_##name[], audio_clip_##name##_end[]
#define CLIP(name) {audio_clip_##name, audio_clip_##name##_end}
DECLARE_CLIP(title);
DECLARE_CLIP(voidrun);
DECLARE_CLIP(navigate);
DECLARE_CLIP(accept);
DECLARE_CLIP(denied);
DECLARE_CLIP(open);
DECLARE_CLIP(drop);
DECLARE_CLIP(chess_move);
DECLARE_CLIP(chess_take);
DECLARE_CLIP(checker_move);
DECLARE_CLIP(checker_take);
DECLARE_CLIP(go_place);
DECLARE_CLIP(go_capture);
DECLARE_CLIP(reversi_place);
DECLARE_CLIP(shogi_move);
DECLARE_CLIP(shogi_take);
DECLARE_CLIP(xiangqi_move);
DECLARE_CLIP(xiangqi_take);
DECLARE_CLIP(lift);
DECLARE_CLIP(card_deal);
DECLARE_CLIP(card_play);
DECLARE_CLIP(card_shuffle);
DECLARE_CLIP(chips);
DECLARE_CLIP(call_out);
DECLARE_CLIP(challenge);
DECLARE_CLIP(cascade);
DECLARE_CLIP(card_flip); DECLARE_CLIP(foundation); DECLARE_CLIP(book); DECLARE_CLIP(bust); DECLARE_CLIP(action); DECLARE_CLIP(your_turn); DECLARE_CLIP(knock); DECLARE_CLIP(trophy); DECLARE_CLIP(confetti); DECLARE_CLIP(sad_horn);
DECLARE_CLIP(slurp);
DECLARE_CLIP(gulp);
DECLARE_CLIP(shot);
DECLARE_CLIP(hit);
DECLARE_CLIP(shatter);
static const Clip clips[SFX_COUNT] = {
    [SFX_MENU]         = CLIP(navigate),
    [SFX_STAT_APPLIED] = CLIP(accept),
    [SFX_DENIED]      = CLIP(denied),
    [SFX_PANEL]       = CLIP(open),
    [SFX_CARD_DRAW]   = CLIP(drop),
    [SFX_PICK_UP]      = CLIP(lift),
    [SFX_SPARK]        = CLIP(slurp),
    [SFX_GULP]         = CLIP(gulp),
    [SFX_SHOT]         = CLIP(shot),
    [SFX_HIT]          = CLIP(hit),
    [SFX_BREAK]        = CLIP(shatter),
    [SFX_CHESS_MOVE]   = CLIP(chess_move),
    [SFX_CHESS_TAKE]   = CLIP(chess_take),
    [SFX_CHECKER_MOVE] = CLIP(checker_move),
    [SFX_CHECKER_TAKE] = CLIP(checker_take),
    [SFX_GO_PLACE]     = CLIP(go_place),
    [SFX_GO_CAPTURE]   = CLIP(go_capture),
    [SFX_REVERSI_PLACE] = CLIP(reversi_place),
    [SFX_SHOGI_MOVE]   = CLIP(shogi_move),
    [SFX_SHOGI_TAKE]   = CLIP(shogi_take),
    [SFX_XIANGQI_MOVE] = CLIP(xiangqi_move),
    [SFX_XIANGQI_TAKE] = CLIP(xiangqi_take),
    [SFX_CARD_DEAL]    = CLIP(card_deal),
    [SFX_CARD_PLAY]    = CLIP(card_play),
    [SFX_CARD_SHUFFLE] = CLIP(card_shuffle),
    [SFX_CHIPS]        = CLIP(chips),
    [SFX_CALL_OUT]     = CLIP(call_out),
    [SFX_CHALLENGE]    = CLIP(challenge),
    [SFX_CASCADE]      = CLIP(cascade),
    [SFX_CARD_FLIP] = CLIP(card_flip),
    [SFX_FOUNDATION] = CLIP(foundation),
    [SFX_BOOK] = CLIP(book),
    [SFX_BUST] = CLIP(bust),
    [SFX_ACTION] = CLIP(action),
    [SFX_YOUR_TURN] = CLIP(your_turn),
    [SFX_KNOCK] = CLIP(knock),
    [SFX_TROPHY] = CLIP(trophy),
    [SFX_CONFETTI] = CLIP(confetti),
    [SFX_SAD_HORN] = CLIP(sad_horn),
};
typedef struct {
    uint16_t frequency, end_frequency, milliseconds, volume;
    Wave wave;
    uint8_t decay;
} Sound;

static const Sound sounds[SFX_COUNT] = {
    [SFX_CONFIRM]   = {490,960, 100,2550, BELL,   2},
    [SFX_CANCEL]    = {605,300,  76,2150, PLUCK,  2},
    [SFX_SPARK]     = {870,1250, 66,1800, BELL,   4},
    [SFX_BOOST]     = {200,620, 145,2600, PLUCK,  2},
    [SFX_POP]       = {265,105, 205,4300, DRUM,   2},
    [SFX_SPLIT]     = {240,590, 135,4200, PLUCK,  2},
    [SFX_EJECT]     = {480,245,  60,2800, TIMBER, 3},
    [SFX_GULP]      = {370,173, 105,3250, SINE,   3},
    [SFX_SHOT]      = {152,65,   99,3800, DRUM,   3},
    [SFX_HIT]       = {176,98,   83,3850, TIMBER, 3},
    [SFX_BREAK]     = {563,208,  90,2850, NOISE,  3},
    [SFX_UPGRADE]   = {424,848, 247,3300, BELL,   2},
    [SFX_PICK_UP]   = {620,372,  39,1600, TIMBER, 3},
    [SFX_WOOD_MOVE] = {514,287,  64,3550, TIMBER, 3},
    [SFX_WOOD_TAKE] = {305,169,  96,4700, TIMBER, 3},
    [SFX_CHECK]     = {410,525, 225,2600, BELL,   2},
    [SFX_LOSS]      = {302,126, 400,3000, PLUCK,  1},
    [SFX_DRAW]      = {440,392, 265,2250, SINE,   1},
    [SFX_NEAR_MISS] = {1150,330, 170,2400, NOISE,  2}, /* a falling whoosh */
    [SFX_PATH_LINK] = {440, 880, 210,2700, BELL, 2}
};

typedef struct {
    uint16_t milliseconds;
    uint8_t root[8], minor_mask, lead[16];
    Wave voice;
    bool beat;
    bool hat;          /* a light tick on the off-beats */
    uint8_t lead_hold; /* lead note length in steps; 0 picks 3 or 5 */
} Song;

/* Original patterns. Lead notes are offsets above the current chord root. */
enum { REST = 255 };
static const Song songs[MUSIC_COUNT] = {
    [MUSIC_SLITHER]  = {148,{45,45,48,43,45,45,41,43},0x33,
        {12,REST,19,REST,15,19,REST,22,24,REST,19,15,REST,17,19,REST}, PLUCK,true},
    [MUSIC_AGAR]     = {185,{50,47,43,45,50,47,43,45},0x22,
        {16,19,REST,24,21,REST,19,16,REST,14,12,REST,19,21,REST,16}, BELL,true},
    [MUSIC_DIEP]     = {127,{40,40,43,38,40,40,36,38},0x33,
        {12,19,12,REST,15,12,22,19,REST,24,19,12,17,REST,15,12}, PLUCK,true},
    [MUSIC_CHESS]    = {254,{45,41,48,43,45,38,41,40},0x31,
        {19,REST,15,12,REST,17,REST,19,24,REST,22,REST,19,15,REST,12}, BELL,false},
    [MUSIC_CHECKERS] = {211,{48,43,45,41,48,40,41,43},0x24,
        {12,16,19,REST,24,19,REST,21,16,REST,14,19,REST,16,12,REST}, PLUCK,false},
    /* plucked strings over a five-note scale */
    [MUSIC_XIANGQI]  = {232,{48,45,43,48,50,45,43,43},0x12,
        {24,REST,21,19,REST,16,19,REST,21,24,REST,26,24,REST,19,REST}, KOTO,false,false,3},
    /* slow and spacious, a bell now and then */
    [MUSIC_GO]       = {330,{50,47,43,45,50,52,43,45},0x22,
        {12,REST,REST,19,REST,REST,16,REST,REST,14,REST,REST,21,REST,REST,REST}, BELL,false,false,7},
    /* a darker five-note mode on a plucked zither */
    [MUSIC_SHOGI]    = {262,{52,52,57,52,48,52,57,59},0xff,
        {12,13,REST,17,REST,19,20,REST,24,REST,20,19,REST,17,13,REST}, KOTO,false,false,3},
    /* bouncy, for discs turning over */
    [MUSIC_REVERSI]  = {168,{48,45,41,43,48,45,50,43},0x42,
        {12,REST,16,19,REST,16,24,REST,19,REST,21,19,16,REST,14,REST}, BELL,true,true,2},
    /* quiet keys for a game alone */
    [MUSIC_SOLITAIRE]= {300,{48,45,41,43,48,40,41,43},0x22,
        {16,REST,19,REST,23,REST,21,REST,19,REST,16,REST,14,REST,REST,REST}, EPIANO,false,false,4},
    /* lounge keys and brushed ticks at the card table */
    [MUSIC_CASINO]   = {196,{45,50,43,48,45,50,40,45},0x93,
        {15,REST,19,22,REST,19,REST,17,15,REST,12,REST,14,15,REST,REST}, EPIANO,true,true,3},
    /* a breezy little tune by the water */
    [MUSIC_FISH]     = {205,{48,53,48,43,48,53,43,48},0x00,
        {16,19,REST,21,19,REST,16,REST,12,14,16,REST,19,REST,REST,REST}, PLUCK,true,false,2},
    /* quick and bright for the colour game */
    [MUSIC_PARTY]    = {150,{48,43,45,41,48,43,41,43},0x04,
        {24,REST,19,REST,16,19,24,REST,26,REST,24,19,REST,21,19,REST}, BELL,true,true,2},
    /* sly steps for the bluffing game */
    [MUSIC_SNEAK]    = {218,{45,45,41,40,45,45,41,40},0xbb,
        {12,REST,REST,15,REST,12,REST,REST,11,REST,REST,12,REST,15,17,REST}, PLUCK,true,true,2},
    /* driving synthwave arpeggios for Slant: Am, F, C, G */
    [MUSIC_SLANT]    = {112,{45,45,41,41,48,48,43,43},0x03,
        {12,15,19,24,19,15,12,19,12,15,19,22,24,22,19,15}, PLUCK,true,true,2},
    [MUSIC_MAHJONG] = {284,{50,45,47,43,50,48,43,45},0x24,
        {19,REST,24,REST,21,19,REST,16,REST,19,REST,14,16,REST,19,REST}, KOTO,false,false,3},
    [MUSIC_MAHJONG_RAIN] = {312,{47,43,45,42,47,43,40,42},0x49,
        {26,REST,REST,21,REST,24,REST,REST,19,REST,22,REST,REST,19,REST,REST}, BELL,false,false,6},
    [MUSIC_MAHJONG_LANTERNS] = {226,{48,52,53,55,48,57,53,55},0x22,
        {16,REST,19,24,REST,21,19,REST,14,16,REST,19,REST,24,21,REST}, EPIANO,false,true,3},
    [MUSIC_PATHS]  = {182,{45,48,41,43,45,48,50,43},0x51,
        {19,REST,24,REST,21,REST,19,17,REST,19,24,REST,26,24,19,REST}, EPIANO,false,true,3},
    [MUSIC_CRATES] = {172,{41,41,46,48,41,44,46,48},0x33,
        {12,REST,19,REST,15,REST,19,22,REST,19,17,REST,15,REST,12,REST}, PLUCK,true,true,2}
};

typedef struct {
    uint32_t phase, increment, remaining, delay, envelope, decay_step, attack, attack_step;
    int32_t sweep;
    int volume;
    Wave wave;
    unsigned decay;
    const uint8_t *sample;
    unsigned generation;
} Voice;

static int16_t sine[256], pluck[256], bell[256], koto[256], epiano[256], sample_values[256];
static int music_mix[MIX_SAMPLES], effects_mix[MIX_SAMPLES];
static const uint8_t *title_sample;
static uint32_t pitch[128], effect_pitch[SFX_COUNT][2];
static Voice effects[EFFECT_VOICES], music[MUSIC_VOICES];
#ifndef __3DS__
static int16_t pcm[2][BLOCK] __attribute__((aligned(64)));
#endif
/* One producer (the game) and one consumer (the mixer). The indices
 * publish completed entries and protect entries the mixer is still reading. */
typedef struct { SoundEffect effect; unsigned delay, generation; } AudioEvent;
static atomic_uint read_event, write_event, effect_generation;
static AudioEvent queue[QUEUE_LENGTH];
static atomic_bool ready, playing_music = true, playing_effects = true;
static _Atomic(MusicTrack) requested = MUSIC_MENU;
static MusicTrack song = MUSIC_COUNT;
static uint32_t noise = 0x682473a1u;
static unsigned step, until_note, music_gain, effect_gain;
static int previous_sample;
#ifndef __3DS__
static int channel;
#endif

static uint32_t frequency_step(unsigned frequency)
{
    return (uint32_t)(((uint64_t)frequency << 32) / RATE);
}

static void initialize_tables(void)
{
    for (unsigned i = 0; i < 256; ++i) {
        float phase = i * (6.28318531f / 256);
        sine[i] = (int16_t)(sinf(phase) * 250);
        pluck[i] = (int16_t)(175 * sinf(phase) + 49 * sinf(2 * phase) + 23 * sinf(3 * phase));
        bell[i] = (int16_t)(160 * sinf(phase) + 59 * sinf(2 * phase) + 29 * sinf(5 * phase));
        /* bright plucked string and soft electric keys */
        koto[i] = (int16_t)(140 * sinf(phase) + 70 * sinf(2 * phase) + 45 * sinf(3 * phase) +
                            28 * sinf(4 * phase) + 18 * sinf(6 * phase));
        epiano[i] = (int16_t)(200 * sinf(phase) + 38 * sinf(2 * phase) + 16 * sinf(7 * phase));
        /* Expand G.711 mu-law once, rather than decoding in the audio deadline. */
        unsigned code = i ^ 255;
        int sample = (int)(((code & 15) * 8 + 132) << ((code >> 4) & 7)) - 132;
        sample_values[i] = code & 128 ? -sample : sample;
    }
    for (int i = 0; i < 128; ++i)
        pitch[i] = (uint32_t)(440.0f * powf(2, (i - 69) / 12.0f) * (4294967296.0f / RATE));
    for (unsigned i = 0; i < SFX_COUNT; ++i) {
        effect_pitch[i][0] = frequency_step(sounds[i].frequency);
        effect_pitch[i][1] = frequency_step(sounds[i].end_frequency);
    }
}

static void set_voice(Voice *voice, uint32_t first, uint32_t last, unsigned ms, int volume,
                      Wave wave, unsigned decay, unsigned attack_ms)
{
    uint32_t duration = ms * RATE / 1000;
    unsigned attack = attack_ms * RATE / 1000;
    *voice = (Voice){.increment = first, .remaining = duration, .envelope = 1u << 24,
                     .decay_step = ((1u << 24) + duration - 1) / duration,
                     .attack_step = ((1u << 24) + attack - 1) / attack,
                     .sweep = ((int32_t)last - (int32_t)first) / (int32_t)duration,
                     .volume = volume, .wave = wave, .decay = decay};
}

static Voice *effect_slot(void)
{
    /* Steal the channel whose sound is nearest its end. */
    unsigned slot = 0;
    for (unsigned i = 1; i < EFFECT_VOICES; ++i)
        if (effects[i].remaining + effects[i].delay < effects[slot].remaining + effects[slot].delay) slot = i;
    return &effects[slot];
}

static void start_effect(AudioEvent event, unsigned generation)
{
    SoundEffect effect = event.effect;
    const Clip *clip = &clips[effect];
    uint32_t wait = event.delay * RATE / 1000;
    if (clip->start) {
        *effect_slot() = (Voice){.sample = clip->start, .delay = wait, .generation = event.generation,
            .remaining = (uint32_t)((uintptr_t)clip->end - (uintptr_t)clip->start)};
        return;
    }
    if (effect == SFX_BOARD_WIN || effect == SFX_BOARD_LOSS) {
        static const uint8_t win[] = {65,69,72,77}, loss[] = {62,60,57,53};
        bool won = effect == SFX_BOARD_WIN;
        unsigned notes = event.generation == generation ? 4 : 1;
        for (unsigned i = 0; i < notes; ++i) {
            Voice *voice = effect_slot();
            uint32_t key = pitch[(won ? win : loss)[i]];
            set_voice(voice, key, key, 235 + 43 * i, 2200, won ? BELL : PLUCK, 2, 8);
            voice->delay = wait + i * (won ? 1450 : 2030);
            voice->generation = event.generation;
        }
        return;
    }
    const Sound *s = &sounds[effect];
    Voice *voice = effect_slot();
    set_voice(voice, effect_pitch[effect][0], effect_pitch[effect][1],
              s->milliseconds, s->volume, s->wave, s->decay, 3);
    voice->delay = wait;
    voice->generation = event.generation;
}

static void note(unsigned slot, unsigned key, unsigned ms, int volume, Wave wave, unsigned attack)
{
    set_voice(&music[slot], pitch[key], pitch[key], ms, volume, wave, 2, attack);
}

static void play_step(void)
{
    const Song *t = &songs[song];
    unsigned tick = step & 15, bar = step >> 4;
    unsigned root = t->root[bar], third = (t->minor_mask & (1u << bar)) ? 3 : 4;
    unsigned ms = t->milliseconds;
    if (tick == 0 || tick == 8) {
        note(0, root - 12 + (tick ? 7 : 0), ms * 7, 1350, SINE, 22);
        note(1, root, ms * 9, 710, SINE, 95);
        note(2, root + third, ms * 9, 690, SINE, 125);
        note(3, root + 7, ms * 9, 610, SINE, 150);
    }
    if (t->lead[tick] != REST) {
        unsigned semitone = t->lead[tick];
        if (semitone == 15 || semitone == 16) semitone = 12 + third;
        unsigned hold = t->lead_hold ? t->lead_hold : t->beat ? 3 : 5;
        note(4, root + semitone, ms * hold, t->voice == KOTO ? 1250 : 1360, t->voice, t->voice == KOTO ? 3 : 10);
    }
    if (t->hat && (tick & 3) == 2) {
        uint32_t tick_pitch = frequency_step(7000);
        set_voice(&music[5], tick_pitch, tick_pitch, 38, tick & 4 ? 420 : 300, HAT, 3, 1);
    }
    if (!t->beat && (tick % 4 == 1)) note(5, root + third + (tick & 4 ? 12 : 0), ms * 4, 650, PLUCK, 15);
    if (t->beat && tick % 4 == 0) {
        uint32_t low = frequency_step(tick & 4 ? 94 : 115);
        set_voice(&music[6], low, frequency_step(49), 102, tick & 4 ? 700 : 1100, DRUM, 3, 3);
    }
    step = (step + 1) & 127;
    until_note = ms * RATE / 1000;
}

static int voice_sample(Voice *voice)
{
    unsigned index = voice->phase >> 24;
    int sample;
    switch (voice->wave) {
    case PLUCK: sample = pluck[index]; break;
    case BELL: sample = bell[index]; break;
    case KOTO: sample = koto[index]; break;
    case EPIANO: sample = epiano[index]; break;
    case HAT: {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        sample = (int)(noise >> 24) - 128;
        break;
    }
    case DRUM: case TIMBER: case NOISE: {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        int grit = (int)(noise >> 24) - 128;
        sample = voice->wave == NOISE ? (grit + pluck[index]) / 2 :
                 voice->wave == TIMBER ? (grit + 3 * pluck[index]) / 4 :
                                        (grit + 3 * sine[index]) / 4;
        break;
    }
    default: sample = sine[index]; break;
    }
    unsigned scale = voice->envelope >> 16;
    if (voice->decay >= 2) scale = scale * scale >> 8;
    if (voice->decay >= 3) scale = scale * scale >> 8;
    if (voice->attack < 1u << 24) {
        scale = scale * (voice->attack >> 16) >> 8;
        voice->attack += voice->attack_step;
    }
    if (voice->envelope >= voice->decay_step) voice->envelope -= voice->decay_step;
    else voice->envelope = 0;
    voice->phase += voice->increment;
    voice->increment += voice->sweep;
    return sample * voice->volume * (int)scale / 65536;
}

static void render_voice(Voice *voice, int *mix, unsigned count)
{
    if (!voice->remaining) return;
    unsigned delay = voice->delay < count ? voice->delay : count;
    voice->delay -= delay;
    mix += delay;
    count -= delay;
    if (count > voice->remaining) count = voice->remaining;
    voice->remaining -= count;

    if (voice->sample) {
        const uint8_t *src = voice->sample;
        for (unsigned i = 0; i < count; ++i) mix[i] += sample_values[src[i]];
        voice->sample += count;
    } else {
        for (unsigned i = 0; i < count; ++i) mix[i] += voice_sample(voice);
    }
}

static void render_music(void)
{
    /* recorded tracks loop a mu-law clip; the rest are synthesized */
    if (song == MUSIC_MENU || song == MUSIC_VOIDRUN) {
        const uint8_t *start = song == MUSIC_MENU ? audio_clip_title : audio_clip_voidrun;
        const uint8_t *end = song == MUSIC_MENU ? audio_clip_title_end : audio_clip_voidrun_end;
        if (!title_sample || title_sample == end) title_sample = start;
        for (unsigned i = 0; i < MIX_SAMPLES; ++i) {
            if (title_sample == end) title_sample = start;
            music_mix[i] = sample_values[*title_sample++];
        }
        return;
    }

    memset(music_mix, 0, sizeof(music_mix));
    unsigned offset = 0;
    while (offset < MIX_SAMPLES) {
        if (!until_note) play_step();
        unsigned count = MIX_SAMPLES - offset;
        if (count > until_note) count = until_note;
        for (unsigned n = 0; n < MUSIC_VOICES; ++n)
            render_voice(&music[n],music_mix + offset,count);
        until_note -= count;
        offset += count;
    }
}

static void mix_block(int16_t *output)
{
    const MusicTrack wanted = requested;
    bool music_on = playing_music, effects_on = playing_effects;
    if (wanted != song) {
        if (music_gain) music_on = false;
        else {
            song = wanted;
            step = until_note = 0;
            title_sample = NULL;
            memset(music, 0, sizeof(music));
        }
    }
    unsigned end = atomic_load_explicit(&write_event, memory_order_acquire);
    unsigned generation = atomic_load_explicit(&effect_generation, memory_order_acquire);
    for (unsigned n = 0; n < EFFECT_VOICES; ++n) {
        Voice *voice = &effects[n];
        if (voice->delay && voice->generation != generation) voice->delay = voice->remaining = 0;
    }
    unsigned at = atomic_load_explicit(&read_event, memory_order_relaxed);
    while (at != end) {
        AudioEvent event = queue[at];
        at = (at + 1) % QUEUE_LENGTH;
        if (effects_on && (!event.delay || event.generation == generation)) start_effect(event, generation);
    }
    atomic_store_explicit(&read_event, at, memory_order_release);

    if (music_on || music_gain) render_music();
    else memset(music_mix, 0, sizeof(music_mix));
    memset(effects_mix, 0, sizeof(effects_mix));
    for (unsigned n = 0; n < EFFECT_VOICES; ++n)
        render_voice(&effects[n],effects_mix,MIX_SAMPLES);

    int music_level = song == MUSIC_MENU || song == MUSIC_VOIDRUN ? 1 : 9;
    for (unsigned i = 0; i < MIX_SAMPLES; ++i) {
        if (music_on) { if (music_gain < 256) ++music_gain; }
        else if (music_gain) --music_gain;
        if (effects_on) { if (effect_gain < 256) ++effect_gain; }
        else if (effect_gain) --effect_gain;
        int sample = (music_mix[i] * music_level * (int)music_gain +
                      effects_mix[i] * 8 * (int)effect_gain) / 256;
        /* Soft-limit overlapping sounds and interpolate to the 44.1 kHz hardware rate. */
        int magnitude = sample < 0 ? -sample : sample;
        if (magnitude > 24576) {
            magnitude = 24576 + (magnitude - 24576) / 4;
            if (magnitude > 32767) magnitude = 32767;
            sample = sample < 0 ? -magnitude : magnitude;
        }
        output[2*i] = (int16_t)((previous_sample + sample) / 2);
        output[2*i+1] = (int16_t)sample;
        previous_sample = sample;
    }
}

#ifdef __3DS__
/* The DSP plays queued blocks; a thread mixes the next one whenever a block
 * finishes. Without the DSP firmware dump (sdmc:/3ds/dspfirm.cdc) ndspInit
 * fails and the game runs silent. */
enum { WAVE_BUFFERS = 3 };
static ndspWaveBuf waves[WAVE_BUFFERS];
static int16_t *wave_pcm;
static LightEvent block_done;
static atomic_bool audio_running;
static Thread audio_thread;

static void dsp_callback(void *data)
{
    (void)data;
    LightEvent_Signal(&block_done);
}

static void worker(void *argument)
{
    (void)argument;
    while (audio_running) {
        for (unsigned i = 0; i < WAVE_BUFFERS; ++i) {
            if (waves[i].status != NDSP_WBUF_DONE && waves[i].status != NDSP_WBUF_FREE) continue;
            mix_block(waves[i].data_pcm16);
            DSP_FlushDataCache(waves[i].data_pcm16, BLOCK * sizeof(int16_t));
            ndspChnWaveBufAdd(0, &waves[i]);
        }
        LightEvent_Wait(&block_done);
    }
}

void audio_init(void)
{
    if (R_FAILED(ndspInit())) return;
    wave_pcm = linearAlloc(WAVE_BUFFERS * BLOCK * sizeof(int16_t));
    if (!wave_pcm) { ndspExit(); return; }
    initialize_tables();
    ndspSetOutputMode(NDSP_OUTPUT_MONO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_NONE);
    ndspChnSetRate(0, 2 * RATE); /* mix_block doubles 22050 to 44100 */
    ndspChnSetFormat(0, NDSP_FORMAT_MONO_PCM16);
    float mix[12] = {1.0f, 1.0f};
    ndspChnSetMix(0, mix);
    memset(waves, 0, sizeof(waves));
    for (unsigned i = 0; i < WAVE_BUFFERS; ++i) {
        waves[i].data_pcm16 = wave_pcm + i * BLOCK;
        waves[i].nsamples = BLOCK;
    }
    LightEvent_Init(&block_done, RESET_ONESHOT);
    ndspSetCallback(dsp_callback, NULL);
    ready = true;
    audio_running = true;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    /* above the game's priority so blocks are mixed on time; core 0 runs everything on an Old 3DS */
    audio_thread = threadCreate(worker, NULL, 16 * 1024, priority - 1, -2, false);
    if (!audio_thread) {
        audio_running = ready = false;
        ndspSetCallback(NULL, NULL);
        ndspExit();
        linearFree(wave_pcm);
        wave_pcm = NULL;
    }
}

void audio_exit(void)
{
    if (!audio_thread) return;
    ready = false;
    audio_running = false;
    LightEvent_Signal(&block_done);
    threadJoin(audio_thread, U64_MAX);
    threadFree(audio_thread);
    audio_thread = NULL;
    ndspSetCallback(NULL, NULL);
    ndspExit();
    linearFree(wave_pcm);
    wave_pcm = NULL;
}
#else
static int worker(SceSize args, void *argument)
{
    (void)args;
    (void)argument;
    unsigned slot = 0;
    unsigned failures = 0;
    for (;;) {
        mix_block(pcm[slot]);
        sceKernelDcacheWritebackRange(pcm[slot], sizeof(pcm[slot]));
        if (sceAudioOutputBlocking(channel, PSP_AUDIO_VOLUME_MAX, pcm[slot]) < 0) {
            if (++failures == 8) break;
            sceKernelDelayThread(12000);
        } else {
            failures = 0;
        }
        slot ^= 1;
    }
    ready = false;
    sceAudioChRelease(channel);
    return 0;
}

void audio_init(void)
{
    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, BLOCK, PSP_AUDIO_FORMAT_MONO);
    if (channel < 0) return;
    initialize_tables();
    SceUID thread = sceKernelCreateThread("Roadtrip audio", worker, 0x12, 0x2000, 0, NULL);
    if (thread >= 0) {
        ready = true;
        if (sceKernelStartThread(thread, 0, NULL) >= 0) return;
        ready = false;
        sceKernelDeleteThread(thread);
    }
    sceAudioChRelease(channel);
}

#endif

void audio_music(MusicTrack track)
{
    if ((unsigned)track < MUSIC_COUNT) requested = track;
}

void audio_play_after(SoundEffect effect, unsigned milliseconds)
{
    if (!ready || !playing_effects || (unsigned)effect >= SFX_COUNT) return;
    unsigned at = atomic_load_explicit(&write_event, memory_order_relaxed);
    unsigned next = (at + 1) % QUEUE_LENGTH;
    if (next == atomic_load_explicit(&read_event, memory_order_acquire)) return;
    queue[at] = (AudioEvent){effect, milliseconds > 4000 ? 4000 : milliseconds,
                            atomic_load_explicit(&effect_generation, memory_order_relaxed)};
    atomic_store_explicit(&write_event, next, memory_order_release);
}

void audio_play(SoundEffect effect) { audio_play_after(effect, 0); }

void audio_cancel_pending(void)
{
    unsigned generation = atomic_load_explicit(&effect_generation, memory_order_relaxed);
    atomic_store_explicit(&effect_generation, generation + 1, memory_order_release);
}
void audio_toggle_music(void) { playing_music = !playing_music; }
void audio_toggle_effects(void) { playing_effects = !playing_effects; }
bool audio_music_enabled(void) { return playing_music; }
bool audio_effects_enabled(void) { return playing_effects; }
