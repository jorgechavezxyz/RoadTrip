    .section .rodata

    .macro clip name, path
    .balign 16
    .global audio_clip_\name
    .global audio_clip_\name\()_end
audio_clip_\name:
    .incbin "\path"
audio_clip_\name\()_end:
    .endm

    clip title, audio_data/title.ulaw
    /* ZenoStar by Centurion_of_war, CC0 (see README) */
    clip voidrun, audio_data/voidrun.ulaw
    clip navigate, audio_data/navigate.ulaw
    clip accept, audio_data/accept.ulaw
    clip denied, audio_data/denied.ulaw
    clip open, audio_data/open.ulaw
    clip drop, audio_data/drop.ulaw
    /* Made by tools/make_sounds.py */
    clip chess_move, audio_data/chess_move.ulaw
    clip chess_take, audio_data/chess_take.ulaw
    clip checker_move, audio_data/checker_move.ulaw
    clip checker_take, audio_data/checker_take.ulaw
    clip go_place, audio_data/go_place.ulaw
    clip go_capture, audio_data/go_capture.ulaw
    clip reversi_place, audio_data/reversi_place.ulaw
    clip shogi_move, audio_data/shogi_move.ulaw
    clip shogi_take, audio_data/shogi_take.ulaw
    clip xiangqi_move, audio_data/xiangqi_move.ulaw
    clip xiangqi_take, audio_data/xiangqi_take.ulaw
    clip lift, audio_data/lift.ulaw
    clip card_deal, audio_data/card_deal.ulaw
    clip card_play, audio_data/card_play.ulaw
    clip card_shuffle, audio_data/card_shuffle.ulaw
    clip chips, audio_data/chips.ulaw
    clip call_out, audio_data/call_out.ulaw
    clip challenge, audio_data/challenge.ulaw
    clip cascade, audio_data/cascade.ulaw
    clip card_flip, audio_data/card_flip.ulaw
    clip foundation, audio_data/foundation.ulaw
    clip book, audio_data/book.ulaw
    clip bust, audio_data/bust.ulaw
    clip action, audio_data/action.ulaw
    clip your_turn, audio_data/your_turn.ulaw
    clip knock, audio_data/knock.ulaw
    clip trophy, audio_data/trophy.ulaw
    clip confetti, audio_data/confetti.ulaw
    clip sad_horn, audio_data/sad_horn.ulaw
    clip slurp, audio_data/slurp.ulaw
    clip gulp, audio_data/gulp.ulaw
    clip shot, audio_data/shot.ulaw
    clip hit, audio_data/hit.ulaw
    clip shatter, audio_data/shatter.ulaw
