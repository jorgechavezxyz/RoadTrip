#include "achievements.h"
#include "arcade.h"
#include "celebrate.h"
#include "audio.h"
#include "arena_grid.h"
#include "rivals.h"
#include <math.h>
#include <pspctrl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum {
    FIELD_W = 5400, FIELD_H = 4000, PILOTS = 16, TARGETS = 640, SHOTS = 320, MAX_PORTS = 11
};

typedef enum {
    REGEN, MAX_HEALTH, BODY_DAMAGE, BULLET_SPEED, PENETRATION, BULLET_DAMAGE, RELOAD,
    MOVE_SPEED, BULLET_RANGE, STAT_COUNT
} Stat;
enum { STAT_CAP = 7 };

typedef struct { float x, y; } Point;
typedef struct {
    Point pos, vel;
    float aim, strafe, aim_error;
    Point dodge;
    int hp, body_cooldown, hit_delay, recovery, fade;
    uint16_t wait[MAX_PORTS];
    unsigned score, build;
    unsigned maneuver_until, next_lapse, lapse_until, next_target, born;
    int rival_target, shape_target, avoid_target;
    uint8_t stats[STAT_COUNT];
} Tank;
typedef struct {
    Point pos, vel;
    float angle;
    int hp, delay;
    unsigned kind;
} Target;
typedef struct {
    Point pos, vel;
    int life, power;
    unsigned owner, mode;
    unsigned pierces;
    int radius, age;
    float cruise;
    bool deferred;
    uint32_t hit[(PILOTS + TARGETS + 31) / 32];
} Shot;
typedef struct {
    const char *name, *note;
    int hp;
    float speed;
    unsigned unlock;
} Build;

enum { BOLT, DRONE, TRAP, TURRET, SWARM, MINION, HYBRID_DRONE, SKIMMER, ROCKET, GLIDER };
/* angle, offset, length, width, mode, delay %, reload x10, damage %, recoil x10 */
typedef struct { int angle, offset, length, width, mode, delay, reload, damage, recoil; } Port;
typedef struct { unsigned count; Port ports[MAX_PORTS]; } Rig;

typedef enum {
    T_TANK,
    T_TWIN,
    T_SNIPER,
    T_MACHINE_GUN,
    T_FLANK_GUARD,
    T_SMASHER,
    T_TRIPLE_SHOT,
    T_QUAD_TANK,
    T_TWIN_FLANK,
    T_ASSASSIN,
    T_OVERSEER,
    T_HUNTER,
    T_TRAPPER,
    T_DESTROYER,
    T_GUNNER,
    T_TRI_ANGLE,
    T_AUTO_3,
    T_SPRAYER,
    T_TRIPLET,
    T_PENTA_SHOT,
    T_SPREAD_SHOT,
    T_OCTO_TANK,
    T_TRIPLE_TWIN,
    T_BATTLESHIP,
    T_RANGER,
    T_STALKER,
    T_OVERLORD,
    T_NECROMANCER,
    T_MANAGER,
    T_OVERTRAPPER,
    T_FACTORY,
    T_PREDATOR,
    T_STREAMLINER,
    T_TRI_TRAPPER,
    T_GUNNER_TRAPPER,
    T_MEGA_TRAPPER,
    T_AUTO_TRAPPER,
    T_HYBRID,
    T_ANNIHILATOR,
    T_SKIMMER,
    T_ROCKETEER,
    T_GLIDER,
    T_AUTO_GUNNER,
    T_BOOSTER,
    T_FIGHTER,
    T_AUTO_5,
    T_LANDMINE,
    T_AUTO_SMASHER,
    T_SPIKE,
    BUILD_COUNT
} BuildId;

static const Rig rigs[BUILD_COUNT] = {
    [T_TANK] = {1, {{0,0,23,5,BOLT,0,10,100,10}}},
    [T_TWIN] = {2, {{0,-6,24,4,BOLT,0,10,65,7}, {0,6,24,4,BOLT,50,10,65,7}}},
    [T_SNIPER] = {1, {{0,0,29,5,BOLT,0,15,100,30}}},
    [T_MACHINE_GUN] = {1, {{0,0,24,9,BOLT,0,5,70,10}}},
    [T_FLANK_GUARD] = {2, {{0,0,23,5,BOLT,0,10,100,10}, {180,0,20,5,BOLT,0,10,100,10}}},
    [T_SMASHER] = {0, {{0}}},
    [T_TRIPLE_SHOT] = {3, {{-45,0,23,5,BOLT,0,10,70,10}, {0,0,23,5,BOLT,0,10,70,10}, {45,0,23,5,BOLT,0,10,70,10}}},
    [T_QUAD_TANK] = {4, {{0,0,23,5,BOLT,0,10,75,10}, {90,0,23,5,BOLT,0,10,75,10}, {180,0,23,5,BOLT,0,10,75,10}, {270,0,23,5,BOLT,0,10,75,10}}},
    [T_TWIN_FLANK] = {4, {{0,-6,24,4,BOLT,0,10,50,10}, {0,6,24,4,BOLT,50,10,50,10}, {180,-6,24,4,BOLT,0,10,50,10}, {180,6,24,4,BOLT,50,10,50,10}}},
    [T_ASSASSIN] = {1, {{0,0,33,5,BOLT,0,20,100,30}}},
    [T_OVERSEER] = {2, {{90,0,18,6,DRONE,0,60,70,10}, {270,0,18,6,DRONE,0,60,70,10}}},
    [T_HUNTER] = {2, {{0,0,28,5,BOLT,0,25,75,3}, {0,0,24,7,BOLT,20,25,75,3}}},
    [T_TRAPPER] = {1, {{0,0,17,6,TRAP,0,15,100,10}}},
    [T_DESTROYER] = {1, {{0,0,24,9,BOLT,0,40,300,150}}},
    [T_GUNNER] = {4, {{0,-8,16,3,BOLT,50,10,50,2}, {0,8,16,3,BOLT,75,10,50,2}, {0,-4,21,3,BOLT,0,10,50,2}, {0,4,21,3,BOLT,25,10,50,2}}},
    [T_TRI_ANGLE] = {3, {{0,0,24,5,BOLT,0,10,100,2}, {150,0,20,4,BOLT,50,10,20,25}, {210,0,20,4,BOLT,50,10,20,25}}},
    [T_AUTO_3] = {3, {{0,0,19,4,TURRET,0,10,60,0}, {120,0,19,4,TURRET,0,10,60,0}, {240,0,19,4,TURRET,0,10,60,0}}},
    [T_SPRAYER] = {2, {{0,0,28,4,BOLT,50,10,10,0}, {0,0,24,9,BOLT,0,5,70,10}}},
    [T_TRIPLET] = {3, {{0,-6,20,4,BOLT,50,10,60,5}, {0,6,20,4,BOLT,50,10,60,5}, {0,0,25,4,BOLT,0,10,60,5}}},
    [T_PENTA_SHOT] = {5, {{-45,0,20,4,BOLT,66,10,55,7}, {45,0,20,4,BOLT,66,10,55,7}, {-22,0,23,4,BOLT,33,10,55,7}, {22,0,23,4,BOLT,33,10,55,7}, {0,0,27,4,BOLT,0,10,55,7}}},
    [T_SPREAD_SHOT] = {11, {{0,0,24,5,BOLT,0,20,100,1}, {-15,0,22,3,BOLT,16,20,60,1}, {15,0,22,3,BOLT,16,20,60,1}, {-30,0,21,3,BOLT,33,20,60,1}, {30,0,21,3,BOLT,33,20,60,1}, {-45,0,20,3,BOLT,50,20,60,1}, {45,0,20,3,BOLT,50,20,60,1}, {-60,0,19,3,BOLT,66,20,60,1}, {60,0,19,3,BOLT,66,20,60,1}, {-75,0,18,3,BOLT,83,20,60,1}, {75,0,18,3,BOLT,83,20,60,1}}},
    [T_OCTO_TANK] = {8, {{0,0,23,4,BOLT,0,10,65,10}, {45,0,23,4,BOLT,50,10,65,10}, {90,0,23,4,BOLT,0,10,65,10}, {135,0,23,4,BOLT,50,10,65,10}, {180,0,23,4,BOLT,0,10,65,10}, {225,0,23,4,BOLT,50,10,65,10}, {270,0,23,4,BOLT,0,10,65,10}, {315,0,23,4,BOLT,50,10,65,10}}},
    [T_TRIPLE_TWIN] = {6, {{0,-6,24,4,BOLT,0,10,50,10}, {0,6,24,4,BOLT,50,10,50,10}, {120,-6,24,4,BOLT,0,10,50,10}, {120,6,24,4,BOLT,50,10,50,10}, {240,-6,24,4,BOLT,0,10,50,10}, {240,6,24,4,BOLT,50,10,50,10}}},
    [T_BATTLESHIP] = {4, {{90,-5,19,3,SWARM,0,10,15,10}, {90,5,19,3,SWARM,0,10,15,10}, {270,-5,19,3,SWARM,0,10,15,10}, {270,5,19,3,SWARM,0,10,15,10}}},
    [T_RANGER] = {1, {{0,0,33,5,BOLT,0,20,100,30}}},
    [T_STALKER] = {1, {{0,0,31,7,BOLT,0,20,100,30}}},
    [T_OVERLORD] = {4, {{0,0,18,6,DRONE,0,60,70,10}, {90,0,18,6,DRONE,0,60,70,10}, {180,0,18,6,DRONE,0,60,70,10}, {270,0,18,6,DRONE,0,60,70,10}}},
    [T_NECROMANCER] = {0, {{0}}},
    [T_MANAGER] = {1, {{0,0,18,6,DRONE,0,30,70,10}}},
    [T_OVERTRAPPER] = {3, {{0,0,17,6,TRAP,0,15,100,10}, {120,0,18,6,DRONE,0,60,70,10}, {240,0,18,6,DRONE,0,60,70,10}}},
    [T_FACTORY] = {1, {{0,0,18,8,MINION,0,30,70,10}}},
    [T_PREDATOR] = {3, {{0,0,28,5,BOLT,0,30,75,3}, {0,0,24,7,BOLT,20,30,75,3}, {0,0,20,9,BOLT,40,30,75,3}}},
    [T_STREAMLINER] = {5, {{0,0,28,5,BOLT,0,10,20,2}, {0,0,26,5,BOLT,20,10,20,2}, {0,0,24,5,BOLT,40,10,20,2}, {0,0,22,5,BOLT,60,10,20,2}, {0,0,20,5,BOLT,80,10,20,2}}},
    [T_TRI_TRAPPER] = {3, {{0,0,17,6,TRAP,0,15,100,10}, {120,0,17,6,TRAP,0,15,100,10}, {240,0,17,6,TRAP,0,15,100,10}}},
    [T_GUNNER_TRAPPER] = {3, {{0,-4,19,3,BOLT,66,10,50,10}, {0,4,19,3,BOLT,33,10,50,10}, {180,0,17,8,TRAP,0,30,100,10}}},
    [T_MEGA_TRAPPER] = {1, {{0,0,17,9,TRAP,0,33,160,10}}},
    [T_AUTO_TRAPPER] = {2, {{0,0,17,6,TRAP,0,15,100,10}, {0,0,19,4,TURRET,0,10,60,0}}},
    [T_HYBRID] = {2, {{0,0,24,9,BOLT,0,40,300,150}, {180,0,18,6,HYBRID_DRONE,0,60,70,10}}},
    [T_ANNIHILATOR] = {1, {{0,0,25,12,BOLT,0,40,300,170}}},
    [T_SKIMMER] = {1, {{0,0,22,9,SKIMMER,0,40,100,30}}},
    [T_ROCKETEER] = {1, {{0,0,22,8,ROCKET,0,40,100,30}}},
    [T_GLIDER] = {1, {{0,0,22,8,GLIDER,0,40,100,30}}},
    [T_AUTO_GUNNER] = {5, {{0,-8,16,3,BOLT,50,10,50,2}, {0,8,16,3,BOLT,75,10,50,2}, {0,-4,21,3,BOLT,0,10,50,2}, {0,4,21,3,BOLT,25,10,50,2}, {0,0,19,4,TURRET,0,10,60,0}}},
    [T_BOOSTER] = {5, {{0,0,24,5,BOLT,0,10,100,2}, {135,0,17,4,BOLT,66,10,20,10}, {225,0,17,4,BOLT,66,10,20,10}, {150,0,20,4,BOLT,33,10,20,25}, {210,0,20,4,BOLT,33,10,20,25}}},
    [T_FIGHTER] = {5, {{0,0,24,5,BOLT,0,10,100,2}, {90,0,20,5,BOLT,0,15,80,10}, {270,0,20,5,BOLT,0,15,80,10}, {150,0,20,4,BOLT,50,10,20,25}, {210,0,20,4,BOLT,50,10,20,25}}},
    [T_AUTO_5] = {5, {{0,0,19,4,TURRET,0,10,60,0}, {72,0,19,4,TURRET,0,10,60,0}, {144,0,19,4,TURRET,0,10,60,0}, {216,0,19,4,TURRET,0,10,60,0}, {288,0,19,4,TURRET,0,10,60,0}}},
    [T_LANDMINE] = {0, {{0}}},
    [T_AUTO_SMASHER] = {1, {{0,0,19,4,TURRET,0,10,60,0}}},
    [T_SPIKE] = {0, {{0}}},
};

