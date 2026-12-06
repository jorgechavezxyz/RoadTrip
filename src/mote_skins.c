#include "arcade.h"
#include "mote_skins.h"
#include <math.h>

enum { TILE = 64, THUMB = 32 };
static Color tiles[MOTE_SKIN_COUNT][TILE * TILE];
static Color thumbs[MOTE_SKIN_COUNT][THUMB * THUMB];
static Color edges[MOTE_SKIN_COUNT], base_colors[MOTE_SKIN_COUNT];

const MoteCollection mote_collections[MOTE_COLLECTION_COUNT] = {
    {"Solid colors", MOTE_SOLID, MOTE_UK},
    {"Flags", MOTE_UK, MOTE_GERMAN_EMPIRE},
    {"Historical", MOTE_GERMAN_EMPIRE, MOTE_MARS},
    {"Arcade", MOTE_MARS, MOTE_SKIN_COUNT}
};

const char *const mote_skin_names[MOTE_SKIN_COUNT] = {
    "Cyan", "Cherry", "Tangerine", "Gold", "Lime", "Jade", "Sky", "Cobalt", "Violet",
    "Rose", "Pearl", "Graphite",
    "United Kingdom", "USA", "Texas", "Mexico", "Canada", "Ireland", "Denmark",
    "Italy", "Japan", "Brazil", "Quebec", "Germany", "North Korea", "France",
    "Norway", "Iran", "Iraq", "Ukraine", "Portugal", "Taiwan", "Russia",
    "Switzerland", "Australia", "Nigeria", "Estonia", "Poland", "Spain", "Sweden",
    "German Empire", "Tsarist Russia", "Qing Dynasty",
    "Mars", "Moon", "Earth", "Cat", "Dog", "Alien", "Clover", "Sunset",
    "Fish Hook", "Gentleman", "Prism"
};

static const Color solid_colors[MOTE_UK] = {
    RGB(0, 218, 241), RGB(233, 57, 82), RGB(255, 128, 48), RGB(252, 192, 45),
    RGB(158, 232, 57), RGB(38, 185, 121), RGB(103, 197, 250), RGB(63, 103, 245),
    RGB(159, 106, 245), RGB(247, 122, 177), RGB(241, 245, 255), RGB(66, 75, 90)
};

static const Color white = RGB(253, 249, 242), red = RGB(215, 36, 56);
static const Color blue = RGB(34, 78, 180), navy = RGB(27, 45, 125);
static const Color green = RGB(35, 153, 90), gold = RGB(255, 211, 53);
static const Color black = RGB(32, 32, 39), sky = RGB(38, 159, 225);

static bool oval(float x, float y, float cx, float cy, float rx, float ry)
{
    float dx = x - cx, dy = y - cy;
    return dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry;
}

typedef struct { float x, y; } ArtPoint;

static bool silhouette(float x, float y, const ArtPoint *points, unsigned count)
{
    bool inside = false;
    for (unsigned i = 0, j = count - 1; i < count; j = i++) {
        ArtPoint a = points[i], b = points[j];
        if ((a.y > y) != (b.y > y) &&
            x < a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y)) inside = !inside;
    }
    return inside;
}

static Color planet(MoteSkin skin, float x, float y)
{
    if (skin == MOTE_MARS) {
        if (y < 4 + 0.19f * x) return RGB(251, 205, 168);
        if (oval(x, y, 12, 12, 5, 3) || oval(x, y, 31, 26, 4, 2)
            || oval(x, y, 16, 31, 2, 2)) return RGB(144, 56, 41);
        float ridge = y + 0.18f * x + 0.013f * (x - 16) * (x - 16);
        return (int)(ridge / 4) % 2 ? RGB(218, 87, 53) : RGB(249, 135, 70);
    }
    if (skin == MOTE_MOON) {
        static const ArtPoint craters[] = {{10, 11}, {28, 10}, {16, 27}, {31, 25}, {10, 23}};
        for (unsigned i = 0; i < sizeof(craters) / sizeof(craters[0]); ++i) {
            float size = i % 3 == 0 ? 5 : 3;
            ArtPoint c = craters[i];
            if (oval(x, y, c.x + .5f, c.y + .8f, size, size * .85f))
                return oval(x, y, c.x + .2f, c.y - .4f, size * .75f, size * .64f)
                    ? RGB(99, 111, 140) : RGB(229, 235, 245);
        }
        return (int)(x + 2 * y) % 19 < 3 ? RGB(174, 184, 206) : RGB(197, 209, 230);
    }
    if (y < 3.5f || y > 36.0f) return RGB(225, 242, 250);
    if (oval(x, y, 9, 12, 7, 5) || oval(x, y, 15, 16, 5, 4)
        || oval(x, y, 18, 25, 4, 7) || oval(x, y, 29, 13, 8, 5)
        || oval(x, y, 29, 21, 5, 6) || oval(x, y, 34, 30, 4, 3))
        return (int)(y + x * .68f) % 13 < 4 ? RGB(143, 212, 117) : RGB(49, 169, 114);
    return RGB(36, 122, 215);
}

