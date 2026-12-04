#include "arcade.h"
#include "mote_skins.h"

enum { TILE = 40 };
static Color tiles[MOTE_SKIN_COUNT - 1][TILE * TILE];
static const Color rims[MOTE_SKIN_COUNT - 1] = {
    RGB(160, 49, 28), RGB(61, 66, 87), RGB(27, 106, 173), RGB(20, 65, 114),
    RGB(161, 26, 48), RGB(36, 105, 68), RGB(111, 54, 145), RGB(121, 74, 33)
};

const char *const mote_skin_names[MOTE_SKIN_COUNT] = {
    "SOLID", "MARS", "MOON", "EARTH", "SWEDEN", "JAPAN", "ITALY", "CAT", "DOG"
};

static int oval(int x, int y, int cx, int cy, int rx, int ry)
{
    int dx = x - cx, dy = y - cy;
    return dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry;
}

static Color planet(int skin, int x, int y)
{
    if (skin == 1) {
        if (oval(x, y, 12, 12, 5, 3) || oval(x, y, 31, 26, 4, 2)
            || oval(x, y, 16, 31, 2, 2)) return RGB(155, 56, 27);
        return ((y + x / 4) / 5) % 2 ? RGB(230, 84, 33) : RGB(253, 113, 44);
    }
    if (skin == 2) {
        if (oval(x, y, 10, 11, 5, 4) || oval(x, y, 28, 10, 3, 3)
            || oval(x, y, 16, 27, 4, 3) || oval(x, y, 31, 25, 4, 5))
            return RGB(106, 110, 132);
        return (x + 2 * y) % 19 < 3 ? RGB(185, 188, 201) : RGB(210, 213, 224);
    }
    if (oval(x, y, 9, 12, 7, 5) || oval(x, y, 15, 16, 5, 4)
        || oval(x, y, 18, 25, 4, 7) || oval(x, y, 29, 13, 8, 5)
        || oval(x, y, 29, 21, 5, 6) || oval(x, y, 34, 30, 4, 3))
        return RGB(93, 203, 82);
    return RGB(40, 132, 222);
}

static Color flag(int skin, int x, int y)
{
    const Color ivory = RGB(253, 249, 242);
    if (skin == 4)
        return (x >= 13 && x <= 17) || (y >= 17 && y <= 22) ? RGB(255, 209, 39) : RGB(18, 108, 178);
    if (skin == 5)
        return oval(x, y, 20, 20, 8, 8) ? RGB(192, 21, 59) : ivory;
    if (x < 13) return RGB(40, 159, 100);
    if (x > 26) return RGB(225, 55, 61);
    return ivory;
}

static Color pet(int skin, int x, int y)
{
    int cat = skin == 7;
    Color backdrop = cat ? RGB(194, 139, 227) : RGB(247, 199, 117);
    Color fur = cat ? RGB(255, 174, 86) : RGB(217, 149, 88);
    Color detail = RGB(64, 42, 45);
    Color cream = RGB(255, 232, 190);
    if (cat && y >= 8 && y < 19 && (oval(x, y, 11, 16, 4, 9) || oval(x, y, 29, 16, 4, 9)))
        backdrop = (y > 11 && (x == 11 || x == 29)) ? RGB(242, 117, 145) : fur;
    if (!cat && (oval(x, y, 8, 20, 4, 9) || oval(x, y, 31, 20, 4, 9)))
        backdrop = RGB(133, 78, 46);
    if (!oval(x, y, 20, 22, 11, 10)) return backdrop;
    if (oval(x, y, 15, 19, 1, 2) || oval(x, y, 25, 19, 1, 2)) return detail;
    if (oval(x, y, 20, 24, 2, 1) || (y == 27 && x >= 18 && x <= 22)) return detail;
    if (oval(x, y, 20, 26, 6, 4)) return cream;
    if (cat && (y == 11 || y == 12) && x >= 18 && x <= 22) return RGB(182, 95, 46);
    return fur;
}

void prepare_mote_skins(void)
{
    static int ready;
    if (ready) return;
    for (int skin = 1; skin < MOTE_SKIN_COUNT; ++skin)
        for (int y = 0; y < TILE; ++y)
            for (int x = 0; x < TILE; ++x) {
                Color color = skin <= 3 ? planet(skin, x, y)
                              : skin <= 6 ? flag(skin, x, y) : pet(skin, x, y);
                tiles[skin - 1][y * TILE + x] = color;
            }
    ready = 1;
}

void draw_mote_skin(int x, int y, int r, int skin, Color fill, Color rim)
{
    int ring = r >= 28 ? 2 : 1;
    disk(x, y, r, skin ? rims[skin - 1] : rim);
    if (skin && r >= 5)
        disk_texture(x, y, r - ring, tiles[skin - 1], TILE);
    else
        disk(x, y, r - ring, fill);
}