/* How each class plays, shown beside the upgrade choices. */
static const char *const build_tips[BUILD_COUNT] = {
    [T_TANK] = "One barrel, all-round. Good while you level up.",
    [T_TWIN] = "Steady stream from two barrels. Strong early pick for farming shapes.",
    [T_SNIPER] = "Fast shots and a wider view. Keep your distance and pick targets off.",
    [T_MACHINE_GUN] = "Sprays a cone of quick bullets. Great up close, weak at range.",
    [T_FLANK_GUARD] = "A rear gun covers your back while you run or chase.",
    [T_SMASHER] = "No guns. Put points in health and body damage, then ram.",
    [T_TRIPLE_SHOT] = "Three-way spread hits crowds and shapes at once.",
    [T_QUAD_TANK] = "Shoots all four ways. Hard to sneak up on.",
    [T_TWIN_FLANK] = "Twin barrels front and back. Good for holding a spot.",
    [T_ASSASSIN] = "Even longer reach than Sniper. Stay far back and aim carefully.",
    [T_OVERSEER] = "Drones follow your aim. Keep them between you and danger.",
    [T_HUNTER] = "Fires a big shot behind a small one. Strong single target hits.",
    [T_TRAPPER] = "Lays traps that block and damage. Retreat through your own wall.",
    [T_DESTROYER] = "Slow, huge shells with strong recoil. Every hit counts.",
    [T_GUNNER] = "Four small barrels in a tight stream. High damage up close.",
    [T_TRI_ANGLE] = "Rear guns push you forward. Fast to chase or escape.",
    [T_AUTO_3] = "Three turrets aim on their own. Easy to play, hits all around.",
    [T_SPRAYER] = "A wall of bullets in front. Melts anything that comes close.",
    [T_TRIPLET] = "Three parallel barrels. Heavy stream straight ahead.",
    [T_PENTA_SHOT] = "Five-way fan covers a wide front. Great for clearing shapes.",
    [T_SPREAD_SHOT] = "Very wide fan of shots. Controls space in front of you.",
    [T_OCTO_TANK] = "Shoots eight ways. Hard to approach from any side.",
    [T_TRIPLE_TWIN] = "Three pairs of barrels around the hull. Strong defence.",
    [T_BATTLESHIP] = "Side ports release swarming drones that hunt nearby targets.",
    [T_RANGER] = "The longest range and widest view. Snipe from far away.",
    [T_STALKER] = "A narrow, heavy sniper shot. Patient, high damage play.",
    [T_OVERLORD] = "Four drone ports. Swarm targets while staying back.",
    [T_NECROMANCER] = "Drones are square shapes. Strong, steady pressure.",
    [T_MANAGER] = "One drone port. Fewer drones, but a fast, tough hull.",
    [T_OVERTRAPPER] = "Traps plus drones. Build a wall, then send drones out.",
    [T_FACTORY] = "Makes minions that fight for you. Let them lead the attack.",
    [T_PREDATOR] = "Three stacked shots in one. The strongest sniping hit.",
    [T_STREAMLINER] = "A rapid stream of small shots straight ahead.",
    [T_TRI_TRAPPER] = "Three trap ports. Surround yourself with a defensive ring.",
    [T_GUNNER_TRAPPER] = "Twin guns in front and a trap behind. Kite and defend.",
    [T_MEGA_TRAPPER] = "Huge, tough traps that hold a lane on their own.",
    [T_AUTO_TRAPPER] = "Traps plus an auto turret that guards your blind side.",
    [T_HYBRID] = "Destroyer shell plus a drone. Big hits with backup.",
    [T_ANNIHILATOR] = "The biggest shell there is. Slow, but every hit is huge.",
    [T_SKIMMER] = "Heavy shells that spin out their own bullets.",
    [T_ROCKETEER] = "Heavy front shell and a rear port. Strong pushes.",
    [T_GLIDER] = "A fast heavy shell. Good reach for a destroyer type.",
    [T_AUTO_GUNNER] = "Gunner barrels plus an auto turret. Constant damage.",
    [T_BOOSTER] = "The fastest hull. Rear guns boost you through fights.",
    [T_FIGHTER] = "Guns front, sides and rear. Fast and well covered.",
    [T_AUTO_5] = "Five auto turrets. Hits everything around you.",
    [T_LANDMINE] = "The toughest rammer. Max health and body damage.",
    [T_AUTO_SMASHER] = "A rammer with a turret that shoots while you charge.",
    [T_SPIKE] = "Spiked hull deals the most ram damage. Ram everything.",
};

static const Build builds[BUILD_COUNT] = {
    [T_TANK] = {"Tank", "STARTER", 90, 2.28f, 0},
    [T_TWIN] = {"Twin", "TWO BARRELS TAKE TURNS", 105, 2.19f, 15},
    [T_SNIPER] = {"Sniper", "LONG RANGE", 98, 2.15f, 15},
    [T_MACHINE_GUN] = {"Machine Gun", "FAST SPRAYING FIRE", 94, 2.34f, 15},
    [T_FLANK_GUARD] = {"Flank Guard", "FRONT AND REAR", 103, 2.32f, 15},
    [T_SMASHER] = {"Smasher", "RAM, NO GUNS", 200, 2.45f, 30},
    [T_TRIPLE_SHOT] = {"Triple Shot", "THREE-WAY SHOTS", 115, 2.23f, 30},
    [T_QUAD_TANK] = {"Quad Tank", "FOUR SIDES", 122, 2.20f, 30},
    [T_TWIN_FLANK] = {"Twin Flank", "FRONT AND REAR TWINS", 129, 2.12f, 30},
    [T_ASSASSIN] = {"Assassin", "LONGER RANGE", 112, 2.17f, 30},
    [T_OVERSEER] = {"Overseer", "GUIDE DRONES WITH FIRE", 120, 2.15f, 30},
    [T_HUNTER] = {"Hunter", "LAYERED SNIPE", 118, 2.17f, 30},
    [T_TRAPPER] = {"Trapper", "LAYS TRAPS", 117, 2.05f, 30},
    [T_DESTROYER] = {"Destroyer", "HUGE SHELL, BIG KICK", 140, 1.98f, 30},
    [T_GUNNER] = {"Gunner", "FOUR SMALL BARRELS", 120, 2.19f, 30},
    [T_TRI_ANGLE] = {"Tri-Angle", "REAR GUNS PUSH YOU", 115, 2.55f, 30},
    [T_AUTO_3] = {"Auto 3", "THREE AUTO TURRETS", 125, 2.18f, 30},
    [T_SPRAYER] = {"Sprayer", "WALL OF BULLETS", 125, 2.25f, 45},
    [T_TRIPLET] = {"Triplet", "THREE PARALLEL SHOTS", 136, 2.20f, 45},
    [T_PENTA_SHOT] = {"Penta Shot", "FIVE-WAY FAN", 128, 2.20f, 45},
    [T_SPREAD_SHOT] = {"Spread Shot", "WIDE FAN", 133, 2.08f, 45},
    [T_OCTO_TANK] = {"Octo Tank", "EIGHT DIRECTIONS", 142, 2.20f, 45},
    [T_TRIPLE_TWIN] = {"Triple Twin", "THREE TWINS", 146, 2.13f, 45},
    [T_BATTLESHIP] = {"Battleship", "SIDE SWARMS", 148, 2.20f, 45},
    [T_RANGER] = {"Ranger", "LONGEST RANGE", 125, 2.10f, 45},
    [T_STALKER] = {"Stalker", "NARROW HEAVY SNIPE", 120, 2.30f, 45},
    [T_OVERLORD] = {"Overlord", "FOUR DRONE PORTS", 147, 2.20f, 45},
    [T_NECROMANCER] = {"Necromancer", "SQUARE HULL DRONES", 160, 2.05f, 45},
    [T_MANAGER] = {"Manager", "ONE DRONE PORT", 140, 2.25f, 45},
    [T_OVERTRAPPER] = {"Overtrapper", "TRAPS AND DRONES", 150, 2.10f, 45},
    [T_FACTORY] = {"Factory", "HEAVY MINIONS", 160, 1.95f, 45},
    [T_PREDATOR] = {"Predator", "TRIPLE LAYERED SNIPE", 125, 2.10f, 45},
    [T_STREAMLINER] = {"Streamliner", "RAPID STREAM", 125, 2.20f, 45},
    [T_TRI_TRAPPER] = {"Tri-Trapper", "THREE TRAP PORTS", 160, 2.00f, 45},
    [T_GUNNER_TRAPPER] = {"Gunner Trapper", "TWIN AND REAR TRAP", 145, 2.20f, 45},
    [T_MEGA_TRAPPER] = {"Mega Trapper", "HUGE TRAPS", 171, 1.91f, 45},
    [T_AUTO_TRAPPER] = {"Auto Trapper", "TRAPS AND TURRET", 156, 2.10f, 45},
    [T_HYBRID] = {"Hybrid", "SHELL AND DRONE", 160, 1.95f, 45},
    [T_ANNIHILATOR] = {"Annihilator", "BIGGEST SHELL", 170, 1.90f, 45},
    [T_SKIMMER] = {"Skimmer", "HEAVY SHELL", 160, 2.00f, 45},
    [T_ROCKETEER] = {"Rocketeer", "SHELL AND REAR PORT", 160, 2.15f, 45},
    [T_GLIDER] = {"Glider", "FAST HEAVY SHELL", 155, 2.20f, 45},
    [T_AUTO_GUNNER] = {"Auto Gunner", "GUNNER AND TURRET", 140, 2.15f, 45},
    [T_BOOSTER] = {"Booster", "FASTEST HULL", 125, 2.80f, 45},
    [T_FIGHTER] = {"Fighter", "FRONT, SIDE AND REAR", 136, 2.45f, 45},
    [T_AUTO_5] = {"Auto 5", "FIVE AUTO TURRETS", 145, 2.15f, 45},
    [T_LANDMINE] = {"Landmine", "TOUGH RAMMER", 235, 2.40f, 45},
    [T_AUTO_SMASHER] = {"Auto Smasher", "RAMMER WITH TURRET", 215, 2.40f, 45},
    [T_SPIKE] = {"Spike", "SPIKED RAMMER", 225, 2.55f, 45},
};

typedef struct { unsigned count; BuildId next[6]; } RefitPaths;
static const RefitPaths refit_paths[BUILD_COUNT] = {
    [T_TANK] = {5, {T_TWIN, T_SNIPER, T_MACHINE_GUN, T_FLANK_GUARD, T_SMASHER}},
    [T_TWIN] = {3, {T_TRIPLE_SHOT, T_QUAD_TANK, T_TWIN_FLANK}},
    [T_SNIPER] = {4, {T_ASSASSIN, T_OVERSEER, T_HUNTER, T_TRAPPER}},
    [T_MACHINE_GUN] = {3, {T_DESTROYER, T_GUNNER, T_SPRAYER}},
    [T_FLANK_GUARD] = {4, {T_TRI_ANGLE, T_QUAD_TANK, T_TWIN_FLANK, T_AUTO_3}},
    [T_SMASHER] = {3, {T_LANDMINE, T_AUTO_SMASHER, T_SPIKE}},
    [T_TRIPLE_SHOT] = {3, {T_TRIPLET, T_PENTA_SHOT, T_SPREAD_SHOT}},
    [T_QUAD_TANK] = {2, {T_OCTO_TANK, T_AUTO_5}},
    [T_TWIN_FLANK] = {2, {T_TRIPLE_TWIN, T_BATTLESHIP}},
    [T_ASSASSIN] = {2, {T_RANGER, T_STALKER}},
    [T_OVERSEER] = {6, {T_OVERLORD, T_NECROMANCER, T_MANAGER, T_OVERTRAPPER, T_BATTLESHIP, T_FACTORY}},
    [T_HUNTER] = {2, {T_PREDATOR, T_STREAMLINER}},
    [T_TRAPPER] = {5, {T_TRI_TRAPPER, T_GUNNER_TRAPPER, T_OVERTRAPPER, T_MEGA_TRAPPER, T_AUTO_TRAPPER}},
    [T_DESTROYER] = {5, {T_HYBRID, T_ANNIHILATOR, T_SKIMMER, T_ROCKETEER, T_GLIDER}},
    [T_GUNNER] = {3, {T_AUTO_GUNNER, T_GUNNER_TRAPPER, T_STREAMLINER}},
    [T_TRI_ANGLE] = {2, {T_BOOSTER, T_FIGHTER}},
    [T_AUTO_3] = {2, {T_AUTO_5, T_AUTO_GUNNER}},
};
static const unsigned target_sides[] = {4, 3, 5};
static const float target_radius[] = {10, 13, 17};
static const int target_hp[] = {18, 32, 55};
static const unsigned target_score[] = {12, 24, 46};
static const Color target_fill[] = {RGB(246, 193, 77), RGB(241, 125, 107), RGB(168, 142, 224)};
static const Color target_rim[] = {RGB(155, 109, 42), RGB(155, 65, 71), RGB(95, 80, 160)};
static const Color ink = RGB(22, 36, 47);
static const Color paper = RGB(190, 205, 204);
static const Color grid = RGB(171, 190, 191);
static const Color white = RGB(248, 248, 230);
static const Color blue = RGB(75, 222, 215);
static const Color red = RGB(236, 114, 140);
static const Color gold = RGB(255, 205, 94);
static const float pi = 3.14159265f;
static const float camera_scale = 0.90f;
#define FRICTION 0.957f