static Color stripes(float axis, Color a, Color b, Color c)
{
    return axis < 13 ? a : axis < 27 ? b : c;
}

static bool cross(float x, float y, float cx, float width)
{
    return fabsf(x - cx) <= width || fabsf(y - 20) <= width;
}

static bool star(float x, float y, float cx, float cy, float radius)
{
    float dx = (x - cx) / radius, dy = (y - cy) / radius;
    if (fabsf(dx) > 1 || fabsf(dy) > 1) return false;
    static const ArtPoint points[] = {
        {0, -1}, {.24f, -.32f}, {.95f, -.31f}, {.38f, .12f}, {.59f, .81f},
        {0, .40f}, {-.59f, .81f}, {-.38f, .12f}, {-.95f, -.31f}, {-.24f, -.32f}
    };
    return silhouette(dx, dy, points, sizeof(points) / sizeof(points[0]));
}

static bool maple(float x, float y)
{
    static const ArtPoint half[] = {
        {20, 10}, {22.3f, 15}, {24.3f, 13.8f}, {23.8f, 19.8f}, {26.9f, 16.8f},
        {27.7f, 18.6f}, {30, 18.2f}, {29.1f, 22}, {30.2f, 23},
        {23, 25.5f}, {23.7f, 27.5f}, {20.7f, 27}, {20.7f, 31}, {20, 31}
    };
    float u = 20 + fabsf(x - 20) * 1.23f;
    return u <= 30.2f && y >= 10 && y <= 31 &&
           silhouette(u, y, half, sizeof(half) / sizeof(half[0]));
}

static bool fleur(float x, float y, float cx, float cy)
{
    if (oval(x, y, cx, cy - 1.5f, 1, 3)) return true;
    if (oval(x, y, cx - 1.5f, cy - .6f, 1.5f, 1.3f) ||
        oval(x, y, cx + 1.5f, cy - .6f, 1.5f, 1.3f)) return true;
    return fabsf(x - cx) < (y > cy + 1.4f ? 1 : 2) && y > cy && y < cy + 3;
}

static Color union_colors(float x, float y)
{
    float diagonal = fabsf(x - y);
    float other = fabsf(x + y - 39);
    if (cross(x, y, 20, 2)) return red;
    if (cross(x, y, 20, 4)) return white;
    if (diagonal <= 1 || other <= 1) return red;
    return diagonal <= 3 || other <= 3 ? white : navy;
}

