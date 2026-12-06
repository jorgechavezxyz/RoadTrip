#include "audio.h"
#include <math.h>
#include <pspaudio.h>
#include <pspkernel.h>
#include <stdint.h>
#include <string.h>

enum { RATE = 22050, BLOCK = 2048, EFFECT_VOICES = 5, MUSIC_VOICES = 7, QUEUE_LENGTH = 32, MIX_SAMPLES = BLOCK / 2 };
typedef enum { SINE, BELL, PLUCK, NOISE, DRUM, TIMBER } Wave;
typedef struct { const uint8_t *start, *end; } Clip;

#define DECLARE_CLIP(name) extern const uint8_t audio_clip_##name[], audio_clip_##name##_end[]
#define CLIP(name) {audio_clip_##name, audio_clip_##name##_end}
DECLARE_CLIP(title);
DECLARE_CLIP(navigate);
DECLARE_CLIP(accept);
DECLARE_CLIP(denied);
DECLARE_CLIP(open);
DECLARE_CLIP(drop);
static const Clip clips[SFX_COUNT] = {
    [SFX_MENU]         = CLIP(navigate),
    [SFX_STAT_APPLIED] = CLIP(accept),
    [SFX_DENIED]      = CLIP(denied),
    [SFX_PANEL]       = CLIP(open),
    [SFX_CARD_DRAW]   = CLIP(drop),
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
    [SFX_DRAW]      = {440,392, 265,2250, SINE,   1}
};

typedef struct {
    uint16_t milliseconds;
    uint8_t root[8], minor_mask, lead[16];
    Wave voice;
    bool beat;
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
        {12,16,19,REST,24,19,REST,21,16,REST,14,19,REST,16,12,REST}, PLUCK,false}
};

typedef struct {
    uint32_t phase, increment, remaining, delay, envelope, decay_step, attack, attack_step;
    int32_t sweep;
    int volume;
    Wave wave;
    unsigned decay;
    const uint8_t *sample;
} Voice;

static int16_t sine[256], pluck[256], bell[256], sample_values[256];
static int music_mix[MIX_SAMPLES], effects_mix[MIX_SAMPLES];
static const uint8_t *title_sample;
static uint32_t pitch[128], effect_pitch[SFX_COUNT][2];
static Voice effects[EFFECT_VOICES], music[MUSIC_VOICES];
static int16_t pcm[2][BLOCK] __attribute__((aligned(64)));
static volatile unsigned read_event, write_event;
static volatile uint8_t queue[QUEUE_LENGTH];
static volatile bool ready, playing_music = true, playing_effects = true;
static volatile MusicTrack requested = MUSIC_MENU;
static MusicTrack song = MUSIC_COUNT;
static uint32_t noise = 0x682473a1u;
static unsigned step, until_note, music_gain, effect_gain;
static int previous_sample;
static int channel;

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

static void start_effect(SoundEffect effect)
{
    const Clip *clip = &clips[effect];
    if (clip->start) {
        *effect_slot() = (Voice){.sample = clip->start,
            .remaining = (uint32_t)((uintptr_t)clip->end - (uintptr_t)clip->start)};
        return;
    }
    if (effect == SFX_BOARD_WIN || effect == SFX_BOARD_LOSS) {
        static const uint8_t win[] = {65,69,72,77}, loss[] = {62,60,57,53};
        bool won = effect == SFX_BOARD_WIN;
        for (unsigned i = 0; i < 4; ++i) {
            Voice *voice = effect_slot();
            uint32_t key = pitch[(won ? win : loss)[i]];
            set_voice(voice, key, key, 235 + 43 * i, 2200, won ? BELL : PLUCK, 2, 8);
            voice->delay = i * (won ? 1450 : 2030);
        }
        return;
    }
    const Sound *s = &sounds[effect];
    set_voice(effect_slot(), effect_pitch[effect][0], effect_pitch[effect][1],
              s->milliseconds, s->volume, s->wave, s->decay, 3);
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
        note(4, root + semitone, ms * (t->beat ? 3 : 5), 1360, t->voice, 10);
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
    if (song == MUSIC_MENU) {
        for (unsigned i = 0; i < MIX_SAMPLES; ++i) {
            if (title_sample == audio_clip_title_end) title_sample = audio_clip_title;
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
            title_sample = audio_clip_title;
            memset(music, 0, sizeof(music));
        }
    }
    while (read_event != write_event) {
        unsigned at = read_event;
        SoundEffect effect = queue[at];
        read_event = (at + 1) % QUEUE_LENGTH;
        if (effects_on) start_effect(effect);
    }

    if (music_on || music_gain) render_music();
    else memset(music_mix, 0, sizeof(music_mix));
    memset(effects_mix, 0, sizeof(effects_mix));
    for (unsigned n = 0; n < EFFECT_VOICES; ++n)
        render_voice(&effects[n],effects_mix,MIX_SAMPLES);

    int music_level = song == MUSIC_MENU ? 1 : 9;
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
    SceUID thread = sceKernelCreateThread("Pocket Arcade audio", worker, 0x12, 0x2000, 0, NULL);
    if (thread >= 0) {
        ready = true;
        if (sceKernelStartThread(thread, 0, NULL) >= 0) return;
        ready = false;
        sceKernelDeleteThread(thread);
    }
    sceAudioChRelease(channel);
}

void audio_music(MusicTrack track)
{
    if ((unsigned)track < MUSIC_COUNT) requested = track;
}

void audio_play(SoundEffect effect)
{
    if (!ready || !playing_effects || (unsigned)effect >= SFX_COUNT) return;
    unsigned at = write_event, next = (at + 1) % QUEUE_LENGTH;
    if (next == read_event) return;
    queue[at] = effect;
    write_event = next;
}

void audio_toggle_music(void) { playing_music = !playing_music; }
void audio_toggle_effects(void) { playing_effects = !playing_effects; }
bool audio_music_enabled(void) { return playing_music; }
bool audio_effects_enabled(void) { return playing_effects; }