static Tank tanks[PILOTS];
static Rival rivals[PILOTS];
static Target targets[TARGETS];
static ArenaGrid target_grid;
static GridLink target_links[TARGETS];
static Shot shots[SHOTS];
/* One tick of control for a person's tank. People act on the field only through
 * commands (stat points and upgrades aside), so play is a pure function of the
 * seed and the command stream: what lockstep play over a link needs. */
typedef struct {
    Point move; /* length up to 1 */
    float aim;
    bool fire;
} TankCommand;
static TankCommand commands[PILOTS];
static uint32_t humans = 1;
static uint32_t rng;
static float view;
static unsigned frames, best, shot_cursor, selection, refit_column;
/* The player's run, summed up when the hull goes down: when it ended, tanks
 * destroyed, the best rank reached and the peak score. A run starts at the
 * player's `born` frame. */
static unsigned run_born = ~0u, run_end, run_kills, run_best_rank, run_peak;
static unsigned next_shot_sound, next_impact_sound;
static unsigned shown_refit_options;
static bool paused, refitting, allocating, menu_stick_held, autofire, autospin;
static Difficulty difficulty = DIFFICULTY_NORMAL;
static unsigned stat_selection;
#ifdef STRESS_TESTS
/* Debug stress test, toggled with Select in timing builds. */
static bool stress;
#endif
static Point camera;

static Point add(Point a, Point b) { return (Point){a.x + b.x, a.y + b.y}; }
static Point scale(Point a, float f) { return (Point){a.x * f, a.y * f}; }
static Point delta(Point a, Point b) { return (Point){a.x - b.x, a.y - b.y}; }
static float d2(Point a, Point b) { Point d = delta(a, b); return d.x * d.x + d.y * d.y; }
static Point forward(float angle) { return (Point){cosf(angle), sinf(angle)}; }

static float random_unit(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (rng >> 8) / 16777216.0f;
}

static Point random_pos(void)
{
    return (Point){34 + random_unit() * (FIELD_W - 68), 34 + random_unit() * (FIELD_H - 68)};
}

static Point bounded(Point p)
{
    return (Point){fmaxf(15, fminf(FIELD_W - 15, p.x)), fmaxf(15, fminf(FIELD_H - 15, p.y))};
}

enum { TIER_TWO_SCORE = 155, TIER_THREE_SCORE = 420, MAX_LEVEL_SCORE = 880 };

static unsigned level(const Tank *tank)
{
    unsigned score = tank->score;
    if (score < TIER_TWO_SCORE) return 1 + score * 14 / TIER_TWO_SCORE;
    if (score < TIER_THREE_SCORE)
        return 15 + (score - TIER_TWO_SCORE) * 15 / (TIER_THREE_SCORE - TIER_TWO_SCORE);
    if (score < MAX_LEVEL_SCORE)
        return 30 + (score - TIER_THREE_SCORE) * 15 / (MAX_LEVEL_SCORE - TIER_THREE_SCORE);
    return 45;
}

static unsigned available_points(const Tank *tank)
{
    unsigned rank = level(tank);
    /* One per level through 28, then one every three levels through 45. */
    unsigned earned = rank <= 28 ? rank - 1 : 27 + (rank - 27) / 3;
    for (unsigned i = 0; i < STAT_COUNT; ++i) earned -= tank->stats[i];
    return earned;
}

static bool is_smasher(unsigned b)
{
    return b == T_SMASHER || b == T_LANDMINE || b == T_AUTO_SMASHER || b == T_SPIKE;
}

/* Smashers swap bullet stats for higher body stats, as on diep.io. */
static unsigned stat_cap(unsigned build, unsigned stat)
{
    if (!is_smasher(build)) return STAT_CAP;
    if (build == T_AUTO_SMASHER) return 10;
    bool body = stat == REGEN || stat == MAX_HEALTH || stat == BODY_DAMAGE || stat == MOVE_SPEED;
    return body ? 10 : 0;
}

static bool hidden(const Tank *tank) { return tank->fade >= 90; }

static float field_of_view(unsigned b)
{
    if (b == T_RANGER) return 0.7f;
    if (b == T_ASSASSIN || b == T_STALKER) return 0.8f;
    if (b == T_HUNTER || b == T_PREDATOR || b == T_STREAMLINER) return 0.85f;
    if (b == T_TANK || b == T_TWIN || b == T_MACHINE_GUN || b == T_FLANK_GUARD) return 1.0f;
    return 0.9f;
}

static int max_hp(const Tank *tank)
{
    return builds[tank->build].hp + 8 * tank->stats[MAX_HEALTH];
}

static float progress(unsigned score)
{
    if (score < TIER_TWO_SCORE) return score / (float)TIER_TWO_SCORE;
    if (score < TIER_THREE_SCORE)
        return (score - TIER_TWO_SCORE) / (float)(TIER_THREE_SCORE - TIER_TWO_SCORE);
    if (score < MAX_LEVEL_SCORE)
        return (score - TIER_THREE_SCORE) / (float)(MAX_LEVEL_SCORE - TIER_THREE_SCORE);
    return 1;
}

static void spawn_target(Target *target, Point pos)
{
    float roll = random_unit();
    unsigned kind = roll < 0.64f ? 0 : roll < 0.89f ? 1 : 2;
    *target = (Target){.pos = pos, .angle = random_unit() * 6.28f, .hp = target_hp[kind], .kind = kind};
    grid_place(&target_grid, (unsigned)(target - targets), pos.x, pos.y);
}

static void spawn_rival(unsigned id)
{
    Point pos;
    do pos = random_pos(); while (d2(pos, tanks[0].pos) < 235 * 235 && tanks[0].hp);
    unsigned score = tanks[id].score;
    tanks[id] = (Tank){.pos = pos, .aim = random_unit() * 6.28f, .hp = builds[T_TANK].hp,
                       .build = T_TANK, .score = score, .next_lapse = frames + 100 + 11 * id,
                       .rival_target = -1, .shape_target = -1, .avoid_target = -1,
                       .next_target = frames + id % 5};
}

static void start(uint32_t seed)
{
    audio_music(MUSIC_DIEP);
    rng = seed ? seed : 1;
    rival_roster(rivals, PILOTS, rng);
    feed_reset();
    frames = shot_cursor = selection = next_shot_sound = next_impact_sound = 0;
    shown_refit_options = 0;
    paused = refitting = allocating = false;
    autofire = autospin = false;
#ifdef STRESS_TESTS
    stress = false;
#endif
    view = camera_scale;
    stat_selection = 0;
    memset(tanks, 0, sizeof(tanks));
    memset(shots, 0, sizeof(shots));
    memset(commands, 0, sizeof(commands));
    grid_reset(&target_grid, target_links, TARGETS, 0);
    camera = (Point){FIELD_W / 2, FIELD_H / 2};
    tanks[0] = (Tank){.pos = camera, .hp = builds[0].hp};
    for (unsigned i = 1; i < PILOTS; ++i) spawn_rival(i);
    for (unsigned i = 0; i < TARGETS; ++i) {
        Point pos;
        do pos = random_pos(); while (d2(pos, camera) < 38 * 38);
        spawn_target(&targets[i], pos);
    }
    targets[0] = (Target){.pos = add(camera, (Point){105, 0}), .angle = 0.18f, .hp = target_hp[0]};
    grid_place(&target_grid, 0, targets[0].pos.x, targets[0].pos.y);
}

static void open_field(uint32_t seed, Difficulty selected_difficulty)
{
    difficulty = selected_difficulty;
    start(seed);
}

static bool can_hit_tank(unsigned id, unsigned owner)
{
#ifdef STRESS_TESTS
    /* Shots pass through tanks during the stress test, so every one lives out its range. */
    if (stress) return false;
#endif
    /* People get a moment after spawning before anything can hit them. */
    return id != owner && tanks[id].hp > 0 && (!(humans & (1u << id)) || frames >= tanks[id].born + 95);
}

static bool can_target_tank(unsigned id, unsigned owner)
{
    return can_hit_tank(id, owner) && !hidden(&tanks[id]);
}

static Point nearest_rival(Point from, unsigned owner, Point fallback)
{
    float closest = 155 * 155;
    for (unsigned id = 0; id < PILOTS; ++id) {
        if (!can_target_tank(id, owner)) continue;
        float distance = d2(from, tanks[id].pos);
        if (distance < closest) {
            closest = distance;
            fallback = tanks[id].pos;
        }
    }
    return fallback;
}

static bool is_rammer(unsigned build) { return is_smasher(build); }

/* Auto turrets pick their own victim: a nearby tank first, then a shape. */
static bool turret_target(Point from, unsigned owner, Point *out)
{
    Point found = nearest_rival(from, owner, from);
    if (found.x != from.x || found.y != from.y) { *out = found; return true; }
    float closest = 155 * 155;
    bool any = false;
    GridQuery query = grid_query(&target_grid, from.x, from.y, 155, 155);
    for (int i; (i = grid_next(&query)) >= 0;) {
        float d = d2(from, targets[i].pos);
        if (targets[i].hp && d < closest) { closest = d; *out = targets[i].pos; any = true; }
    }
    return any;
}

static bool is_drone(unsigned mode) { return mode == DRONE || mode == SWARM || mode == MINION || mode == HYBRID_DRONE; }

static unsigned drone_count(unsigned owner)
{
    unsigned n = 0;
    for (unsigned i = 0; i < SHOTS; ++i)
        if (shots[i].life > 0 && shots[i].owner == owner && is_drone(shots[i].mode)) ++n;
    return n;
}

static unsigned drone_limit(unsigned b)
{
    switch (b) {
    case T_OVERSEER: case T_OVERLORD: case T_MANAGER: return 8;
    case T_FACTORY: return 6;
    case T_BATTLESHIP: return 24;
    case T_OVERTRAPPER: case T_HYBRID: return 2;
    default: return 0;
    }
}

/* Preserve active drones and the parent of any shot created mid-update. */
static void add_shot(Shot shot, const Shot *parent)
{
    shot.deferred = parent != NULL;
    unsigned start = shot_cursor, replacement = SHOTS;
    do {
        unsigned index = shot_cursor;
        Shot *slot = &shots[index];
        if (++shot_cursor == SHOTS) shot_cursor = 0;
        if (slot == parent) continue;
        if (slot->life <= 0) {
            *slot = shot;
            return;
        }
        if (replacement == SHOTS && !is_drone(slot->mode)) replacement = index;
    } while (shot_cursor != start);
    if (replacement < SHOTS) {
        shots[replacement] = shot;
        shot_cursor = (replacement + 1) % SHOTS;
    }
}

