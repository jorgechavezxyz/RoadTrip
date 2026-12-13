/* Voidrun's world: polygonal tunnels stored as a wrapped tile map, the
 * runner's physics, and the level builder. Nothing in here draws, plays
 * sound or reads the pad, so tests/voidrun_core builds it on a computer.
 *
 * Coordinates. A tunnel's cross-section is a regular polygon centred on the
 * origin of the (x, y) plane; z runs forward down the tunnel. Face i has the
 * outward normal o_i = (sin f, -cos f) and the tangent t_i = (cos f, sin f),
 * where f = i * 2pi / sides, so face 0 is the floor at the bottom and faces
 * count round to the right. Its plane is dot(p, o_i) = apothem. Each face
 * holds per_face tiles side by side; the map's columns run round the whole
 * circumference (column = face * per_face + tile) and its rows are
 * VR_ROW_LEN long. Gravity is a unit vector in the (x, y) plane: it only
 * ever changes to the outward normal of a face the runner touches. */
#ifndef VOIDRUN_WORLD_H
#define VOIDRUN_WORLD_H

#include <stdbool.h>
#include <stdint.h>

#define VR_ROW_LEN 2.5f
#define VR_RADIUS 0.42f     /* the runner's body, a circle across the tunnel */
#define VR_HEIGHT 1.0f      /* how tall the runner is drawn */
#define VR_RAMP_RISE 1.5f   /* a launch slope climbs this far over one row */
#define VR_DESCENT_GRAVITY 0.65f
#define VR_DT (1.0f / 120)  /* the fixed physics step */

enum { VR_MAX_COLS = 24, VR_RING = 192, VR_VIEW_ROWS = 44, VR_SHAPE_COUNT = 11 };

typedef enum {
    VT_EMPTY,     /* a hole: no geometry at all */
    VT_SOLID,
    VT_FRACTURE,  /* cracks when stood on, then falls away, setting off its neighbours */
    VT_CRYO,      /* ice: little traction */
    VT_THRUST,    /* conveyor forward: faster */
    VT_DRAG,      /* conveyor backward: slower */
    VT_DRIFT_L,   /* conveyor round the tunnel, towards lower columns */
    VT_DRIFT_R,   /* conveyor round the tunnel, towards higher columns */
    VT_LUMEN,     /* a light: lights up Blackout tiles round it */
    VT_BLACKOUT,  /* solid, but dark unless lit */
    VT_RAMP,      /* a launch slope rising VR_RAMP_RISE along its row */
    VT_FALLING,   /* a collapsed Fracture tile on its way out: no collision */
    VT_BRIDGE,    /* an energy bridge a runner built over a gap: fades back to a hole */
    VT_KIND_COUNT
} VrTile;

typedef struct {
    uint8_t sides, per_face;
    float apothem, face_width, tile_width;
} VrShape;
extern VrShape vr_shapes[VR_SHAPE_COUNT];
/* Fill in the derived widths. Safe to call more than once. */
void vr_shapes_init(void);

enum { ROW_FINISH = 1, ROW_CHECKPOINT = 2, ROW_TRANSITION = 4 };
typedef struct {
    int32_t index;                 /* absolute row number, -1 when unused */
    uint8_t shape, flags;
    int8_t shard;                  /* column of a Flux Shard, or -1 */
    bool shard_taken;
    int8_t box_col[2];             /* Cargo Prisms standing on this row, -1 for none */
    uint8_t box_h[2];              /* their heights in tenths of a unit */
    uint8_t kind[VR_MAX_COLS];
    uint8_t timer[VR_MAX_COLS];    /* Fracture: frames to collapse; Falling: frames fallen */
    uint8_t segment;               /* which designed segment built this row (for the overlay) */
    uint8_t tint;                  /* the tunnel's colour, an index into the palette */
} VrRow;

/* ---- save states (runner.c) ----
 * The memory behind the map and the level builder: plain data, no
 * pointers, saved and restored byte for byte. vr_builder is extern below. */
typedef struct { void *data; unsigned size; } VrMemory;
void vr_map_memory(VrMemory *map);
void vr_builder_memory(VrMemory counters[2]); /* rows built so far, current segment */

/* ---- the map ---- */
VrRow *vr_row(int index);          /* NULL when not built (yet, or any more) */
int vr_row_of(float z);
int vr_cols(int shape);
int vr_tile(int row, int col);     /* VT_EMPTY off the map */
bool vr_tile_solid(int kind);      /* everything with collision */
/* Advance Fracture countdowns and falling tiles by one 60 Hz frame. */
void vr_tiles_update(void);
void vr_fracture_touch(int row, int col);

