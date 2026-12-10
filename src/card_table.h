#ifndef CARD_TABLE_H
#define CARD_TABLE_H

#include <stdbool.h>
#include <stdint.h>

/* The 3D card table: a camera over a round wooden table, and a pose for every
 * card that eases towards wherever the game last placed it, so that cards
 * glide, lift and turn over between places instead of jumping.
 *
 * World units: the table top is the plane y = 0, x runs right and z towards
 * the player at the bottom of the screen. A card is 1 unit wide. */

typedef struct { float x, y, z; } Vec3;

/* tilt: 0 lies flat (readable from the player's seat), pi/2 stands upright
 *       facing the seat it belongs to.
 * yaw:  turns the card about the vertical axis; a seat at angle a around the
 *       table uses yaw a (the player's seat is 0, the far side pi).
 * roll: turns the card in its own plane (fanned hands).
 * flip: 0 shows the face to the seat, pi shows the back.
 * size: scale of the card; 0 (left out) means 1. */
typedef struct { Vec3 pos; float tilt, yaw, roll, flip, size; } CardPose;

typedef enum { TABLE_DECK_STANDARD, TABLE_DECK_COLOR } TableDeck;
typedef enum { TABLE_VIEW_SEATED, TABLE_VIEW_OVERHEAD } TableView;

enum {
    TABLE_GLOW = 1,      /* the cursor is on this card */
    TABLE_MARK = 2,      /* chosen (marked for exchange, a claim, a move) */
    TABLE_HIDDEN = 4,    /* keep tracking it, but do not draw it (deep in a pile) */
    TABLE_NO_SHADOW = 8, /* resting on other cards, which already cast the shadow */
    TABLE_INSTANT = 16,  /* go straight to the pose this frame: the game animates it itself */
    TABLE_TARGET = 32,   /* a pulsing outline: somewhere the held cards may go */
};

enum { TABLE_MAX_CARDS = 116 };

/* Forget every pose. Cards placed afterwards start from the dealer's pile at
 * `deck` and fly out in deal order: see table_place(). */
void table_reset(TableDeck deck, TableView view, CardPose deck_pose);
void table_set_view(TableView view);
/* Frames between cards leaving the dealer's pile after table_reset(). */
void table_set_deal_gap(unsigned frames);
/* Start a frame of placements. */
void table_begin(void);
/* Put `card` at `pose` this frame. `order` sorts drawing: larger is drawn
 * later, on top (table_order() gives a good base). `deal_slot` orders the
 * first flight out of the dealer's pile after table_reset(); later moves
 * ignore it. */
void table_place(unsigned card, CardPose pose, float order, unsigned flags, unsigned deal_slot);
/* A faint outline where a pile would go, for cards of the given size. */
void table_slot(Vec3 centre, float yaw, float size);
/* The same outline, pulsing: an empty place the held cards may go. */
void table_target_slot(Vec3 centre, float yaw, float size);
/* Draw the room, the table and every card placed since table_begin(). Must
 * be called inside a GPU frame. */
void table_draw(void);
/* True while the deck is being shuffled, before the deal after table_reset(). */
bool table_shuffling(void);
/* True while a card is still on its way somewhere (or the deck is being shuffled). */
bool table_busy(void);
/* Every card on the table flies back onto the deck, one after another
 * (stop placing cards meanwhile); table_gathering() until they land. */
void table_gather(CardPose deck_pose);
bool table_gathering(void);

/* Drawing order for something resting at `p`: nearer the camera is later. */
float table_order(Vec3 p);
/* Overhead view: frame the table rectangle [left, right] x [top, bottom]
 * (z towards the player) inside the screen box [x0, x1] x [y0, y1], as close
 * as it fits. Call each frame with the cards' extent; the camera eases there. */
void table_fit_overhead(float left, float right, float top, float bottom,
                        float x0, float y0, float x1, float y1);
/* Screen position of a world point; false if it is behind the camera. */
bool table_project(Vec3 p, float *x, float *y);

/* The directions a card at `pose` runs along, and the way its face points. */
void table_axes(const CardPose *pose, Vec3 *right, Vec3 *up, Vec3 *facing);
/* Card size in world units. */
float table_card_height(void);

/* Save states: the table's state (poses, shuffle, camera), saved with the
 * card game's own (see SaveHooks in arcade.h). */
#include "arcade.h"
enum { CARD_TABLE_SAVE_REGIONS = 24 };
extern const SaveRegion card_table_save_regions[CARD_TABLE_SAVE_REGIONS];
void table_after_load(void);

#endif