/* firing is false when only auto turrets and self-spawning drones are acting. */
static void launch_shots(Tank *tank, unsigned owner, bool firing)
{
    const Rig *rig = &rigs[tank->build];
    bool sniper = field_of_view(tank->build) < 0.9f;
    for (unsigned i = 0; i < rig->count; ++i) {
        const Port *port = &rig->ports[i];
        int period = 16 * (20 - tank->stats[RELOAD]) / 20;
        int cycle = period * port->reload / 10;
        bool spawner = is_drone(port->mode);
        bool active = firing || spawner || port->mode == TURRET;
        if (!active) { /* rest at the port's phase so volleys stay staggered */
            if (tank->wait[i] > period * port->delay / 100) --tank->wait[i];
            else tank->wait[i] = (uint16_t)(period * port->delay / 100);
            continue;
        }
        if (tank->wait[i]) { --tank->wait[i]; continue; }
        if (spawner && drone_count(owner) >= drone_limit(tank->build)) continue;
        float angle = tank->aim + port->angle * pi / 180;
        if (tank->build == T_MACHINE_GUN || (tank->build == T_SPRAYER && i == 1))
            angle += (random_unit() - 0.5f) * 0.35f;
        if (port->mode == TURRET) {
            Point target;
            if (!turret_target(tank->pos, owner, &target)) continue;
            Point seek = delta(target, tank->pos);
            angle = atan2f(seek.y, seek.x);
        }
        Point dir = forward(angle);
        Point lateral = {-dir.y, dir.x};
        Point muzzle = add(add(tank->pos, scale(lateral, port->offset)), scale(dir, port->length));
        float speed = 6.0f;
        int life = 65, radius = port->width > 6 ? port->width - 1 : 4;
        unsigned pierces = tank->stats[PENETRATION];
        if (spawner) { speed = port->mode == MINION ? 2.6f : 3.8f; life = port->mode == SWARM ? 180 : 1 << 29; radius = port->mode == MINION ? 7 : 4; pierces += 2; }
        else if (port->mode == TRAP) { speed = 7.0f; life = tank->build == T_TRI_TRAPPER ? 200 : 480; radius = port->width; pierces += 3; }
        else if (port->mode >= SKIMMER) { speed = port->mode == SKIMMER ? 3.0f : 2.2f; life = 90; radius = 8; pierces += 3; }
        else if (sniper) { speed = 8.5f; life = 85; }
        if (port->mode != TRAP && !spawner) life += life * tank->stats[BULLET_RANGE] / 10;
        speed *= 1.0f + 0.065f * tank->stats[BULLET_SPEED];
        add_shot((Shot){.pos = muzzle, .vel = scale(dir, port->mode == BOLT || port->mode == TURRET ? speed * 1.35f : speed),
                        .cruise = speed, .life = life,
                        .power = (13 + 2 * tank->stats[BULLET_DAMAGE]) * port->damage / 100 + 1,
                        .owner = owner, .mode = (unsigned)port->mode, .pierces = pierces,
                        .radius = radius}, NULL);
        if (!owner && frames >= next_shot_sound) {
            audio_play(spawner ? SFX_EJECT : SFX_SHOT);
            next_shot_sound = frames + 5;
        }
        /* recoil: heavy guns kick, rear guns boost */
        if (!spawner) tank->vel = delta(tank->vel, scale(dir, port->width * 0.0012f * port->recoil));
        tank->wait[i] = (uint16_t)(cycle > 1 ? cycle - 1 : 0);
        if (port->damage > 0 && firing) tank->fade = 0;
    }
}

static void drive(Tank *tank, Point wish)
{
    float speed = builds[tank->build].speed * (1.0f + 0.055f * tank->stats[MOVE_SPEED]);
    speed *= 1.0f - 0.002f * level(tank); /* higher levels are a little slower */
    tank->vel = add(scale(tank->vel, FRICTION), scale(wish, (1 - FRICTION) * speed));
    tank->pos = bounded(add(tank->pos, tank->vel));
    unsigned b = tank->build;
    if (b == T_STALKER || b == T_MANAGER || b == T_LANDMINE) {
        if (d2(wish, (Point){0, 0}) < 0.02f) { if (tank->fade < 100) ++tank->fade; }
        else tank->fade = tank->fade > 8 ? tank->fade - 8 : 0;
    } else tank->fade = 0;
    if (tank->body_cooldown) --tank->body_cooldown;
    if (tank->hit_delay) --tank->hit_delay;
    else if (tank->hp < max_hp(tank) && frames % (12 - tank->stats[REGEN]) == 0) ++tank->hp;
}

/* Bots level up like players: take upgrades and spend stat points. */
static void necro_seed(unsigned owner)
{
    if (tanks[owner].build != T_NECROMANCER || !tanks[owner].hp || frames % 120 || drone_count(owner) >= 4) return;
    add_shot((Shot){.pos = tanks[owner].pos, .life = 1 << 29, .power = 10, .owner = owner,
                    .mode = DRONE, .pierces = 2, .radius = 5}, NULL);
}

static void rival_grow(unsigned id)
{
    Tank *tank = &tanks[id];
    RivalStyle style = rivals[id].style;
    const RivalProfile *profile = rival_profile(&rivals[id]);
    const RefitPaths *paths = &refit_paths[tank->build];
    BuildId open[6];
    unsigned count = 0, rank = level(tank);
    for (unsigned i = 0; i < paths->count; ++i)
        if (rank >= builds[paths->next[i]].unlock) open[count++] = paths->next[i];
    int old_max = max_hp(tank);
    if (count) {
        unsigned choice = (unsigned)(random_unit() * count);
        for (unsigned i = 0; i < count; ++i) {
            unsigned build = open[i];
            if ((style == RIVAL_RAMMER && is_smasher(build)) ||
                (style == RIVAL_SNIPER && (build == T_SNIPER || field_of_view(build) <= 0.85f)) ||
                (style == RIVAL_BRAWLER && (build == T_MACHINE_GUN || build == T_SPRAYER)))
                choice = i;
        }
        if (style != RIVAL_RAMMER || tank->build != T_TANK || rank >= builds[T_SMASHER].unlock)
            tank->build = open[choice];
    }
    if (available_points(tank)) {
        static const Stat order[] = {BULLET_DAMAGE, RELOAD, PENETRATION, MAX_HEALTH,
                                     BULLET_SPEED, MOVE_SPEED, REGEN};
        static const Stat ram_order[] = {BODY_DAMAGE, MAX_HEALTH, MOVE_SPEED, REGEN};
        const Stat *list = is_rammer(tank->build) ? ram_order : order;
        unsigned n = is_rammer(tank->build) ? 4 : 7, best_stat = STAT_COUNT;
        float best_score = -100;
        for (unsigned i = 0; i < n; ++i) {
            Stat stat = list[i];
            if (tank->stats[stat] >= stat_cap(tank->build, stat)) continue;
            float score = -(float)tank->stats[stat];
            if (stat == MOVE_SPEED || stat == MAX_HEALTH) score += 3 * profile->caution;
            if (stat == BULLET_DAMAGE || stat == RELOAD) score += 3 * profile->attack;
            if (stat == BULLET_SPEED && style == RIVAL_SNIPER) score += 5;
            if (stat == BODY_DAMAGE) score += 4;
            if (score > best_score) { best_stat = stat; best_score = score; }
        }
        if (best_stat != STAT_COUNT) ++tank->stats[best_stat];
    }
    tank->hp += max_hp(tank) - old_max;
    if (tank->hp < 1) tank->hp = 1;
}

static void rival_pick_target(unsigned id, const RivalProfile *profile)
{
    Tank *tank = &tanks[id];
    float nearest = 1000000;
    tank->shape_target = tank->rival_target = tank->avoid_target = -1;
    /* Pentagons and triangles are worth a longer trip than squares, and a
     * damaged shape is nearly done. */
    static const float worth[] = {1.0f, 0.62f, 0.38f};
    GridQuery query = grid_query(&target_grid, tank->pos.x, tank->pos.y, 250, 250);
    for (int i; (i = grid_next(&query)) >= 0;) {
        if (!targets[i].hp) continue;
        const Target *shape = &targets[i];
        float d = d2(tank->pos, shape->pos) * worth[shape->kind] *
                  (0.55f + 0.45f * shape->hp / target_hp[shape->kind]);
        if (d < nearest) { nearest = d; tank->shape_target = i; }
    }
    if (nearest >= 250 * 250) {
        for (unsigned i = 0; i < TARGETS; ++i) {
            if (!targets[i].hp) continue;
            float d = d2(tank->pos, targets[i].pos);
            if (d < nearest) { nearest = d; tank->shape_target = (int)i; }
        }
    }
    bool hard = difficulty == DIFFICULTY_HARD;
    bool easy = difficulty == DIFFICULTY_EASY;
    float range = (hard ? 440 : easy ? 310 : 380) * profile->attack;
    float rival_weight = (1.25f - profile->attack) * (hard ? 0.75f : easy ? 1.5f : 1.0f);
    float avoid_range = 170 * profile->caution;
    float closest_threat = avoid_range * avoid_range;
    unsigned rank = level(tank);
    for (unsigned i = 0; i < PILOTS; ++i) {
        if (!can_target_tank(i, id)) continue;
        const Tank *other = &tanks[i];
        float d = d2(tank->pos, other->pos);
        /* Much stronger tanks are trouble for all but the boldest. */
        bool outclassed = level(other) > rank + 14 && profile->attack < 0.8f;
        if (d < closest_threat && (profile->caution >= 0.60f || outclassed)) {
            closest_threat = d;
            tank->avoid_target = (int)i;
        }
        if (outclassed) continue;
        /* Press the attack on a damaged tank, as a player would. */
        float weak = 0.5f + 0.5f * (float)other->hp / max_hp(other);
        if (d < range * range && d * rival_weight * weak < nearest) {
            nearest = d * rival_weight * weak;
            tank->rival_target = (int)i;
        }
    }
}

static Point rival_dodge(unsigned id)
{
    const Tank *tank = &tanks[id];
    float earliest = 13;
    Point dodge = {0, 0};
    for (unsigned i = 0; i < SHOTS; ++i) {
        const Shot *shot = &shots[i];
        if (shot->life <= 0 || shot->owner == id) continue;
        Point offset = delta(tank->pos, shot->pos);
        if (d2(offset, (Point){0, 0}) > 135 * 135) continue;
        Point relative = delta(shot->vel, tank->vel);
        float speed = d2(relative, (Point){0, 0});
        if (speed < 1) continue;
        float time = (offset.x * relative.x + offset.y * relative.y) / speed;
        if (time <= 0 || time >= earliest) continue;
        Point miss = delta(offset, scale(relative, time));
        if (d2(miss, (Point){0, 0}) > 24 * 24) continue;
        Point side = {-relative.y, relative.x};
        float sign = miss.x * side.x + miss.y * side.y < 0 ? -1.0f : 1.0f;
        dodge = scale(side, sign / sqrtf(speed));
        earliest = time;
    }
    return dodge;
}

static bool rival_step(unsigned id)
{
    Tank *tank = &tanks[id];
    if (!tank->hp) {
        if (++tank->recovery >= 170) spawn_rival(id);
        return false;
    }
    bool hard = difficulty == DIFFICULTY_HARD, easy = difficulty == DIFFICULTY_EASY;
    RivalStyle style = rivals[id].style;
    const RivalProfile *profile = rival_profile(&rivals[id]);
    if (frames >= tank->next_target) {
        rival_grow(id);
        rival_pick_target(id, profile);
        tank->dodge = profile->caution >= 0.78f && !easy ? rival_dodge(id) : (Point){0, 0};
        tank->next_target = frames + 5;
    }
    const Tank *rival = tank->rival_target >= 0 && can_target_tank((unsigned)tank->rival_target, id)
                      ? &tanks[tank->rival_target] : NULL;
    bool has_shape = tank->shape_target >= 0 && targets[tank->shape_target].hp;
    Point goal = rival ? rival->pos : has_shape ? targets[tank->shape_target].pos : tank->pos;
    Point offset = delta(goal, tank->pos);
    float dist = sqrtf(d2(goal, tank->pos));
    Point wish = {0, 0};
    if (dist > 0.1f) {
        Point shot_direction = offset;
        if (frames >= tank->maneuver_until) {
            float sidestep = (hard ? 0.80f : easy ? 0.51f : 0.66f) * (0.55f + profile->caution);
            tank->strafe = (random_unit() * 2 - 1) * sidestep;
            tank->aim_error = (random_unit() - 0.5f) * (hard ? 0.16f : easy ? 0.52f : 0.32f) *
                              (1.5f - profile->focus);
            tank->maneuver_until = frames + 42 + (unsigned)(random_unit() * 58);
        }
        if (frames >= tank->next_lapse) {
            unsigned wait = (unsigned)((hard ? 310 : easy ? 100 : 180) * (0.45f + profile->focus));
            tank->next_lapse = frames + wait + (unsigned)(random_unit() * wait);
            tank->lapse_until = frames + (hard ? 10 : easy ? 27 : 18);
        }
        if (rival && profile->focus >= 0.55f && !easy && frames >= tank->lapse_until) {
            float speed = (field_of_view(tank->build) < 0.9f ? 8.5f : 6.0f) *
                          1.35f * (1.0f + 0.065f * tank->stats[BULLET_SPEED]);
            shot_direction = add(offset, scale(rival->vel, fminf(dist / speed, 24)));
        }
        tank->aim = atan2f(shot_direction.y, shot_direction.x) + tank->aim_error;
        Point direction = scale(offset, 1 / dist);
        float spacing = rival ? 95.0f * profile->spacing / field_of_view(tank->build) : 77.0f;
        float approach = dist > spacing + 16 ? 0.9f : dist < spacing - 16 ? -0.65f : 0;
        float side = rival ? tank->strafe : tank->strafe * 0.25f;
        if (is_rammer(tank->build) || (rival && style == RIVAL_RAMMER)) { approach = 1; side *= 0.3f; }
        /* Badly hurt tanks back off while still shooting. */
        else if (rival && tank->hp < max_hp(tank) * (0.20f + 0.42f * profile->caution)) approach = -1;
        wish = add(scale(direction, approach), scale((Point){-direction.y, direction.x}, side));
    }
    if (frames >= tank->lapse_until) {
        if (tank->avoid_target >= 0 && can_target_tank((unsigned)tank->avoid_target, id) &&
            (profile->attack <= 0.32f || tank->hp < max_hp(tank) * 0.35f ||
             (level(&tanks[tank->avoid_target]) > level(tank) + 14 && profile->attack < 0.8f))) {
            Point away = delta(tank->pos, tanks[tank->avoid_target].pos);
            float length_sq = d2(away, (Point){0, 0});
            if (length_sq > 1) wish = scale(away, 1 / sqrtf(length_sq));
        }
        if (tank->dodge.x || tank->dodge.y)
            wish = add(scale(wish, 0.76f), scale(tank->dodge, 0.72f));
    }
    float drive_sq = d2(wish, (Point){0, 0});
    if (drive_sq > 1) wish = scale(wish, 1 / sqrtf(drive_sq));
    /* Turn away from an edge before recoil or a retreat pins the tank there. */
    Point ahead = add(tank->pos, scale(add(tank->vel, wish), 28));
    Point safe = {fmaxf(26, fminf(FIELD_W - 26, ahead.x)),
                  fmaxf(26, fminf(FIELD_H - 26, ahead.y))};
    wish = add(wish, scale(delta(safe, ahead), 1.0f / 28));
    drive(tank, wish);
    bool in_range = dist < (hard ? 255 : easy ? 170 : 220) / field_of_view(tank->build);
    return (rival || has_shape) && in_range && frames >= tank->lapse_until;
}

