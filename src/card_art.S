    .section .rodata

    .macro art name, path
    .balign 16
    .global \name
\name:
    .incbin "\path"
    .endm

    /* Made by tools/make_card_art.swift */
    art card_standard_idx, card_art/standard.idx
    art card_standard_pal, card_art/standard.pal
    art card_color_idx, card_art/color.idx
    art card_color_pal, card_art/color.pal
    art table_wood_565, card_art/table_wood.565
    art room_wood_565, card_art/room_wood.565