/* ---- geometry ---- */
void vr_face_frame(int shape, int face, float *ox, float *oy, float *tx, float *ty);
/* A point on face `face`, `u` along it from its middle, `h` above it. */
void vr_face_point(int shape, int face, float u, float h, float *x, float *y);
/* Which face and column a cross-section point lies over, by angle. */
int vr_column_at(int shape, float x, float y, int *face, float *u);

/* ---- characters ----
 * Every runner has its own stats; what makes each one play differently is
 * a set of traits, which the physics checks. */
enum {
    TR_BUILDUP = 1,        /* gathers speed the longer it runs */
    TR_HOLD_SLOWFALL = 2,  /* holding Cross while falling falls a little slower */
    TR_CARRY = 4,          /* a jump carries extra forward speed through the air */
    TR_BOUNCE = 8,         /* bounces whenever it lands; holding Cross bounces higher */
    TR_LIGHT = 16,         /* running over Fracture tiles doesn't crack them */
    TR_LIGHT_JUMP = 32,    /* ... and nor does jumping off them */
    TR_CHAIN = 64,         /* jumps made soon after landing get stronger, up to three */
    TR_MAGNET = 128,       /* in the air, pulls itself towards Flux Shards ahead */
    TR_ECHO = 256,         /* runs with duplicates and can take one over (runner.c) */
    TR_BRIDGE = 512,       /* builds short-lived energy bridges over gaps on its line */
    TR_GRAVITY = 1024,     /* Cross in the air flips gravity; holding at the top of a jump floats */
    TR_DASH = 2048,        /* Cross in the air dashes forward; again stops the dash */
    TR_ICE_GRIP = 4096,    /* full traction on Cryo */
    TR_ICE_SPEED = 8192,   /* runs faster on Cryo */
};
typedef struct {
    const char *name, *blurb, *ability_name;
    float run_speed;    /* forward speed it settles at, units per second */
    float lat_max;      /* top sideways speed */
    float ground_accel, air_accel;
    float jump_speed;   /* launch speed of a jump */
    float hold_time;    /* how long holding Cross keeps lifting */
    float gravity;
    float fall_scale;   /* gravity while falling, as a share of `gravity` */
    float fall_cap;     /* fastest fall, units per second (0: the usual 30) */
    float tap_cut;      /* letting go of Cross early cuts the rise to this */
    float bridge_rows;  /* TR_BRIDGE: longest gap it bridges, in rows */
    float bridge_speed; /* TR_BRIDGE: speed on a bridge, times run_speed */
    uint16_t traits;
    uint16_t cost;      /* Flux Shards to unlock; 0 = from the start */
    uint8_t look;       /* sprite body plan */
    uint8_t alternate;  /* 0, or 1 + the main runner it is a variation of */
    uint8_t colors[4][3];
} VrCharacter;
enum { VR_CHARACTER_COUNT = 15 };
extern const VrCharacter vr_characters[VR_CHARACTER_COUNT];
/* The bridge energy a TR_BRIDGE runner has, 0-1, is in VrPlayer.energy. */

/* ---- the runner ---- */
typedef struct { float lateral; bool jump_held, jump_pressed; } VrInput;

enum {
    EV_JUMP = 1, EV_LAND = 2, EV_SHIFT = 4, EV_FALL_OUT = 8, EV_SHARD = 16,
    EV_FRACTURE = 32, EV_LAUNCH = 64, EV_BUMP = 128, EV_ABILITY = 256,
    EV_BRIDGE = 512, EV_BOUNCE = 1024
};

typedef struct {
    float x, y, z;            /* body centre in the cross-section, distance down the tunnel */
    float vx, vy, vz;
    float gx, gy;             /* gravity direction (unit) */
    int shape;                /* the tunnel shape at z */
    int face;                 /* the face gravity points into, -1 before any contact */
    bool grounded, jumping, out, failed;
    int support;              /* tile kind underfoot, or -1 */
    int support_col;
    float hold, coyote, buffer;
    float out_time, air_time;
    float boost;              /* seconds of Thrust speed left */
    float shift_time;         /* seconds since gravity last turned */
    bool air_used;            /* the one mid-air ability of a jump is spent */
    float safe_z;             /* last solid ground stood on, for recovery */
    float safe_x, safe_y, safe_gx, safe_gy;
    uint32_t events;          /* EV_ flags raised during the last step */
    uint8_t character;
    bool ghost;               /* an ECHO duplicate: breaks nothing, collects nothing */
    bool dashing;             /* TR_DASH: the dash is on */
    uint8_t chain;            /* TR_CHAIN: jumps in the chain so far */
    unsigned shifts, shards;
    float momentum;           /* TR_BUILDUP: 0 at the start of a run, 1 at full speed */
    float carry;              /* TR_CARRY: extra forward speed held through a jump */
    float since_land;         /* seconds since the last landing */
    float energy;             /* TR_BRIDGE: bridge energy, 0-1 */
    float float_time;         /* TR_GRAVITY: seconds of floating used this jump */
    float dash_time;          /* TR_DASH: seconds the dash has run */
    int32_t pull_row;         /* TR_MAGNET: row of the shard it pulls to, -1 for none */
} VrPlayer;

