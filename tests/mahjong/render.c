#include "arcade.h"
#include "mahjong_modes.h"
#include "mahjong_view.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static unsigned solid, shadows, sparks;
static double signature;

void gpu_triangles(const DrawTriangleBatch *batches, unsigned count)
{
    assert(count == 4);
    solid = batches[2].count;
    shadows = batches[1].count;
    sparks = batches[3].count;
    signature = 0;
    for (unsigned n = 0; n < count; ++n)
        for (unsigned i = 0; i < batches[n].count; ++i)
            for (unsigned k = 0; k < 3; ++k) {
                DrawVertex v = batches[n].triangles[i].vertices[k];
                assert(isfinite(v.x) && isfinite(v.y));
                assert(v.x > -20 && v.x < WIDTH + 20 && v.y > -55 && v.y < HEIGHT + 35);
                signature += v.x * k + v.y;
            }
}

static void render(const TileBoard *board, int selected)
{
    mahjong_view_draw((MahjongViewport){60, 47, 45, 47}, board, 0, selected, -1, -1, false, 0, 0);
}

int main(void)
{
    TileBoard board;
    mahjong_build(&board, &(MahjongRun){.mode = MJ_CLASSIC, .layout = 5}, 12);
    mahjong_view_deal();
    render(&board, -1);
    unsigned first = solid;
    for (unsigned i = 0; i < 48; ++i) {
        mahjong_view_step();
        render(&board, -1);
    }
    assert(solid > first && shadows > 0 && sparks == 0);
    int a, b;
    assert(tile_hint(&board, &a, &b));
    double static_frame = signature;
    render(&board, a);
    assert(signature != static_frame);
    mahjong_view_match(a, b, board.face[a]);
    assert(tile_match(&board, a, b));
    mahjong_view_step();
    render(&board, -1);
    assert(sparks > 0);
    double flight_frame = signature;
    for (unsigned i = 0; i < 13; ++i) mahjong_view_step();
    render(&board, -1);
    assert(sparks > 0 && signature != flight_frame);
    for (unsigned i = 0; i < 40; ++i) mahjong_view_step();
    render(&board, -1);
    assert(sparks == 0 && solid > 0);
    puts("Mahjong 3D deal, selected tile, and match animation checks passed");
}