static Color flag(MoteSkin skin, float x, float y)
{
    switch (skin) {
    case MOTE_UK: return union_colors(x, y);
    case MOTE_USA:
        if (x < 18 && y < 20)
            return oval(x, y, (int)(x / 4) * 4 + 2, (int)(y / 4) * 4 + 2, 0.8f, 0.8f) ? white : navy;
        return (int)(y * (13.0f / 40.0f)) % 2 ? white : red;
    case MOTE_TEXAS:
        if (x < 15) return star(x, y, 10, 20, 6) ? white : navy;
        return y < 20 ? white : red;
    case MOTE_MEXICO:
        if (oval(x, y, 20, 21, 4.8f, 3.5f) && y > 22) return green;
        if (oval(x, y, 18, 18.5f, 2.3f, 2.9f) ||
            oval(x, y, 21, 20.5f, 2.5f, 1.4f)) return RGB(138, 74, 45);
        if (oval(x, y, 21, 17, 1.3f, .8f)) return gold;
        return stripes(x, green, white, red);
    case MOTE_CANADA: return x < 10 || x >= 30 || maple(x, y) ? red : white;
    case MOTE_IRELAND: return stripes(x, green, white, RGB(246, 138, 50));
    case MOTE_DENMARK: return cross(x, y, 15, 2) ? white : red;
    case MOTE_ITALY: return stripes(x, green, white, red);
    case MOTE_JAPAN: return oval(x, y, 20, 20, 8, 8) ? red : white;
    case MOTE_BRAZIL:
        if (oval(x, y, 20, 20, 7, 7)) {
            if (fabsf(y - 20 - .24f * (x - 20) - .025f * (x - 20) * (x - 20)) <= .8f ||
                oval(x, y, 18, 24, .5f, .5f) || oval(x, y, 22, 24, .6f, .6f)) return white;
            return blue;
        }
        return fabsf(x - 20) + fabsf(y - 20) * 4 / 3 < 17 ? gold : green;
    case MOTE_QUEBEC:
        if (cross(x, y, 20, 2)) return white;
        return fleur(x, y, x < 20 ? 11 : 29, y < 20 ? 11 : 29) ? white : blue;
    case MOTE_GERMANY: return stripes(y, black, red, gold);
    case MOTE_NORTH_KOREA:
        if (y < 6 || y >= 34) return blue;
        if (y < 7.5f || y > 32.5f) return white;
        if (oval(x, y, 15, 20, 6, 6)) return star(x, y, 15, 20, 4) ? red : white;
        return red;
    case MOTE_FRANCE: return stripes(x, blue, white, red);
    case MOTE_NORWAY: return cross(x, y, 15, 1) ? navy : cross(x, y, 15, 3) ? white : red;
    case MOTE_IRAN:
        if (fabsf(x - 20) <= .45f && fabsf(y - 20) <= 3.8f) return red;
        if (oval(x, y, 20, 20, 3.6f, 3.2f) && !oval(x, y, 20, 19.3f, 2.4f, 2.7f)) return red;
        return stripes(y, green, white, red);
    case MOTE_IRAQ:
        if (y >= 18 && y < 22 && x >= 13 && x <= 27 && (int)x % 4 != 0) return green;
        return stripes(y, red, white, black);
    case MOTE_UKRAINE: return y < 20 ? sky : gold;
    case MOTE_PORTUGAL:
        if (oval(x, y, 15, 20, 5, 6)) {
            if (fabsf(x - 15) < 2.4f && fabsf(y - 20) < 3.1f) {
                if (fabsf(x - 15) < .55f || fabsf(y - 20) < .55f) return navy;
                return white;
            }
            return gold;
        }
        return x < 15 ? green : red;
    case MOTE_TAIWAN:
        if (x < 19 && y < 19) {
            float u = x - 12, v = y - 12;
            float a = (u + v) * .7071f, b = (u - v) * .7071f;
            return fabsf(u) + fabsf(v) < 4.6f || fabsf(a) + fabsf(b) < 4.6f ? white : navy;
        }
        return red;
    case MOTE_RUSSIA: return stripes(y, white, blue, red);
    case MOTE_SWITZERLAND:
        return fabsf(x - 20) <= 10 && fabsf(y - 20) <= 10 && cross(x, y, 20, 3) ? white : red;
    case MOTE_AUSTRALIA:
        if (x < 20 && y < 19) return union_colors(2 * x, 2 * y);
        return star(x, y, 14, 27, 4) || star(x, y, 30, 12, 3) ||
               star(x, y, 34, 19, 3) || star(x, y, 26, 23, 3) ||
               star(x, y, 31, 31, 4) ? white : navy;
    case MOTE_NIGERIA: return stripes(x, green, white, green);
    case MOTE_ESTONIA: return stripes(y, sky, black, white);
    case MOTE_POLAND: return y < 20 ? white : red;
    case MOTE_SPAIN: return y < 10 || y >= 30 ? red : gold;
    case MOTE_SWEDEN: return cross(x, y, 15, 2) ? gold : blue;
    case MOTE_GERMAN_EMPIRE: return stripes(y, black, white, red);
    case MOTE_TSARIST_RUSSIA: return stripes(y, black, gold, white);
    case MOTE_QING:
        if (oval(x, y, 12, 12, 3, 3)) return red;
        if (oval(x, y, 24, 21, 9, 4) && !oval(x, y, 21, 18, 6, 4)) return blue;
        if (oval(x, y, 29, 16, 4, 3) || star(x, y, 17, 23, 5)) return blue;
        return gold;
    default: return white;
    }
}