void vr_player_spawn(VrPlayer *p, int character, float z);
/* One fixed physics step of VR_DT seconds. */
void vr_player_step(VrPlayer *p, VrInput in);
/* Put the runner back on its last safe ground (Reserve Crew). */
void vr_player_recover(VrPlayer *p);
/* Spring the runner off something under it (an ECHO duplicate): a jump. */
void vr_player_spring(VrPlayer *p, float speed);
/* Where the runner's shadow falls: along gravity, onto the first face it
 * meets. False over a hole, or when the runner is out of the tunnel. */
bool vr_shadow(const VrPlayer *p, int *face, float *u, float *h, float *distance);
void vr_box_bounds(const VrRow *r, int box, int *face, float *u0, float *u1, float *z0, float *z1, float *top);
/* The face height of the floor under the runner, for ramps. */
float vr_support_height(int kind, float z);

/* ---- levels ---- */
typedef enum { TIER_EASY, TIER_INTER, TIER_HARD, TIER_EXPERT, TIER_COUNT } VrTier;
typedef enum {
    PAT_RUNWAY, PAT_OPENING, PAT_STAGGER, PAT_BROKEN, PAT_BRIDGE, PAT_ISLANDS, PAT_CHECKER,
    PAT_STAIRS, PAT_SPIRAL, PAT_RINGS, PAT_WALL_TRANSFER, PAT_CEILING_TRANSFER, PAT_COLLAPSE,
    PAT_FROZEN, PAT_CONVEYOR, PAT_CARGO, PAT_DARK, PAT_LAUNCH, PAT_COUNT
} VrPattern;
extern const char *const vr_pattern_names[PAT_COUNT];

typedef struct {
    uint8_t pattern, tier, rows, a, b; /* a, b: pattern-specific knobs */
} VrSegment;
extern const VrSegment vr_segments[];
extern const int vr_segment_count;

/* Mechanics a campaign level may use, introduced one at a time. */
enum {
    MECH_HOLES = 1, MECH_WALLS = 2, MECH_FRACTURE = 4, MECH_CRYO = 8, MECH_CONVEYOR = 16,
    MECH_DARK = 32, MECH_RAMP = 64, MECH_CARGO = 128, MECH_SHAPES = 256
};
typedef struct {
    const char *name;
    uint8_t region, shape;
    uint8_t rows;       /* length in rows, 60-180 */
    uint8_t max_tier;
    uint16_t mechanics; /* MECH_ flags allowed */
    uint16_t focus;     /* the mechanic this level introduces or leans on */
} VrLevel;
enum { VR_REGION_COUNT = 9, VR_LEVEL_COUNT = 60 };
typedef struct { const char *name, *blurb; uint8_t first, count; int8_t x, y; uint8_t needs[2]; } VrRegion;
extern const VrRegion vr_regions[VR_REGION_COUNT];
extern const VrLevel vr_levels[VR_LEVEL_COUNT];

typedef struct {
    bool endless;
    int level;              /* campaign level, 0-based */
    int length;             /* rows to the finish in a campaign level */
    uint32_t rng;
    int path;               /* the column the guaranteed route has reached */
    int shape;
    int recent[8];          /* segments used lately, for no short repeats */
    int recent_count;
    int hard_run;           /* hard segments in a row, for recovery breaks */
    int since_shape;        /* rows since the tunnel last changed shape */
    int last_segment;
    int last_tier;
    bool finished;          /* the finish row is built */
    int tint;               /* colour of the rows being built */
} VrBuilder;
extern VrBuilder vr_builder;

void vr_begin_endless(uint32_t seed, int shape);
void vr_begin_level(int level);
/* Build rows until the map reaches row `upto`. */
void vr_build_to(int upto);
/* The tier weights for Beyond the Rim at a distance in metres (sum 100). */
void vr_band_weights(float metres, int weights[TIER_COUNT]);
/* Tests can watch every segment as it is placed. */
extern void (*vr_on_segment)(int segment, int first_row, int rows, int tier);

#endif