static bool already_hit(const Shot *shot, unsigned id)
{
    return shot->hit[id / 32] & (1u << (id % 32));
}

static bool hurt_tank(unsigned id, int power)
{
    Tank *hit = &tanks[id];
    hit->hp -= power;
    hit->hit_delay = 125 - 7 * hit->stats[REGEN];
    hit->fade = 0;
    if (hit->hp <= 0) {
        hit->hp = 0;
        if (!id) {
            audio_play(SFX_LOSS);
            celebrate_lose("You lose!", NULL, 40);
            run_end = frames;
        }
        return true;
    }
    if (!id && frames >= next_impact_sound) {
        audio_play(SFX_HIT);
        next_impact_sound = frames + 6;
    }
    return false;
}

/* A tank went down: count it for the run, and say so in the kill feed when
 * the player did it or a high scorer fell. */
static void tank_feed(unsigned by, unsigned id)
{
    if (!id) return;
    if (!by) {
        ++run_kills;
        achievement_unlock(ACH_DIEP_FIRST);
        if (run_kills >= 5) achievement_unlock(ACH_DIEP_FIVE);
        feed_push(RGB(255, 214, 110), "You destroyed %s", rivals[id].name);
    } else if (tanks[id].score >= 4000) {
        feed_push(UI_MUTED, "%s destroyed %s", rivals[by].name, rivals[id].name);
    }
}

static void damage_tank(unsigned id, unsigned owner, int power)
{
    if (hurt_tank(id, power)) {
        tanks[owner].score += 64 + tanks[id].score / 12;
        tank_feed(owner, id);
        if (!owner) audio_play(SFX_POP);
    }
}

static void damage_target(unsigned id, unsigned owner, int power)
{
    Target *target = &targets[id];
    target->hp -= power;
    if (target->hp <= 0) {
        target->hp = 0;
        target->delay = 165 + (int)(random_unit() * 150);
        tanks[owner].score += target_score[target->kind];
        if (!owner && frames >= next_impact_sound) {
            audio_play(SFX_BREAK);
            next_impact_sound = frames + 6;
        }
    }
}

/* Return the first intersection along this frame's movement, or 2 on a miss. */
static float impact_time(Point start, Point travel, float travel_sq, Point center, float radius)
{
    Point offset = delta(center, start);
    float gap = offset.x * offset.x + offset.y * offset.y - radius * radius;
    if (gap <= 0) return 0;
    float toward = offset.x * travel.x + offset.y * travel.y;
    if (travel_sq == 0 || toward <= 0) return 2;
    float discriminant = toward * toward - travel_sq * gap;
    if (discriminant < 0) return 2;
    /* This form keeps the entry time accurate when the shot starts near the edge. */
    float t = gap / (toward + sqrtf(discriminant));
    return t <= 1 ? t : 2;
}

typedef struct { Point start, travel; unsigned slot; } TrapPath;
enum { TRAP_IMPACT = PILOTS + TARGETS, NO_IMPACT };

static unsigned first_impact(const Shot *shot, const TrapPath *traps, unsigned trap_count)
{
    unsigned first = NO_IMPACT;
    float earliest = 2;
    Point travel = shot->vel;
    float travel_sq = travel.x * travel.x + travel.y * travel.y;
    for (unsigned id = 0; id < PILOTS; ++id) {
        if (!can_hit_tank(id, shot->owner) || already_hit(shot, id)) continue;
        float t = impact_time(shot->pos, travel, travel_sq, tanks[id].pos, 11 + shot->radius);
        if (t < earliest) {
            earliest = t;
            first = id;
        }
    }
    Point midpoint = add(shot->pos, scale(travel, 0.5f));
    GridQuery query = grid_query(&target_grid, midpoint.x, midpoint.y,
                                 28 + fabsf(travel.x) * 0.5f, 28 + fabsf(travel.y) * 0.5f);
    for (int i; (i = grid_next(&query)) >= 0;) {
        const Target *target = &targets[i];
        unsigned id = PILOTS + (unsigned)i;
        if (!target->hp || already_hit(shot, id)) continue;
        float t = impact_time(shot->pos, travel, travel_sq, target->pos, target_radius[target->kind] + shot->radius - 2);
        if (t < earliest || (t == earliest && t <= 1 && id < first)) {
            earliest = t;
            first = id;
        }
    }
    if (shot->mode != TRAP && !is_drone(shot->mode)) {
        for (unsigned i = 0; i < trap_count; ++i) {
            const TrapPath *path = &traps[i];
            const Shot *trap = &shots[path->slot];
            if (trap->mode != TRAP || trap->owner == shot->owner) continue;
            float r = trap->radius + shot->radius;
            Point relative = delta(travel, path->travel);
            Point offset = delta(path->start, shot->pos);
            if (fabsf(offset.x) > r + fabsf(relative.x) ||
                fabsf(offset.y) > r + fabsf(relative.y)) continue;
            float t = impact_time(shot->pos, relative, d2(relative, (Point){0, 0}), path->start, r);
            if (t <= 1 && t <= earliest) return TRAP_IMPACT;
        }
    }
    return first;
}

static void move_shots(void)
{
    /* List traps once so each bullet checks only those, not the whole pool. */
    static TrapPath traps[SHOTS];
    unsigned trap_count = 0;
    for (unsigned i = 0; i < SHOTS; ++i) {
        Shot *shot = &shots[i];
        shot->deferred = false;
        if (shot->life > 0 && shot->mode == TRAP)
            traps[trap_count++] = (TrapPath){shot->pos, scale(shot->vel, 0.9f), i};
    }
    for (unsigned i = 0; i < SHOTS; ++i) {
        Shot *shot = &shots[i];
        if (shot->life <= 0 || shot->deferred) continue;
        if (is_drone(shot->mode)) {
            const Tank *boss = &tanks[shot->owner];
            if (!boss->hp) { shot->life = 0; continue; }
            if (++shot->age % 30 == 0) memset(shot->hit, 0, sizeof(shot->hit));
            if ((frames + i) % 4 == 0) {
                Point goal = shot->pos;
                bool steered = (humans & (1u << shot->owner)) && commands[shot->owner].fire &&
                               shot->mode != HYBRID_DRONE && shot->age > 8;
                if (steered) goal = add(boss->pos, scale(forward(boss->aim), 160));
                else if (!turret_target(shot->pos, shot->owner, &goal))
                    goal = add(boss->pos, scale(forward((frames + i * 40) * 0.02f), 55));
                float far = sqrtf(d2(goal, shot->pos));
                if (far > 1) {
                    float speed = (shot->mode == MINION ? 2.6f : 3.8f) * (1.0f + 0.065f * boss->stats[BULLET_SPEED]);
                    shot->vel = add(scale(shot->vel, 0.6f), scale(delta(goal, shot->pos), speed * 0.4f / far));
                }
            }
            /* Factory minions carry their own small gun. */
            if (shot->mode == MINION && shot->age % 40 == 0) {
                Point aim;
                if (turret_target(shot->pos, shot->owner, &aim) && d2(aim, shot->pos) > 1) {
                    Point to = delta(aim, shot->pos);
                    add_shot((Shot){.pos = shot->pos, .vel = scale(to, 5.0f / sqrtf(d2(aim, shot->pos))),
                                    .life = 45, .power = shot->power / 2 + 1, .owner = shot->owner, .radius = 3}, shot);
                }
            }
        } else if (shot->mode == TRAP) {
            shot->vel = scale(shot->vel, 0.9f);
        } else {
            if ((shot->mode == BOLT || shot->mode == TURRET) && shot->cruise > 0) {
                float now = sqrtf(shot->vel.x * shot->vel.x + shot->vel.y * shot->vel.y);
                if (now > shot->cruise) shot->vel = scale(shot->vel, 0.985f);
            }
            /* Missiles fire as they fly: Skimmer spins, Rocketeer thrusts. */
            if (shot->mode >= SKIMMER && ++shot->age % 5 == 0) {
                float heading = atan2f(shot->vel.y, shot->vel.x);
                float a = shot->mode == SKIMMER ? shot->age * 0.17f : shot->mode == ROCKET ? heading + pi : heading + pi * 0.75f;
                for (int side = 0; side < (shot->mode == ROCKET ? 1 : 2); ++side) {
                    float angle = shot->mode == GLIDER && side ? heading - pi * 0.75f : a + side * pi;
                    add_shot((Shot){.pos = shot->pos, .vel = scale(forward(angle), 5.0f), .life = 22,
                                    .power = shot->power / 4 + 1, .owner = shot->owner, .radius = 3}, shot);
                }
                if (shot->mode != SKIMMER) shot->vel = scale(shot->vel, 1.06f);
            }
        }
        for (unsigned id; (id = first_impact(shot, traps, trap_count)) != NO_IMPACT;) {
            if (id == TRAP_IMPACT) {
                shot->life = 0;
                break;
            }
            shot->hit[id / 32] |= 1u << (id % 32);
            float push = 0.025f * shot->radius * (shot->mode == TRAP ? 0.3f : 1.0f);
            if (id < PILOTS) tanks[id].vel = add(tanks[id].vel, scale(shot->vel, push * 0.4f));
            else targets[id - PILOTS].vel = add(targets[id - PILOTS].vel, scale(shot->vel, push));
            if (id < PILOTS) damage_tank(id, shot->owner, shot->power);
            else {
                Target *target = &targets[id - PILOTS];
                /* Necromancer drones turn squares into more drones. */
                if (shot->mode == DRONE && tanks[shot->owner].build == T_NECROMANCER && target->kind == 0
                    && drone_count(shot->owner) < 20 + 2u * tanks[shot->owner].stats[RELOAD]) {
                    Point at = target->pos;
                    damage_target(id - PILOTS, shot->owner, 1000);
                    add_shot((Shot){.pos = at, .life = 1 << 29, .power = shot->power, .owner = shot->owner,
                                    .mode = DRONE, .pierces = 2, .radius = 5}, shot);
                    continue;
                }
                damage_target(id - PILOTS, shot->owner, shot->power);
            }
            if (!shot->pierces) {
                shot->life = 0;
                break;
            }
            --shot->pierces;
            if (!is_drone(shot->mode) && shot->power > 2) shot->power -= (shot->power + 3) / 4;
        }
        if (!shot->life) continue;
        shot->pos = add(shot->pos, shot->vel);
        --shot->life;
        if (is_drone(shot->mode)) shot->pos = bounded(shot->pos);
        else if (shot->pos.x < 0 || shot->pos.x > FIELD_W || shot->pos.y < 0 || shot->pos.y > FIELD_H) {
            shot->life = 0;
        }
    }
}

static int ram_damage(const Tank *tank)
{
    return (is_rammer(tank->build) ? 18 : 6) + (tank->build == T_SPIKE ? 8 : 0)
           + 4 * tank->stats[BODY_DAMAGE];
}

