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
    clip navigate, audio_data/navigate.ulaw
    clip accept, audio_data/accept.ulaw
    clip denied, audio_data/denied.ulaw
    clip open, audio_data/open.ulaw
    clip drop, audio_data/drop.ulaw
