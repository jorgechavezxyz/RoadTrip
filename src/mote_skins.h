#ifndef MOTE_SKINS_H
#define MOTE_SKINS_H

#include "arcade.h"

typedef enum {
    MOTE_SOLID, MOTE_CHERRY, MOTE_TANGERINE, MOTE_GOLD, MOTE_LIME, MOTE_JADE, MOTE_SKY,
    MOTE_COBALT, MOTE_VIOLET, MOTE_ROSE, MOTE_PEARL, MOTE_GRAPHITE,
    MOTE_UK, MOTE_USA, MOTE_TEXAS, MOTE_MEXICO, MOTE_CANADA, MOTE_IRELAND, MOTE_DENMARK,
    MOTE_ITALY, MOTE_JAPAN, MOTE_BRAZIL, MOTE_QUEBEC, MOTE_GERMANY, MOTE_NORTH_KOREA,
    MOTE_FRANCE, MOTE_NORWAY, MOTE_IRAN, MOTE_IRAQ, MOTE_UKRAINE, MOTE_PORTUGAL,
    MOTE_TAIWAN, MOTE_RUSSIA, MOTE_SWITZERLAND, MOTE_AUSTRALIA, MOTE_NIGERIA,
    MOTE_ESTONIA, MOTE_POLAND, MOTE_SPAIN, MOTE_SWEDEN,
    MOTE_GERMAN_EMPIRE, MOTE_TSARIST_RUSSIA, MOTE_QING,
    MOTE_ROME, MOTE_SPARTA, MOTE_EGYPT, MOTE_BYZANTIUM, MOTE_OTTOMAN, MOTE_ROYAL_FRANCE,
    MOTE_GREAT_UNION, MOTE_BETSY_ROSS, MOTE_PRUSSIA, MOTE_AUSTRIA_HUNGARY, MOTE_HAWAII,
    MOTE_YUGOSLAVIA, MOTE_SOVIET,
    MOTE_MARS, MOTE_MOON, MOTE_EARTH, MOTE_CAT, MOTE_DOG,
    MOTE_ALIEN, MOTE_CLOVER, MOTE_SUNSET, MOTE_FISH_HOOK, MOTE_GENTLEMAN, MOTE_PRISM,
    MOTE_SKIN_COUNT
} MoteSkin;

typedef struct {
    const char *name;
    MoteSkin first, end;
} MoteCollection;

enum { MOTE_COLLECTION_COUNT = 4 };
extern const MoteCollection mote_collections[MOTE_COLLECTION_COUNT];
extern const char *const mote_skin_names[MOTE_SKIN_COUNT];
void prepare_mote_skins(void);
/* MOTE_SOLID uses the supplied player or bot colors. Other skins have their own. */
void draw_mote_skin(int x, int y, int r, MoteSkin skin, Color fill, Color rim);
/* The same inside a GPU frame. A skin's textures go to video memory the first
 * time it is drawn; if they do not fit, the cell is drawn in its base colour. */
void draw_mote_skin_gpu(int x, int y, int r, MoteSkin skin, Color fill, Color rim);

#endif