static Color space_cat(float x, float y)
{
    static const Color rainbow[] = {
        RGB(254, 98, 134), RGB(255, 167, 91), RGB(255, 216, 104),
        RGB(114, 226, 162), RGB(90, 184, 255), RGB(172, 126, 255)
    };
    static const ArtPoint face[] = {
        {15, 17}, {15, 12}, {16, 11}, {18, 12}, {21, 15}, {26, 15},
        {29, 11}, {31, 11}, {32, 13}, {32, 17}, {34, 20}, {34, 24},
        {32, 27}, {29, 28}, {20, 28}, {17, 27}, {14, 24}, {14, 20}
    };
    static const ArtPoint stars[] = {{10, 8}, {18, 5}, {6, 15}, {34, 7}, {11, 34}, {29, 35}};
    x = floorf(x) + .5f;
    y = floorf(y) + .5f;
    Color night = y < 20 ? RGB(39, 75, 150) : RGB(24, 48, 111);
    if (oval(x, y, 24, 19.5f, 12.5f, 12.5f)) {
        if (silhouette(x, y, face, sizeof(face) / sizeof(face[0]))) {
            if (oval(x, y, 19.5f, 20, 1.25f, 1.6f) || oval(x, y, 28.5f, 20, 1.25f, 1.6f) ||
                oval(x, y, 24, 22.3f, 1.1f, .65f) ||
                (y >= 24 && y < 25 && x >= 22 && x < 26)) return black;
            if (oval(x, y, 17.5f, 23.1f, 1.5f, .85f) || oval(x, y, 30.5f, 23.1f, 1.5f, .85f) ||
                oval(x, y, 17.6f, 14.2f, 1.4f, 1.3f) || oval(x, y, 30, 14.2f, 1.4f, 1.3f))
                return RGB(246, 151, 190);
            return y > 24 ? RGB(133, 155, 189) : RGB(195, 210, 230);
        }
        if (y > 27 && y < 30 && x > 18 && x < 30) return RGB(235, 125, 178);
        if (!oval(x, y, 24, 19.5f, 11.4f, 11.4f))
            return y < 19 ? RGB(191, 237, 255) : RGB(93, 164, 239);
        return RGB(49, 100, 177);
    }
    float trail = y - (x < 6 ? 19 : x < 11 ? 20.5f : 22);
    if (x < 17 && trail >= 0 && trail < 9) return rainbow[(unsigned)(trail / 1.5f)];
    for (unsigned i = 0; i < sizeof(stars) / sizeof(stars[0]); ++i) {
        float dx = fabsf(x - stars[i].x), dy = fabsf(y - stars[i].y);
        if ((dx < .6f && dy < 1.6f) || (dy < .6f && dx < 1.6f)) return white;
    }
    return night;
}

