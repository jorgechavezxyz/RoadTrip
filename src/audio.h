#ifndef ARCADE_AUDIO_H
#define ARCADE_AUDIO_H

#include <stdbool.h>

typedef enum {
    MUSIC_MENU, MUSIC_SLITHER, MUSIC_AGAR, MUSIC_DIEP, MUSIC_CHESS, MUSIC_CHECKERS, MUSIC_COUNT
} MusicTrack;

typedef enum {
    SFX_MENU, SFX_CONFIRM, SFX_CANCEL, SFX_SPARK, SFX_BOOST, SFX_POP, SFX_SPLIT, SFX_EJECT,
    SFX_GULP, SFX_SHOT, SFX_HIT, SFX_BREAK, SFX_UPGRADE, SFX_PICK_UP, SFX_WOOD_MOVE,
    SFX_WOOD_TAKE, SFX_CHECK, SFX_BOARD_WIN, SFX_BOARD_LOSS, SFX_LOSS, SFX_DRAW,
    SFX_STAT_APPLIED, SFX_DENIED, SFX_PANEL, SFX_CARD_DRAW, SFX_COUNT
} SoundEffect;

void audio_init(void);
void audio_music(MusicTrack track);
void audio_play(SoundEffect effect);
void audio_toggle_music(void);
void audio_toggle_effects(void);
bool audio_music_enabled(void);
bool audio_effects_enabled(void);

#endif
