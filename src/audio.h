#ifndef ARCADE_AUDIO_H
#define ARCADE_AUDIO_H

#include <stdbool.h>

typedef enum {
    MUSIC_MENU, MUSIC_SLITHER, MUSIC_AGAR, MUSIC_DIEP, MUSIC_CHESS, MUSIC_CHECKERS,
    MUSIC_XIANGQI, MUSIC_GO, MUSIC_SHOGI, MUSIC_REVERSI,
    MUSIC_SOLITAIRE, MUSIC_CASINO, MUSIC_FISH, MUSIC_PARTY, MUSIC_SNEAK, MUSIC_VOIDRUN, MUSIC_SLANT,
    MUSIC_MAHJONG, MUSIC_MAHJONG_RAIN, MUSIC_MAHJONG_LANTERNS, MUSIC_PATHS, MUSIC_CRATES, MUSIC_COUNT
} MusicTrack;

typedef enum {
    SFX_MENU, SFX_CONFIRM, SFX_CANCEL, SFX_SPARK, SFX_BOOST, SFX_POP, SFX_SPLIT, SFX_EJECT,
    SFX_GULP, SFX_SHOT, SFX_HIT, SFX_BREAK, SFX_UPGRADE, SFX_PICK_UP, SFX_WOOD_MOVE,
    SFX_WOOD_TAKE, SFX_CHECK, SFX_BOARD_WIN, SFX_BOARD_LOSS, SFX_LOSS, SFX_DRAW,
    SFX_STAT_APPLIED, SFX_DENIED, SFX_PANEL, SFX_CARD_DRAW, SFX_NEAR_MISS,
    /* each board game's own pieces */
    SFX_CHESS_MOVE, SFX_CHESS_TAKE, SFX_CHECKER_MOVE, SFX_CHECKER_TAKE, SFX_GO_PLACE, SFX_GO_CAPTURE,
    SFX_REVERSI_PLACE, SFX_SHOGI_MOVE, SFX_SHOGI_TAKE, SFX_XIANGQI_MOVE, SFX_XIANGQI_TAKE,
    /* cards */
    SFX_CARD_DEAL, SFX_CARD_PLAY, SFX_CARD_SHUFFLE, SFX_CHIPS, SFX_CALL_OUT, SFX_CHALLENGE, SFX_CASCADE,
    SFX_CARD_FLIP, SFX_FOUNDATION, SFX_BOOK, SFX_BUST, SFX_ACTION, SFX_YOUR_TURN, SFX_KNOCK, SFX_TROPHY, SFX_CONFETTI,
    SFX_SAD_HORN, /* losing: a muted trumpet sighing down */
    SFX_PATH_LINK,
    SFX_COUNT
} SoundEffect;

void audio_init(void);
void audio_music(MusicTrack track);
void audio_play(SoundEffect effect);
/* Plays effect after a delay, as when a piece is still in the air. */
void audio_play_after(SoundEffect effect, unsigned milliseconds);
/* Drops effects still waiting on a delay, as when leaving a game. */
void audio_cancel_pending(void);
void audio_toggle_music(void);
void audio_toggle_effects(void);
bool audio_music_enabled(void);
bool audio_effects_enabled(void);

#endif