static void ram_shapes(unsigned owner)
{
    Tank *tank = &tanks[owner];
    if (tank->hp <= 0) return;
    bool rammer = is_rammer(tank->build);
    int damage = ram_damage(tank);
    bool ready = !tank->body_cooldown, struck = false;
    GridQuery query = grid_query(&target_grid, tank->pos.x, tank->pos.y, 34, 34);
    for (int i; (i = grid_next(&query)) >= 0;) {
        Target *target = &targets[i];
        float reach = 13 + target_radius[target->kind];
        Point apart = delta(tank->pos, target->pos);
        float dist = apart.x * apart.x + apart.y * apart.y;
        if (!target->hp || dist >= reach * reach || dist < 0.01f) continue;
        Point away = scale(apart, 1 / sqrtf(dist));
        tank->vel = add(tank->vel, scale(away, 0.35f));
        target->vel = delta(target->vel, scale(away, 0.45f));
        if (ready) {
            int taken = 4 + 3 * (int)target->kind;
            damage_target((unsigned)i, owner, damage);
            struck = true;
            if (hurt_tank(owner, rammer ? taken / 2 : taken)) break;
        }
    }
    if (struck) tank->body_cooldown = 10;
}

static void ram_tanks(void)
{
    int pending[PILOTS] = {0}, strongest[PILOTS] = {0};
    unsigned attacker[PILOTS] = {0};
    bool struck[PILOTS] = {false};
    unsigned award[PILOTS] = {0};
    for (unsigned a = 0; a < PILOTS; ++a) {
        if (!tanks[a].hp) continue;
        for (unsigned b = a + 1; b < PILOTS; ++b) {
            if (!tanks[b].hp) continue;
            Point apart = delta(tanks[a].pos, tanks[b].pos);
            float dist = d2(apart, (Point){0, 0});
            if (dist >= 26 * 26) continue;
            Point push = dist < .01f ? (Point){.6f, 0} : scale(apart, .6f / sqrtf(dist));
            tanks[a].vel = add(tanks[a].vel, push);
            tanks[b].vel = delta(tanks[b].vel, push);
            /* Collect both sides before applying any damage. */
            unsigned from = a, to = b;
            for (unsigned side = 0; side < 2; ++side) {
                if (!tanks[from].body_cooldown && can_hit_tank(to, from)) {
                    int damage = ram_damage(&tanks[from]);
                    pending[to] += damage;
                    struck[from] = true;
                    if (damage > strongest[to]) {
                        strongest[to] = damage;
                        attacker[to] = from;
                    }
                }
                from = b;
                to = a;
            }
        }
    }
    for (unsigned id = 0; id < PILOTS; ++id) {
        if (struck[id]) tanks[id].body_cooldown = 10;
        if (pending[id] && hurt_tank(id, pending[id])) {
            award[attacker[id]] += 64 + tanks[id].score / 12;
            tank_feed(attacker[id], id);
        }
    }
    for (unsigned id = 0; id < PILOTS; ++id) tanks[id].score += award[id];
}

static BuildId option_build(unsigned choice)
{
    const Tank *tank = &tanks[0];
    const RefitPaths *paths = &refit_paths[tank->build];
    unsigned rank = level(tank);
    for (unsigned i = 0; i < paths->count; ++i) {
        BuildId next = paths->next[i];
        if (rank < builds[next].unlock) continue;
        if (choice == 0) return next;
        --choice;
    }
    return BUILD_COUNT;
}

static unsigned option_count(void)
{
    const Tank *tank = &tanks[0];
    const RefitPaths *paths = &refit_paths[tank->build];
    unsigned count = 0, rank = level(tank);
    for (unsigned i = 0; i < paths->count; ++i)
        if (rank >= builds[paths->next[i]].unlock) ++count;
    return count;
}

static unsigned menu_direction(Input input)
{
    unsigned pressed = input.pressed;
    float x = fabsf(input.analog_x), y = fabsf(input.analog_y);
    float deflection = fmaxf(x, y);
    if (deflection < 0.32f) menu_stick_held = false;
    if (deflection >= 0.60f && !menu_stick_held) {
        menu_stick_held = true;
        if (!(pressed & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT))) {
            pressed |= x > y ? (input.analog_x < 0 ? PSP_CTRL_LEFT : PSP_CTRL_RIGHT)
                             : (input.analog_y < 0 ? PSP_CTRL_UP : PSP_CTRL_DOWN);
        }
    }
    return pressed;
}

static void navigate_refit(Input input)
{
    unsigned pressed = menu_direction(input);
    unsigned count = option_count();
    if (!count) { selection = 0; return; }
    if (selection > count) selection = count;
    if (pressed & PSP_CTRL_UP) {
        if (selection >= 2 || selection == count) {
            unsigned row = selection == count ? (count - 1) / 2 : selection / 2 - 1;
            unsigned first = row * 2;
            selection = first + refit_column < count ? first + refit_column : first;
        }
    } else if ((pressed & PSP_CTRL_DOWN) && selection < count) {
        unsigned first = (selection / 2 + 1) * 2;
        selection = first >= count ? count :
                    first + refit_column < count ? first + refit_column : first;
    } else if ((pressed & PSP_CTRL_LEFT) && selection < count && selection % 2 == 1) {
        --selection;
        refit_column = 0;
    } else if ((pressed & PSP_CTRL_RIGHT) && selection + 1 < count && selection % 2 == 0) {
        ++selection;
        refit_column = 1;
    }
}

static void allocate_stat(Tank *tank)
{
    if (tank->stats[stat_selection] >= stat_cap(tank->build, stat_selection) || !available_points(tank)) {
        audio_play(SFX_DENIED);
        return;
    }
    int old_max = max_hp(tank);
    ++tank->stats[stat_selection];
    tank->hp += max_hp(tank) - old_max;
    audio_play(SFX_STAT_APPLIED);
}

static void open_refit(Input input, unsigned count)
{
    shown_refit_options = count;
    selection = refit_column = 0;
    menu_stick_held = fmaxf(fabsf(input.analog_x), fabsf(input.analog_y)) >= 0.32f;
    refitting = true;
    audio_play(SFX_PANEL);
}

/* Put the local player back in the field as a basic tank with half their score,
 * as diep.io does, well away from other tanks. */
static void respawn_player(void)
{
    Tank *player = &tanks[0];
    Point pos = random_pos();
    for (int attempt = 0; attempt < 30; ++attempt) {
        bool clear = true;
        for (unsigned i = 1; i < PILOTS && clear; ++i)
            clear = !tanks[i].hp || d2(pos, tanks[i].pos) >= 420 * 420;
        if (clear) break;
        pos = random_pos();
    }
    for (unsigned i = 0; i < SHOTS; ++i)
        if (shots[i].owner == 0) shots[i].life = 0;
    *player = (Tank){.pos = pos, .hp = builds[T_TANK].hp, .build = T_TANK,
                     .score = player->score / 2, .born = frames,
                     .rival_target = -1, .shape_target = -1, .avoid_target = -1};
    player->hp = max_hp(player);
    commands[0] = (TankCommand){.aim = 0};
    camera = pos;
    shown_refit_options = 0;
    audio_play(SFX_CONFIRM);
}

/* One tick of the field from the tanks' commands. */
#ifdef STRESS_TESTS
/* Every bot at max level in a heavy-firing class, ringed around the player on
 * screen and firing nonstop: the most tanks, shots and drones the field can hold. */
static void stress_field(void)
{
    static const BuildId heavy[] = {
        T_OCTO_TANK, T_SPREAD_SHOT, T_OVERLORD, T_TRIPLE_TWIN, T_PENTA_SHOT, T_BATTLESHIP,
        T_GUNNER, T_FACTORY, T_AUTO_5, T_SPRAYER, T_TRIPLET, T_MANAGER, T_AUTO_GUNNER,
        T_OVERTRAPPER, T_STREAMLINER
    };
    Point center = bounded(tanks[0].pos);
    center.x = fmaxf(260, fminf(FIELD_W - 260, center.x));
    center.y = fmaxf(140, fminf(FIELD_H - 140, center.y));
    for (unsigned i = 1; i < PILOTS; ++i) {
        Tank *tank = &tanks[i];
        float angle = i * 2 * pi / (PILOTS - 1) + frames * 0.004f;
        tank->build = heavy[(i - 1) % (sizeof(heavy) / sizeof(heavy[0]))];
        tank->score = MAX_LEVEL_SCORE;
        tank->stats[RELOAD] = STAT_CAP;
        tank->hp = max_hp(tank);
        tank->fade = 0;
        tank->pos = (Point){center.x + cosf(angle) * 230, center.y + sinf(angle) * 110};
        tank->vel = (Point){0, 0};
    }
}

const char *tank_perf_phase(void)
{
    if (paused || allocating || refitting || !tanks[0].hp) return NULL;
    return stress ? "stress" : "play";
}
#endif

static void simulate(void)
{
    PERF_SPLIT(4);
    ++frames;
#ifdef STRESS_TESTS
    if (stress) stress_field();
#endif
    bool firing[PILOTS] = {false};
    for (unsigned i = 0; i < PILOTS; ++i) {
        if (!(humans & (1u << i))) {
            firing[i] = rival_step(i);
#ifdef STRESS_TESTS
            if (stress) firing[i] = true;
#endif
        } else if (tanks[i].hp) {
            tanks[i].aim = commands[i].aim;
            drive(&tanks[i], commands[i].move);
            firing[i] = commands[i].fire;
        }
    }
    PERF_SPLIT(5);
    for (unsigned i = 0; i < PILOTS; ++i) ram_shapes(i);
    ram_tanks();
    for (unsigned i = 0; i < PILOTS; ++i) {
        if (!tanks[i].hp) continue;
        launch_shots(&tanks[i], i, firing[i]);
        necro_seed(i);
    }
    for (unsigned i = 0; i < TARGETS; ++i) {
        Target *target = &targets[i];
        if (target->hp) {
            target->angle += 0.005f + target->kind * 0.0015f;
            if (fabsf(target->vel.x) + fabsf(target->vel.y) > 0.02f) {
                target->pos = bounded(add(target->pos, target->vel));
                target->vel = scale(target->vel, FRICTION);
                grid_place(&target_grid, i, target->pos.x, target->pos.y);
            }
        }
        else if (target->delay && --target->delay == 0) spawn_target(target, random_pos());
    }
    PERF_SPLIT(6);
    move_shots();
    PERF_SPLIT(7);
}

static void step(Input input)
{
    Tank *player = &tanks[0];
    if (allocating) {
        if (input.pressed & (PSP_CTRL_TRIANGLE | PSP_CTRL_START)) {
            allocating = false;
            return;
        }
        unsigned pressed = menu_direction(input);
        if (pressed & (PSP_CTRL_UP | PSP_CTRL_DOWN)) audio_play(SFX_MENU);
        if (pressed & PSP_CTRL_UP) stat_selection = (stat_selection + STAT_COUNT - 1) % STAT_COUNT;
        else if (pressed & PSP_CTRL_DOWN) stat_selection = (stat_selection + 1) % STAT_COUNT;
        if (input.pressed & PSP_CTRL_CROSS) allocate_stat(player);
        return;
    }
    if (refitting) {
        navigate_refit(input);
        if (input.pressed & PSP_CTRL_SQUARE) refitting = false;
        else if (input.pressed & PSP_CTRL_CROSS) {
            if (selection < option_count()) {
                int old_max = max_hp(player);
                player->build = option_build(selection);
                memset(player->wait, 0, sizeof(player->wait));
                for (unsigned i = 0; i < STAT_COUNT; ++i) /* refund points over a new cap */
                    if (player->stats[i] > stat_cap(player->build, i)) player->stats[i] = (uint8_t)stat_cap(player->build, i);
                for (unsigned i = 0; i < SHOTS; ++i)
                    if (shots[i].owner == 0 && is_drone(shots[i].mode)) shots[i].life = 0;
                player->hp = (int)fmaxf(1, player->hp + max_hp(player) - old_max);
                shown_refit_options = 0;
                audio_play(SFX_UPGRADE);
            }
            refitting = false;
        }
        return;
    }
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        return;
    }
    if (!player->hp && !paused) {
        /* The field plays on behind the menu: respawn into it, or start over. */
        if (input.pressed & PSP_CTRL_SQUARE) {
            start(rng);
            return;
        }
        if (input.pressed & PSP_CTRL_CROSS) respawn_player();
        else {
            simulate();
            return;
        }
    }
    if (input.pressed & PSP_CTRL_TRIANGLE) {
        menu_stick_held = fmaxf(fabsf(input.analog_x), fabsf(input.analog_y)) >= 0.32f;
        audio_play(SFX_PANEL);
        allocating = true;
        return;
    }
    if (paused) return;
    unsigned previous_level = level(player);
    unsigned count = option_count();
    if (count > shown_refit_options || (count && (input.pressed & PSP_CTRL_SQUARE))) {
        open_refit(input, count);
        return;
    }
    PERF_PLAY_STEP();
#ifdef STRESS_TESTS
    if (input.pressed & PSP_CTRL_SELECT) {
        stress = !stress;
        /* Afterwards the bots go back to normal: respawned as fresh tanks. */
        if (!stress) {
            /* The stress test's shots passed through tanks; left flying they would
             * shred the player the moment it ends. Clear them and shield the player. */
            memset(shots, 0, sizeof(shots));
            tanks[0].born = frames;
            for (unsigned i = 1; i < PILOTS; ++i) {
                tanks[i].score = 0; /* spawn_rival keeps the score; the stress test's is not earned */
                spawn_rival(i);
            }
        }
    }