static Color shiba(float x, float y)
{
    static const ArtPoint ears[] = {{7, 15}, {9, 4}, {11, 3}, {18, 11},
                                    {25, 9}, {31, 3}, {33, 4}, {35, 16}};
    static const ArtPoint inner_left[] = {{10, 12}, {11, 6}, {15, 11}};
    static const ArtPoint inner_right[] = {{27, 11}, {32, 6}, {33, 14}};
    Color coat = RGB(222, 161, 89), cheek = RGB(249, 222, 168);
    Color shadow = RGB(177, 118, 65), ink = RGB(48, 37, 34);
    Color backdrop = y < 20 ? RGB(228, 190, 124) : RGB(179, 130, 76);
    if (silhouette(x, y, ears, sizeof(ears) / sizeof(ears[0]))) {
        if (silhouette(x, y, inner_left, sizeof(inner_left) / sizeof(inner_left[0])) ||
            silhouette(x, y, inner_right, sizeof(inner_right) / sizeof(inner_right[0])))
            return shadow;
        backdrop = coat;
    }
    if (!oval(x, y, 20.9f, 21.5f, 16.5f, 13.9f) &&
        !oval(x, y, 22.3f, 30, 14.1f, 12)) return backdrop;
    if (oval(x, y, 13.3f, 16.5f - (x - 13.3f) * .13f, 2.7f, 2.05f) ||
        oval(x, y, 24.5f, 17.8f + (x - 24.5f) * .08f, 3.25f, 2.25f)) {
        if (oval(x, y, 12.15f, 15.8f, .55f, .55f) || oval(x, y, 23.1f, 16.9f, .65f, .65f))
            return white;
        if (oval(x, y, 14.7f, 16.5f, 1.3f, 1.55f) || oval(x, y, 26.4f, 18, 1.25f, 1.55f))
            return RGB(231, 219, 186);
        return ink;
    }
    if (oval(x, y, 10.2f, 22.3f, 3.8f, 2.4f)) {
        if (oval(x, y, 9.6f, 21.3f, 1.35f, .55f)) return RGB(117, 97, 77);
        return ink;
    }
    float smile = 27.2f - .035f * (x - 14) * (x - 14);
    if (x > 9 && x < 21 && fabsf(y - smile) < .65f) return ink;
    if (oval(x, y, 12.5f, 13.3f, 2.7f, .95f) || oval(x, y, 24.9f, 14.3f, 3.2f, 1.1f))
        return RGB(245, 201, 134);
    if (oval(x, y, 15.3f, 25.9f, 10.8f, 6.5f) ||
        oval(x, y, 28.5f, 25.4f, 7.4f, 5.4f) || y > 30.5f)
        return y > 30.5f ? cheek : RGB(255, 233, 185);
    return oval(x, y, 19.7f, 19.5f, 13.1f, 10.8f) ? coat : RGB(198, 135, 71);
}

static Color arcade(MoteSkin skin, float x, float y)
{
    switch (skin) {
    case MOTE_MARS:
    case MOTE_MOON:
    case MOTE_EARTH: return planet(skin, x, y);
    case MOTE_CAT: return space_cat(x, y);
    case MOTE_DOG: return shiba(x, y);
    case MOTE_ALIEN:
        if (!oval(x, y, 20, 20, 13, 15)) return RGB(82, 75, 160);
        if (oval(x, y, 13, 17.1f, 1.1f, .8f) || oval(x, y, 25, 17.1f, 1.1f, .8f)) return white;
        if (oval(x, y, 14, 18 + (x - 14) * .35f, 4, 2) ||
            oval(x, y, 26, 18 - (x - 26) * .35f, 4, 2) ||
            (fabsf(y - 26) < 0.7f && fabsf(x - 20) < 3)) return black;
        if (oval(x, y, 13, 23, 2.9f, 1.1f) || oval(x, y, 27, 23, 2.9f, 1.1f)) return green;
        return RGB(163, 233, 121);
    case MOTE_CLOVER:
        if (oval(x, y, 15.7f, 15.6f, 3.4f, 3.4f) || oval(x, y, 24.3f, 15.6f, 3.4f, 3.4f) ||
            oval(x, y, 15.7f, 23.4f, 3.4f, 3.4f) || oval(x, y, 24.3f, 23.4f, 3.4f, 3.4f))
            return RGB(92, 200, 124);
        if (oval(x, y, 15, 15, 6, 6) || oval(x, y, 25, 15, 6, 6) ||
            oval(x, y, 15, 24, 6, 6) || oval(x, y, 25, 24, 6, 6) ||
            (y >= 23 && y <= 33 && fabsf(x - 20 - (y - 23) / 3) <= 1)) return green;
        return gold;
    case MOTE_SUNSET:
        if (oval(x, y, 20, 20, 10, 10) && (y < 20 || (int)y % 4 < 2)) return gold;
        if (y > 29 + fabsf(x - 10) * .6f || y > 28 + fabsf(x - 33) * .5f)
            return RGB(57, 47, 116);
        return stripes(y, RGB(112, 68, 151), RGB(192, 78, 132), RGB(102, 65, 155));
    case MOTE_FISH_HOOK:
        if ((fabsf(x - 23) < 0.8f && y > 3 && y < 25) ||
            (y >= 21 && oval(x, y, 18, 24, 7, 8) && !oval(x, y, 18, 24, 5, 6)) ||
            (x >= 11 && x <= 14 && y >= 20 && y <= 24 && x - 11 <= y - 20)) return white;
        return RGB(26, 103, 122);
    case MOTE_GENTLEMAN:
        if (y > 14 && y < 16 && fabsf(x - 20) < 7) return RGB(132, 58, 80);
        if ((y >= 10 && y <= 16 && fabsf(x - 20) <= 7) || (fabsf(y - 17) < 0.7f && fabsf(x - 20) <= 11) ||
            oval(x, y, 15, 26, 6, 2) || oval(x, y, 25, 26, 6, 2)) return black;
        if (oval(x, y, 15, 21, 1, 1.4f) || oval(x, y, 25, 21, 1, 1.4f)) return black;
        return RGB(107, 219, 164);
    default:
        if (fabsf(x - 20) * .85f + fabsf(y - 20) < 12)
            return stripes(x, RGB(250, 203, 226), RGB(208, 218, 254), RGB(167, 251, 233));
        return stripes((int)(x + y * 2) % 40, RGB(226, 90, 163), RGB(95, 119, 240), RGB(43, 216, 186));
    }
}