#endif

    if (input.pressed & PSP_CTRL_LTRIGGER) autofire = !autofire;
    if (input.pressed & PSP_CTRL_RTRIGGER) autospin = !autospin;
    if (input.pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) audio_play(SFX_CONFIRM);
    unsigned arrows = input.held & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
    Point aim = {0, 0}, move = {input.analog_x, input.analog_y};
    if (arrows) {
        aim.x = !!(arrows & PSP_CTRL_RIGHT) - !!(arrows & PSP_CTRL_LEFT);
        aim.y = !!(arrows & PSP_CTRL_DOWN) - !!(arrows & PSP_CTRL_UP);
    } else if (!(input.held & PSP_CTRL_SELECT)) {
        aim = move;
    }
    TankCommand *command = &commands[0];
    if (autospin) command->aim = fmodf(player->aim + 0.045f, 2 * pi);
    else if (aim.x || aim.y) command->aim = atan2f(aim.y, aim.x);
    else command->aim = player->aim;
    float magnitude = sqrtf(d2(move, (Point){0, 0}));
    if (magnitude > 1) move = scale(move, 1 / magnitude);
    command->move = move;
    command->fire = autofire || (input.held & PSP_CTRL_CROSS);
    simulate();
    if (level(player) > previous_level) audio_play(SFX_UPGRADE);
    if (player->score > best) best = player->score;
    if (run_born != player->born) {
        run_born = player->born;
        run_kills = 0;
        run_best_rank = PILOTS;
        run_peak = player->score;
    }
    if (player->hp) {
        unsigned rank = 1;
        for (unsigned i = 1; i < PILOTS; ++i) rank += tanks[i].hp && tanks[i].score > player->score;
        if (rank < run_best_rank) run_best_rank = rank;
        if (player->score > run_peak) run_peak = player->score;
        if (rank == 1 && frames - run_born > 60) achievement_unlock(ACH_DIEP_TOP);
        if (player->score >= MAX_LEVEL_SCORE) achievement_unlock(ACH_DIEP_MAX);
    }
    Point focus = player->pos;
    if (player->build == T_PREDATOR && (input.held & PSP_CTRL_CIRCLE))
        focus = add(focus, scale(forward(player->aim), 220));
    camera = add(camera, scale(delta(focus, camera), 0.20f));
    view += (camera_scale * field_of_view(player->build) - view) * 0.08f;
    count = option_count();
    if (player->hp && count > shown_refit_options) open_refit(input, count);
}

static int sx(float x) { return (int)((x - camera.x) * view + WIDTH / 2); }
static int sy(float y) { return (int)((y - camera.y) * view + HEIGHT / 2); }

static bool visible(int x, int y, int r)
{
    return x >= -r && x < WIDTH + r && y >= -r && y < HEIGHT + r;
}

/* The field is drawn by the GPU. Polygons are triangle fans in a per-frame
 * buffer; there are two, since the GPU draws one frame while the next is recorded.
 * Filling polygons a scanline at a time on the CPU took most of a frame in big fights. */
enum { FIELD_TRIANGLES = 6144 };
static DrawTriangle field_triangles[2][FIELD_TRIANGLES] __attribute__((aligned(16)));
static unsigned triangle_buffer, triangles_used;

/* Queue convex polygons as fans. Polygons drawn together share one GPU call. */
static DrawTriangle *fan(DrawTriangle *out, const Point *points, unsigned n, Color color)
{
    for (unsigned i = 1; i + 1 < n; ++i) {
        out->vertices[0] = draw_vertex((DrawPoint){points[0].x, points[0].y}, color);
        out->vertices[1] = draw_vertex((DrawPoint){points[i].x, points[i].y}, color);
        out->vertices[2] = draw_vertex((DrawPoint){points[i + 1].x, points[i + 1].y}, color);
        ++out;
    }
    return out;
}

/* Draw a polygon, then optionally a second one on top, in one GPU call. */
static void polygons(const Point *a, unsigned an, Color ac, const Point *b, unsigned bn, Color bc)
{
    if (an < 3 || (b && bn < 3)) return;
    unsigned need = (an - 2) + (b ? bn - 2 : 0);
    if (triangles_used + need > FIELD_TRIANGLES) return;
    DrawTriangle *first = &field_triangles[triangle_buffer][triangles_used];
    DrawTriangle *end = fan(first, a, an, ac);
    if (b) fan(end, b, bn, bc);
    triangles_used += need;
    gpu_triangles_persistent(&(DrawTriangleBatch){first, need, BATCH_SOLID}, 1);
}

static void regular(float x, float y, float r, unsigned n, float angle, Color fill, Color rim)
{
    Point points[5], inner[5];
    for (unsigned i = 0; i < n; ++i) {
        Point offset = forward(angle + i * 2 * pi / n);
        points[i] = add((Point){x, y}, scale(offset, r));
        inner[i] = add((Point){x, y}, scale(offset, r - 2));
    }
    polygons(points, n, rim, inner, n, fill);
}

static void barrel(int x, int y, float angle, int length, int width)
{
    Point axis = forward(angle), cross = {-axis.y, axis.x};
    Point start = add((Point){x, y}, scale(axis, 3));
    Point tip = add((Point){x, y}, scale(axis, length));
    Point a[4] = {add(start, scale(cross, -width)), add(tip, scale(cross, -width)),
                  add(tip, scale(cross, width)), add(start, scale(cross, width))};
    tip = add(tip, scale(axis, -2));
    width -= 2;
    Point b[4] = {add(start, scale(cross, -width)), add(tip, scale(cross, -width)),
                  add(tip, scale(cross, width)), add(start, scale(cross, width))};
    polygons(a, 4, ink, b, 4, RGB(126, 145, 151));
}

static void tank_icon(int x, int y, float direction, unsigned build_id, Color color)
{
    const Rig *rig = &rigs[build_id];
    bool turret = false;
    for (unsigned i = 0; i < rig->count; ++i) {
        const Port *port = &rig->ports[i];
        float angle = direction + port->angle * pi / 180;
        int bx = x - (int)roundf(sinf(angle) * port->offset);
        int by = y + (int)roundf(cosf(angle) * port->offset);
        barrel(bx, by, angle, port->length, port->width);
        if (port->mode == TURRET) turret = true;
        if (port->mode != BOLT && port->mode != TURRET) {
            Point tip = add((Point){bx, by}, scale(forward(angle), port->length));
            regular(tip.x, tip.y, 5, 3, angle + pi, RGB(126, 145, 151), ink);
        }
    }
    if (build_id == T_NECROMANCER || build_id == T_FACTORY) {
        regular(x, y, 16, 4, direction + pi / 4, color, ink);
    } else {
        if (is_rammer(build_id)) {
            for (int i = 0; i < 10; ++i) {
                float angle = direction + i * pi / 5;
                Point tip = add((Point){x, y}, scale(forward(angle), 12));
                regular(tip.x, tip.y, 5, build_id == T_SPIKE ? 3 : 4,
                        angle, RGB(106, 129, 142), ink);
            }
        }
        disk(x, y, 13, ink);
        disk(x, y, 11, color);
    }
    if (turret) disk(x, y, 6, ink);
    disk(x, y, 4, turret ? RGB(160, 176, 176) : RGB(56, 102, 109));
}

static void bar(int x, int y, int width, int value, int max, Color color)
{
    rect(x, y, width, 5, ink);
    int amount = (width - 2) * value / max;
    if (amount > 0) rect(x + 1, y + 1, amount, 3, color);
}

static void draw_field(void)
{
    PERF_SPLIT(0);
    int x0 = sx(0), x1 = sx(FIELD_W), y0 = sy(0), y1 = sy(FIELD_H);
    int top = y0 < 0 ? 0 : y0, bottom = y1 > HEIGHT ? HEIGHT : y1;
    if (x0 > 0 || x1 < WIDTH || top > 0 || bottom < HEIGHT)
        rect(0, 0, WIDTH, HEIGHT, RGB(104, 127, 131));
    rect(x0, top, x1 - x0, bottom - top, paper);
    int first_y = (int)fmaxf(0, camera.y - HEIGHT / 2 / view) / 26 * 26;
    int first_x = (int)fmaxf(0, camera.x - WIDTH / 2 / view) / 26 * 26;
    for (int y = first_y; y < FIELD_H && sy(y) < HEIGHT; y += 26) rect(x0, sy(y), x1 - x0, 1, grid);
    for (int x = first_x; x < FIELD_W && sx(x) < WIDTH; x += 26) rect(sx(x), top, 1, bottom - top, grid);
    GridQuery query = grid_query(&target_grid, camera.x, camera.y, (WIDTH / 2 + 20) / view, (HEIGHT / 2 + 20) / view);
    for (int i; (i = grid_next(&query)) >= 0;) {
        const Target *target = &targets[i];
        if (!target->hp) continue;
        int x = sx(target->pos.x), y = sy(target->pos.y);
        if (!visible(x, y, 20)) continue;
        unsigned k = target->kind;
        regular(x, y, target_radius[k] * view, target_sides[k], target->angle, target_fill[k], target_rim[k]);
        if (target->hp < target_hp[k]) bar(x - 10, y + (int)target_radius[k] + 3, 20, target->hp, target_hp[k], blue);
    }
    PERF_SPLIT(1);
    for (unsigned i = 0; i < SHOTS; ++i) {
        const Shot *shot = &shots[i];
        if (!shot->life) continue;
        int x = sx(shot->pos.x), y = sy(shot->pos.y), r = (int)(shot->radius * view);
        if (!visible(x, y, r + 3)) continue;
        Color color = shot->owner ? red : blue;
        if (is_drone(shot->mode) || shot->mode == TRAP) {
            bool square = tanks[shot->owner].build == T_NECROMANCER || shot->mode == MINION;
            regular(x, y, r + 2, square ? 4 : 3, atan2f(shot->vel.y, shot->vel.x), color, ink);
        } else {
            disk(x, y, r, ink);
            disk(x, y, r - 1, color);
        }
    }
    PERF_SPLIT(2);
    for (int i = PILOTS - 1; i >= 0; --i) {
        const Tank *tank = &tanks[i];
        if (!tank->hp) continue;
        int x = sx(tank->pos.x), y = sy(tank->pos.y);
        if (!visible(x, y, 40) || (i && hidden(tank))) continue;
        if (hidden(tank)) { regular(x, y, 5, 4, tank->aim, paper, blue); continue; }
        tank_icon(x, y, tank->aim, tank->build, i ? red : blue);
        if (i) ui_center(x, y - 23, 1, ink, rivals[i].name);
        bar(x - 13, y + 16, 26, tank->hp, max_hp(tank), blue);
    }
}

/* A HUD chip: a button icon and what it does, on a translucent backing.
 * Returns the chip's width. */
static int hud_chip(int x, int y, Button button, Color color, const char *text)
{
    int width = button_width(button) + 5 + label_width(1, text) + 12;
    hud_panel(x, y, width, 20);
    prompt(x + 6, y + 3, button, color, text);
    return width;
}