static Color mix(Color a, Color b, unsigned weight)
{
    unsigned inv = 32 - weight;
    unsigned r = ((a & 31) * inv + (b & 31) * weight + 16) >> 5;
    unsigned g = ((a >> 5 & 63) * inv + (b >> 5 & 63) * weight + 16) >> 5;
    unsigned blue_channel = ((a >> 11) * inv + (b >> 11) * weight + 16) >> 5;
    return (Color)(r | g << 5 | blue_channel << 11);
}

static Color skin_art(MoteSkin skin, float x, float y)
{
    if (skin < MOTE_UK) return solid_colors[skin];
    return skin < MOTE_MARS ? flag(skin, x, y) : arcade(skin, x, y);
}

void prepare_mote_skins(void)
{
    static bool ready;
    if (ready) return;
    /* Bake lighting once. Gameplay still draws one texture and one rim per cell. */
    for (MoteSkin skin = MOTE_SOLID; skin < MOTE_SKIN_COUNT; ++skin) {
        Color center = skin_art(skin, 20, 20);
        Color near_center = skin_art(skin, 13, 12);
        base_colors[skin] = mix(center, near_center, 20);
        edges[skin] = mix(base_colors[skin], black, 22);
        for (int y = 0; y < TILE; ++y) {
            for (int x = 0; x < TILE; ++x) {
                float u = (x + .5f) * (40.0f / TILE);
                float v = (y + .5f) * (40.0f / TILE);
                float dx = (u - 17) / 22, dy = (v - 15) / 23;
                float distance = dx * dx + dy * dy;
                Color color = skin_art(skin, u, v);
                unsigned shade = (unsigned)fminf(9, distance * 6);
                unsigned shine = (unsigned)fmaxf(0, 5 - distance * 25);
                tiles[skin][y * TILE + x] = mix(mix(color, black, shade), white, shine);
            }
        }
        for (int y = 0; y < THUMB; ++y) {
            for (int x = 0; x < THUMB; ++x) {
                const Color *p = &tiles[skin][y * 2 * TILE + x * 2];
                thumbs[skin][y * THUMB + x] = mix(mix(p[0], p[1], 16),
                                                 mix(p[TILE], p[TILE + 1], 16), 16);
            }
        }
    }
    ready = true;
}

void draw_mote_skin(int x, int y, int r, MoteSkin skin, Color fill, Color rim)
{
    int ring = r >= 28 ? 2 : 1;
    bool textured = skin != MOTE_SOLID || fill == solid_colors[MOTE_SOLID];
    if (textured) {
        fill = base_colors[skin];
        rim = edges[skin];
    }
    disk(x, y, r, rim);
    if (textured && r >= 5)
        disk_texture(x, y, r - ring, r < 20 ? thumbs[skin] : tiles[skin], r < 20 ? THUMB : TILE);
    else
        disk(x, y, r - ring, fill);
}