static void draw_hud(void)
{
    char text[48];
    const Tank *player = &tanks[0];

    /* Controls that change state, top left. */
    bool armed = rigs[player->build].count != 0;
#ifndef __3DS__ /* on the 3DS these are touch buttons on the lower screen (below) */
    int x = 8;
    if (armed) x += hud_chip(x, 8, BUTTON_L, autofire ? blue : UI_MUTED,
                             autofire ? "Auto fire on" : "Auto fire") + 4;
    hud_chip(x, 8, BUTTON_R, autospin ? blue : UI_MUTED, autospin ? "Auto spin on" : "Auto spin");
    unsigned points = available_points(player);
    x = 8;
    if (points) {
        snprintf(text, sizeof(text), "Stats +%u", points);
        x += hud_chip(x, 32, BUTTON_TRIANGLE, gold, text) + 4;
    }
    if (option_count()) hud_chip(x, 32, BUTTON_SQUARE, gold, "Upgrade");
#else
    (void)hud_chip;
#endif
    if (player->hp && !paused && !allocating && !refitting) feed_draw(8, 56);

    /* Leaderboard, top right. */
    enum { LEADERS = 5 };
    int leader[LEADERS] = {-1, -1, -1, -1, -1};
    unsigned rank = 1;
    for (int id = 0; id < PILOTS; ++id) {
        if (!tanks[id].hp) continue;
        if (tanks[id].score > player->score) ++rank;
        for (int n = 0; n < LEADERS; ++n) {
            if (leader[n] >= 0 && tanks[leader[n]].score >= tanks[id].score) continue;
            for (int j = LEADERS - 1; j > n; --j) leader[j] = leader[j - 1];
            leader[n] = id;
            break;
        }
    }
    RankEntry rows[LEADERS];
    unsigned count = 0;
    for (; count < LEADERS && leader[count] >= 0; ++count) {
        int id = leader[count];
        rows[count] = (RankEntry){rivals[id].name, tanks[id].score, id ? white : blue, id == 0};
    }
    rank_board(WIDTH - RANK_BOARD_W - 8, 8, "Arena rank", rows, count,
               player->hp ? rank : 0, player->score, blue);

    /* Score and level progress, bottom centre, as in diep.io. */
    enum { BAR_W = 200, BAR_X = (WIDTH - BAR_W) / 2 };
    hud_panel(BAR_X - 8, 228, BAR_W + 16, 38);
    snprintf(text, sizeof(text), "Score %u   Best %u", player->score, best);
    ui_center(WIDTH / 2, 233, 1, white, text);
    rect(BAR_X, 247, BAR_W, 13, ink);
    int fill = (int)((BAR_W - 2) * progress(player->score));
    if (fill > 0) rect(BAR_X + 1, 248, fill, 11, gold);
    snprintf(text, sizeof(text), "Level %u  %s", level(player), builds[player->build].name);
    ui_center(WIDTH / 2, 249, 1, fill > BAR_W / 2 ? ink : white, text);

    /* Minimap, bottom right. */
    hud_panel(413, 201, 58, 62);
    half_tint_rect(416, 204, 52, 56, RGB(137, 174, 174));
    for (unsigned i = 0; i < PILOTS; ++i) {
        if (!tanks[i].hp) continue;
        disk(417 + (int)(tanks[i].pos.x * 49 / FIELD_W),
             205 + (int)(tanks[i].pos.y * 53 / FIELD_H), i ? 1 : 2, i ? red : blue);
    }
#ifdef __3DS__
    {
        /* every control as a touch button, the toggles and upgrades included */
        ControlHint list[8];
        unsigned n = 0;
        list[n++] = (ControlHint){BUTTON_STICK, "Move"};
        list[n++] = (ControlHint){BUTTON_DPAD, "Aim"};
        list[n++] = (ControlHint){BUTTON_CONFIRM, "Fire"};
        if (armed) list[n++] = (ControlHint){BUTTON_L, autofire ? "Auto fire on" : "Auto fire"};
        list[n++] = (ControlHint){BUTTON_R, autospin ? "Auto spin on" : "Auto spin"};
        unsigned points = available_points(player);
        if (points) list[n++] = (ControlHint){BUTTON_TRIANGLE, points > 1 ? "Stat points" : "Stat point"};
        if (option_count()) list[n++] = (ControlHint){BUTTON_SQUARE, "Upgrade"};
        list[n++] = (ControlHint){BUTTON_START, "Pause"};
        gameplay_guide(196, list, n);
    }
#else
    if (GUIDE_STAYS || frames < 540) {
        gameplay_guide(196, (const ControlHint[]){
            {BUTTON_STICK, "Move"}, {BUTTON_DPAD, "Aim"},
            {BUTTON_CONFIRM, "Fire"}, {BUTTON_START, "Pause"}
        }, 4);
    }
#endif
}

/* Word-wrapped text; returns the y below the last line. */
static int wrapped(int x, int y, int width, Color color, const char *text)
{
    char line[64];
    while (*text) {
        size_t fit = 0, cut = 0;
        while (text[fit] && fit < sizeof(line) - 1) {
            memcpy(line, text, fit + 1);
            line[fit + 1] = 0;
            if (label_width(1, line) > width) break;
            if (text[fit + 1] == ' ' || !text[fit + 1]) cut = fit + 1;
            ++fit;
        }
        if (!cut) cut = fit ? fit : 1;
        memcpy(line, text, cut);
        line[cut] = 0;
        label(x, y, 1, color, line);
        y += 13;
        text += cut;
        while (*text == ' ') ++text;
    }
    return y;
}

/* The class under the cursor: what it does, how it plays, and its hull and
 * speed against the current tank's. */
static void draw_build_info(unsigned build, int bottom)
{
    const int x = 230, w = 238;
    ui_panel(x, 13, w, bottom - 13);
    const Build *b = &builds[build], *now = &builds[tanks[0].build];
    label(x + 10, 22, 2, UI_TEXT, b->name);
    label(x + 10, 44, 1, UI_ACCENT, b->note);
    int y = wrapped(x + 10, 62, w - 20, UI_MUTED, build_tips[build]) + 8;
    /* hull and speed bars: the choice in accent, the current tank as a tick */
    const char *names[2] = {"Hull", "Speed"};
    float values[2] = {b->hp / 240.0f, (b->speed - 1.8f) / 1.1f};
    float current[2] = {now->hp / 240.0f, (now->speed - 1.8f) / 1.1f};
    for (int i = 0; i < 2; ++i, y += 18) {
        label(x + 10, y, 1, UI_MUTED, names[i]);
        int bx = x + 62, bw = w - 76;
        rect(bx, y + 2, bw, 5, UI_BG);
        int fill = (int)(bw * fminf(fmaxf(values[i], 0.04f), 1));
        rect(bx, y + 2, fill, 5, UI_ACCENT);
        int tick = bx + (int)(bw * fminf(fmaxf(current[i], 0.04f), 1));
        rect(tick - 1, y, 2, 9, UI_TEXT);
    }
    if (y + 12 < bottom) label(x + 10, y, 1, UI_MUTED, "White tick: your tank now");
}

static void draw_refit(void)
{
    const unsigned count = option_count();
    BuildId selected_build = option_build(selection);
    bool keep = selected_build >= BUILD_COUNT;
    int footer = 49 + (int)((count + 1) / 2) * 51;
    half_tint_rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_panel(12, 13, 210, footer + 44);
    label(22, 22, 2, UI_TEXT, "Tank upgrades");
    char rank[16];
    snprintf(rank, sizeof(rank), "Level %u", level(&tanks[0]));
    label(211 - label_width(1, rank), 26, 1, UI_MUTED, rank);
    for (unsigned i = 0; i < count; ++i) {
        int x = 20 + (int)(i % 2) * 100;
        int y = 45 + (int)(i / 2) * 51;
        unsigned build = option_build(i);
        const char *name = builds[build].name;
        ui_card(x, y, 94, 48, i == selection);
        rect(x + 5, y + 3, 84, 30, UI_BG);
        tank_icon(x + 45, y + 17, -0.27f, build, RGB(107, 188, 187));
        ui_center(x + 47, y + 36, 1, i == selection ? UI_TEXT : UI_MUTED, name);
    }
    ui_card(65, footer, 104, 19, keep);
    ui_center(117, footer + 5, 1, keep ? UI_TEXT : UI_MUTED, "Keep current");
    const char *note = keep ? "Refit later with " SQUARE_NAME : builds[selected_build].note;
    ui_center(117, footer + 26, 1, UI_MUTED, note);
    draw_build_info(keep ? tanks[0].build : selected_build, footer + 57);
    button_icon(20, footer + 38, BUTTON_STICK, white);
    prompt(37, footer + 38, BUTTON_DPAD, UI_MUTED, "Choose");
    prompt(104, footer + 38, BUTTON_CONFIRM, UI_TEXT, "Apply");
    prompt(157, footer + 38, BUTTON_SQUARE, UI_MUTED, "Close");
}

static void draw_stats(void)
{
    static const char *const labels[STAT_COUNT] = {
        "Health regen", "Max health", "Body damage", "Bullet speed",
        "Bullet penetration", "Bullet damage", "Reload", "Movement speed", "Bullet range"
    };
    static const char *const details[STAT_COUNT] = {
        "Recover sooner and heal faster", "Add 8 HP to the hull",
        "Hit harder on contact", "Projectiles travel faster",
        "Projectiles can hit one more target", "Add 2 damage per projectile",
        "Shorten time between shots", "Move faster", "Projectiles travel 10% farther per point"
    };
    const Tank *player = &tanks[0];
    unsigned points = available_points(player);
    half_tint_rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_panel(73, 14, 334, 244);
    label(87, 24, 2, UI_TEXT, "Stat build");
    char text[24];
    snprintf(text, sizeof(text), "Points left: %u", points);
    label(392 - label_width(1, text), 28, 1, points ? UI_ACCENT : UI_MUTED, text);
    for (unsigned i = 0; i < STAT_COUNT; ++i) {
        int y = 48 + (int)i * 18;
        bool active = i == stat_selection;
        ui_card(85, y, 310, 17, active);
        label(95, y + 4, 1, active ? UI_TEXT : UI_MUTED, labels[i]);
        unsigned cap = stat_cap(player->build, i);
        int pitch = cap > STAT_CAP ? 13 : 19;
        for (unsigned rank = 0; rank < cap; ++rank)
            rect(218 + (int)rank * pitch, y + 4, pitch - 4, 9,
                 rank < player->stats[i] ? (active ? UI_ACCENT : UI_BORDER) : UI_BG);
        snprintf(text, sizeof(text), "%u / %u", player->stats[i], cap);
        label(356, y + 5, 1, active ? UI_ACCENT : UI_MUTED, text);
    }
    const char *detail = player->stats[stat_selection] >= stat_cap(player->build, stat_selection) ? "Stat maxed" : details[stat_selection];
    rect(87, 209, 306, 1, UI_BORDER);
    label(88, 215, 1, UI_MUTED, detail);
    button_icon(88, 234, BUTTON_STICK, white);
    prompt(106, 234, BUTTON_DPAD_VERTICAL, UI_MUTED, "Choose");
    prompt(199, 234, BUTTON_CONFIRM, UI_TEXT, "Add point");
    prompt(314, 234, BUTTON_TRIANGLE, UI_MUTED, "Close");
}

static bool run_ended(void) { return !tanks[0].hp; }

static void draw(MenuAction focus)
{
    gpu_begin();
    triangle_buffer ^= 1;
    triangles_used = 0;
    if (!allocating && (paused || run_ended())) {
        char detail[96];
        unsigned seconds = (run_end - run_born) / 60;
        snprintf(detail, sizeof(detail), "Peak score %u   Best ever %u\nTime %u:%02u   Tanks %u   Top rank %u",
                 run_peak, best, seconds / 60, seconds % 60, run_kills, run_best_rank);
        draw_field();
        draw_hud();
        ui_game_menu("Diep", paused ? "Paused" : "Hull disabled", paused ? NULL : detail, paused,
                     paused && tanks[0].hp, focus);
        return;
    }
    if (!allocating && !refitting) PERF_PLAY_DRAW();
    draw_field();
    draw_hud();
    PERF_SPLIT(3);
    if (allocating) {
        draw_stats();
        return;
    }
    if (refitting) draw_refit();
}

static bool pause_menu_open(void) { return paused && !allocating && !refitting; }

/* ---- Save states ----
 * The whole field: tanks, shapes and their grid, shots, the run, and the
 * stat and class menus. Left out: the session's best score and the field
 * mesh (rebuilt every frame). */
static const SaveRegion save_regions[] = {
    SAVE_REGION(tanks), SAVE_REGION(rivals), SAVE_REGION(targets), SAVE_REGION(target_grid),
    SAVE_REGION(target_links), SAVE_REGION(shots), SAVE_REGION(commands), SAVE_REGION(humans),
    SAVE_REGION(rng), SAVE_REGION(view), SAVE_REGION(frames), SAVE_REGION(shot_cursor),
    SAVE_REGION(selection), SAVE_REGION(refit_column), SAVE_REGION(run_born), SAVE_REGION(run_end),
    SAVE_REGION(run_kills), SAVE_REGION(run_best_rank), SAVE_REGION(run_peak), SAVE_REGION(next_shot_sound),
    SAVE_REGION(next_impact_sound), SAVE_REGION(shown_refit_options), SAVE_REGION(paused),
    SAVE_REGION(refitting), SAVE_REGION(allocating), SAVE_REGION(menu_stick_held), SAVE_REGION(autofire),
    SAVE_REGION(autospin), SAVE_REGION(difficulty), SAVE_REGION(stat_selection), SAVE_REGION(camera),
};

static void save_after_load(void)
{
    target_grid.links = target_links;
    feed_reset();
    audio_music(MUSIC_DIEP);
    if (run_peak > best) best = run_peak;
}

static void save_describe(char *name, char *detail)
{
    snprintf(name, 24, "Diep");
    snprintf(detail, 40, "Score %u  Level %u  %s", tanks[0].score, level(&tanks[0]), difficulty == DIFFICULTY_EASY ? "Easy" : difficulty == DIFFICULTY_HARD ? "Hard" : "Normal");
}

static const SaveHooks save_hooks = {
    .version = 1, .regions = save_regions, .count = sizeof(save_regions) / sizeof(save_regions[0]),
    .after_load = save_after_load, .describe = save_describe,
};

const Game tank_game = {"diep", "Tank arena", open_field, step, draw,
                        pause_menu_open, run_ended, NULL, &save_hooks};
