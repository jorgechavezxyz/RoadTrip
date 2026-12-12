<div align="center">

# Roadtrip

**22 offline games for the PSP and the Nintendo 3DS.**
Web-style arenas, board games, card games and four puzzle games share one offline homebrew launcher.

[![Download](https://img.shields.io/github/v/release/jorgechavezxyz/RoadTrip?label=download&style=for-the-badge&color=2f6f8f)](https://github.com/jorgechavezxyz/RoadTrip/releases/latest)
![PSP](https://img.shields.io/badge/PSP-homebrew-1b2838?style=for-the-badge)
![3DS](https://img.shields.io/badge/3DS-homebrew-c0392b?style=for-the-badge)
![License](https://img.shields.io/badge/license-MIT-3c763d?style=for-the-badge)

<img src="docs/screenshots/psp_launcher.png" width="640" alt="The Roadtrip launcher on PSP, showing the Board Games tab">

</div>

## What’s new in v0.12.0

- **Bedazzled** joins Puzzles with faceted gems, powered chains, five modes, and touch controls on 3DS.
- Chess adds clock presets and a rematch option.
- Open **Tutorials** next to Trophies for instructions and controls for all 22 games.

## What’s new in v0.11.0

- **Three puzzle games.** Color Paths, Mahjong Match and Crate Shift live in a new **Puzzles** tab. Each has its own modes, daily puzzle, records and touch controls on 3DS.
- **Wide 3DS top screen.** On supported 3DS and New 2DS XL systems the top screen renders at 800×240. Hold **L + R** when launching to use 400×240.
- **Puzzle quality of life.** Perspective and flat board views (press **R**), undo, retry and the level picker shown in the on-screen prompts, and dead-square hints in Crate Shift.
- **Fixes.** The Cheat bot no longer divides by zero in an edge case, Diep rejects invalid upgrade selections, Blockburst restores board sizes from saves, and top-screen text lines up with the display's pixel grid.

## What’s new in v0.10.0

- **Chess clocks and move review.** Set the starting time and increment before a match. Press **L** to look back, use **Left/Right** to step through positions, and press **R** to jump to the live board.
- **Five languages and a reading font choice.** Choose English, Mandarin Chinese (Simplified), Hindi, Spanish or Standard Arabic on first launch. Action labels follow the selected language, while controller markings such as **A**, **L** and **START** keep their original lettering. OpenDyslexic is available for English and Spanish.
- **Full-size 3DS top screen.** The game now renders directly at **400×240** with clearer UI text and no internal letterboxing.
- **Steadier Slant camera and safer save overwrites.** The camera tracks the ball through drops and tunnels, and the previous save can survive an interrupted overwrite.

## The games

| Web games | Board games | Card games | Puzzles |
| --- | --- | --- | --- |
| Slither | Chess | Solitaire, including the roguelike Ladder | Color Paths |
| Agar | Checkers | 21 | Mahjong Match |
| Diep | Xiangqi | Go Fish | Crate Shift |
| Blockburst | Go | Poker | Bedazzled |
| Voidrun | Shogi | UNO | |
| Slant | Reversi | Cheat | |

The collection shares 40 achievements and three save slots. Competitive games offer adjustable bots.

## Screenshots

### PSP

<table>
<tr>
<td><img src="docs/screenshots/psp_chess.png" alt="Chess on PSP with move targets lit"></td>
<td><img src="docs/screenshots/psp_solitaire.png" alt="Solitaire on PSP"></td>
</tr>
<tr>
<td><img src="docs/screenshots/psp_shogi.png" alt="Shogi on PSP"></td>
<td><img src="docs/screenshots/psp_voidrun.png" alt="The Voidrun title screen on PSP"></td>
</tr>
</table>

### Nintendo 3DS

The 3DS version plays the same games on the top screen: 800×240 on supported 3DS and New 2DS XL systems, and 400×240 on the original 2DS or when you hold L + R at launch. The touch screen shows a tappable mini board and move list for board games, touch controls, arena leaderboards and game stats. In Chess it also shows the clocks and a **Live** button during move review.

<table>
<tr>
<td><img src="docs/screenshots/3ds_launcher.png" alt="The launcher on 3DS, with touchable covers on the lower screen"></td>
<td><img src="docs/screenshots/3ds_chess.png" alt="Chess on 3DS with a touch mini board and move list"></td>
<td><img src="docs/screenshots/3ds_solitaire.png" alt="Solitaire on 3DS with moves and time on the lower screen"></td>
</tr>
<tr>
<td><img src="docs/screenshots/3ds_blockburst.png" alt="Blockburst on 3DS with the piece hand on the lower screen"></td>
<td><img src="docs/screenshots/3ds_voidrun.png" alt="Voidrun on 3DS with distance and runners on the lower screen"></td>
<td><img src="docs/screenshots/3ds_slant.png" alt="Slant on 3DS with score and best on the lower screen"></td>
</tr>
</table>

## Install

Download from [Releases](https://github.com/jorgechavezxyz/RoadTrip/releases/latest).

**PSP:** Extract `Roadtrip-PSP.zip` to the root of the memory stick, then launch Roadtrip from the Game menu. In PPSSPP, open `PSP/GAME/PocketArcade/EBOOT.PBP`.

**3DS, installed to the HOME Menu (CIA):** scan this code with FBI and Roadtrip installs as its own HOME Menu icon. It always points at the newest `Roadtrip.cia`, so scan it again to update; your saves are kept.

<p align="center"><img src="docs/qr_cia.png" width="200" alt="QR code linking to the latest Roadtrip.cia"></p>

In FBI choose **Remote Install → Scan QR Code**, point the camera at the code, and confirm. Or download `Roadtrip.cia` from the release, copy it to the SD card, and install it with FBI from there.

**3DS, Homebrew Launcher (3dsx):** extract `Roadtrip-3DS.zip` to the root of the SD card, so the game ends up at `/3ds/Roadtrip/Roadtrip.3dsx`, and start it from the Homebrew Launcher.

Both 3DS versions keep their saves in `sdmc:/3ds/Roadtrip/` and share them. Sound needs the DSP firmware dump at `sdmc:/3ds/dspfirm.cdc`, which most custom firmware setups already have. It was tested on a New 2DS XL and in the [Azahar](https://azahar-emu.org/) emulator, and uses the New models' faster clock when it is there. Old 3DS models have not been tested.

## Tutorials

Press **Start** at the launcher or select the **?** button next to Trophies for a quick guide to the highlighted game. Use **Left / Right** to browse the 22 guides. On 3DS, tap **Tutorials** and use the category buttons to jump between groups.

## Controls

The 3DS buttons sit where the PSP's do, and the on-screen hints name the right button for each system.

| PSP | 3DS | Action |
| --- | --- | --- |
| Cross | A | Confirm. Hold to boost in slither, press to split in agar. |
| Circle | B | Back. Return to the title from a pause or end screen. |
| Triangle | X | Settings, undo in Solitaire, Stat Build in diep |
| Square | Y | Trophies, quick move in Solitaire, eject mass in agar |
| L / R | L / R (or ZL / ZR) | Switch tabs. R boosts in slither and gives a hint in Solitaire. |
| D-pad | D-pad (or C-stick) | Browse menus and move |
| Analog nub | Circle Pad | Move during play |
| Start | Start | Pause or resume |
| Select | Select | Saved games |
| | Touch screen | Tap any button, cover, board square or card on the lower screen. In the arena games, drag on it to steer. |

On Easy, snakes focus on sparks, cells forage, and tanks aim less accurately and shoot less often. On Hard, snakes try harder to cut off rivals, cells pursue prey from farther away and split more readily, and tanks lead moving targets.

## Game guide

Use L and R to switch tabs, the D-pad to choose a game, and Cross to open its setup screen, where you pick that game's options before playing. The cog in the top corner (or Triangle) opens Settings for music and sound effects, and the trophy button (or Square) shows the 40 achievements. Win and a card pops up with confetti; lose and a glum card appears in the rain to a sad trumpet. Either way the end menu follows once the card has gone. The PSP names are used below; on 3DS read A for Cross, B for Circle, X for Triangle and Y for Square.

### slither

In the skin carousel, press left or right to browse 66 original skins, or up and down to switch collections. Press Cross to play with the selected skin. Retries use your current skin.

Collect sparks to grow. Boost spends length and leaves sparks behind. Hitting an opponent or the arena wall ends your run and scatters sparks along your trail. You can cross your own trail. The arena ranking updates during play and your best length is tracked for the current session.

Slither checks the path your head travels each frame against the full body, including the tapered tail. Bots look ahead for walls and moving rivals. On Normal and Hard, they can save boost for valuable sparks or a reachable cut in front of another snake.

The camera pulls back as your snake grows. Reaching 70 and 180 length opens two outer rings with fresh sparks. An unlocked ring stays open for the rest of the run. The length limit is 3,200.

### agar

Use L and R to switch between Solid colors, Flags, Historical, and Arcade. Use the D-pad to browse skins and turn pages, then press Cross to enter the pool. Your skin stays selected when you retry or return from the title screen during the same session.

The pool is a 4,200 × 4,200 arena with 17 offline opponents. The minimap shows where your pieces are in the pool, and the in-round control guide stays visible as you grow.

Collect nutrients and absorb rivals when your cell is at least 25% heavier and overlaps them far enough. The stick sets a shared target for all your pieces. Press Cross to split a cell with at least 35 mass, or hold Square to eject mass toward the target. You can have up to 16 pieces, and they can rejoin after at least 15 seconds when brought close together. Larger pieces take longer. Green blooms are safe for smaller cells. A cell large enough to absorb a bloom bursts into pieces. Feed a bloom seven pellets to make it launch another when there is room. The round ends when all your pieces are eaten.

agar's arena grid and several rules are based on the MIT-licensed [staghuntrpg/agar reference](https://github.com/staghuntrpg/agar/tree/f9e5318de31e529789bc27697210edc0f876f7da). See `LICENSE-AGAR-REFERENCE`.

### diep

Move with the analog nub. Aim with the D-pad or steer to turn your turret. Hold Select to keep the turret pointed in its current direction while moving. Hold Cross to shoot. Tap L to toggle autofire and R to toggle auto spin; the HUD shows both. Break shapes and tag rival tanks to earn points. Tank classes use diep.io names and its upgrade tree, with refits at levels 15, 30, and 45. Auto turrets fire on their own, heavy guns recoil, and drones follow your aim while you shoot. Classes have their own barrel timing, damage, recoil, field of view and drone limits. Stalker, Manager and Landmine turn invisible when still, Necromancer converts squares, and Predator looks ahead while Circle is held. Bots start as a Tank and upgrade as they level. The picker opens automatically when new choices become available. Use the analog nub or D-pad to browse, and Cross to equip a tank or choose Ignore. Square closes the picker and can reopen it later.

Triangle pauses the arena and opens Stat Build. Use Up or Down on the nub or D-pad to select a stat, Cross to spend a point, and Triangle to close. The HUD shows your unspent points. Earn up to 33 points by leveling, with a limit of seven per stat. Stats carry over between refits and reset when you retry.

Bullet Range adds 10 percent of a projectile's base lifetime per point, allowing bullets and tracking shots to travel farther. Stationary traps use their usual lifetime.

### Voidrun

A gravity-shifting tunnel platformer. You run on your own down polygonal tunnels floating in space (4, 5, 6, 8, 10, 12, 16 and 20 sides). Steer with the D-pad or the analog nub; sideways movement is continuous, with no lanes. Cross jumps: tap for a hop, hold for a higher jump. There is a short jump buffer and a moment of grace after you run off an edge, and no double jump. Walk or jump into another face of the tunnel and gravity turns so that face is the floor, with the camera rolling round in about a fifth of a second. Gravity only turns when you touch a real tile: holes are missing geometry with the stars behind them, and falling through one ends the run after a short drop unless Reserve Crew (two recoveries a run, set in Options) puts you back. Your shadow falls straight down onto the tile under you and disappears over holes. Start pauses (Square restarts from the pause menu), and Cross restarts at once after a fall.

Special tiles: Fracture tiles crack when you stand on them and fall away, setting off their neighbours; Cryo ice has little grip; Thrust, Drag and Drift conveyors speed you up, slow you down or push you sideways, with arrows moving the way they push; Lumen tiles light up Blackout tiles, which are dark but still solid. Launch slopes are ramps that throw you over gaps, and Cargo Prisms are boxes you can bump into, jump over or stand on.

- **Title screen:** VOIDRUN in round grey letters on black, a carousel of the runners (seven in view, fading at the edges; locked ones greyed with a padlock) and four buttons. Left/Right on the carousel scrolls, Cross picks an unlocked runner or shows a locked one's card, where Cross unlocks it. Explore Mode runs your next uncleared Starway Expedition level, Infinite Mode starts Beyond the Rim, Galaxy Map opens the Constellation Chart and Shop is the full crew list. Start opens Options and Triangle the Star Marks.
- **Starway Expedition:** 60 levels in nine regions on the Constellation Chart (First Light, then Frostline, Shatterbelt, Umbra Passage, Slipstream Array, Cargo Reach, Helix Crossing, Broken Halo and Farpoint). Regions branch: finishing one opens the next ones on the chart. Each level introduces or leans on one mechanic. Levels are built from the segment library with a fixed seed, so a level is the same every time, but they are not laid out tile by tile.
- **Beyond the Rim:** endless, stitched from 110 designed segments (single openings, staggered holes, broken floors, narrow bridges, floating islands, checkers, staircases, spirals, fragmented rings, wall and ceiling transfers, collapse fields, frozen bridges, conveyor chains, cargo routes, darkness routes and launch slopes) picked by distance: 0-250 m is 75% easy, 25% intermediate; 250-750 m 35/50/15 with hard; 750-1500 m 15/50/35; past 1500 m 10/35/45 plus 10% expert. Recovery stretches follow hard runs, no segment repeats within eight, and the tunnel changes shape every few hundred metres, keeping your position, gravity and speed. Distance in metres shows top left.
- **Crew:** fifteen runners, each an original 16x16 pixel alien (seen from behind while running) with its own speed, jump, handling and trait. Dasher (balanced, builds speed, hold Cross to fall slower), Glider (fast, carries momentum into long low jumps), Gecko (huge jumps), Rabbit (bounces whenever it lands; hold Cross to bounce higher), Kid (floats down, crosses Fracture tiles without cracking them, chained jumps grow), Magnet (pulled toward nearby Flux Shards in the air), Echo (throws off two see-through duplicates you can jump off, and takes over a surviving one when you fall), Architect (builds short energy bridges over gaps from a bridge energy bar), Pupil (Cross in the air flips gravity once; hold at the top of a jump to float), Comet (Cross in the air dashes at twice the speed; press again to stop). Five variations: Snowrunner (Dasher with grip on ice), Pumpkin (Dasher with higher jumps), Frostblade (Glider that races on ice), Phantom (a nimbler Kid that also jumps off Fracture safely) and Corsair (Architect with faster, shorter, gold bridges). Dasher is free; the others cost Flux Shards, which you collect in both modes. Runners unlocked in older saves keep their slots, which now hold the new runners.
- **Star Marks:** 18 goals across both modes, kept in `voidrun.dat`. Five of them also count as Roadtrip achievements.
- **Developer overlay:** Select during a run (or Options) shows position, gravity, the current segment and its tier, and the vertex count.

The physics run at a fixed 120 Hz. `tests/voidrun_core/run.sh` builds the physics and level builder on your computer and checks them without the PSP: jump heights for every runner and each runner's trait, the jump buffer, Surface Shift all the way round every tunnel shape, no shift without contact or across a hole, shadows, shape changes, Fracture, slopes, prisms, determinism, and a reachability walk over 60 Beyond the Rim seeds of 4 km and all 60 campaign levels using only the jumps and sideways speed the physics just measured. A second program checks the camera (the runner's feet sit about 80% down the screen, centred) and the per-frame vertex count with drawing stubbed out. Neither checks how the game looks or plays on a PSP.

### Chess

In Chess setup, choose a named **Clock preset** from Untimed, Bullet, Blitz, Rapid or Classical. The **Clock** and **Increment** rows let you set a custom time. A timed game can add up to **30 seconds per completed move**. The active clock runs during move review. Pause and local pass-and-play handoffs stop both clocks.

After a match, choose **Rematch** to play again with the same players, difficulty and clock. After a move, press **L** to look back. Use **Left** and **Right** to step through positions, or press **R** to jump back to the live board. Review works after the match ends. It preserves the actual moves, clock and turn, and keeps up to the latest 513 positions. Saves made before move review was added can still load and recover the last move when available.

### Puzzles

Open the **Puzzles** tab with **L/R**. The puzzle games include built-in boards and solvable generated boards.

- **Color Paths.** Select a numbered endpoint and steer with the D-pad. Match each pair without crossing another path, and fill every square. You can reselect a path to change it.
- **Mahjong Match.** Select two identical tiles to remove them. A tile is free when it has no tile above it and at least one open side to its left or right. Clear every tile to win.
- **Crate Shift.** Move with the D-pad and push crates onto all marked targets. Push one crate at a time and use undo if a crate gets stuck.

The on-screen prompts show how to undo, retry, return to the level picker, and pause to save. On the 3DS touch screen, trace or tap Color Paths, tap pairs in Mahjong Match, or tap the floor and adjacent crates to move in Crate Shift. Undo, retry and the level picker are also available by touch.

#### Color Paths

Connect matching endpoints across the raised 3D board. Completed paths light up with moving pulses and sparks. Press **R** to switch between the perspective and flat boards. On 3DS the touch board stays flat and offers its own view switch.

Classic keeps the original three puzzles and a random option. **Campaign** unlocks 30 stages and tracks up to three stars per stage. **Zen** lets you choose a 5×5, 6×6 or 7×7 grid at your own pace. **Time Attack** adds a countdown, **Precision** limits moves, **Endless** serves larger grids as your streak grows, and **Daily Puzzle** uses the console date. Open **Tools** with **L** to reveal one possible route or retry the same board. **Records & themes** tracks campaign stars, the best Endless streak, and the daily time. New palettes unlock after three and ten distinct clears.

#### Mahjong Match

The default 3D table shows tile stacks, a staggered deal, and a flip-and-spark animation for matches. Press **R** to switch between the perspective table and the flat board. On 3DS you can also switch views and match tiles on the flat touch board.

Play Classic, Zen, Time Attack, Endless, Challenge, Memory, Gravity, Mini Mahjong, Adventure, or Daily Puzzle. The layout library shows previews for 60 presets, including Turtle, Pyramid, Diamond, Butterfly, Cross, Fortress, and new animals, letters and geometric shapes. Use **L/R** or the touch page buttons to browse. Adventure has 48 sequential stages, and Daily Puzzle uses the console's date to seed its board. Challenge gives you three hints, one shuffle and two undos. Open **Tools** with **L** or tap it on 3DS.

Clears earn coins for tile sets and table backgrounds. The layout library and Adventure track up to three stars per board. The **Collection** contains unlockable titles and music, and its **Records** page shows best times, scores, and achievements. The collection is stored separately from the shared save slots.

#### Crate Shift

Guide a forklift through a 3D warehouse. Crates slide as you push them, sparks mark a delivery, and **R** switches to a flat view. On 3DS, tap a floor square to walk there or tap an adjacent crate to push. The lower screen stays flat for precise input.

Play the three original rooms in **Classic**, earn stars across **24 Campaign stages**, choose your crate count in **Free Play**, or take on the **Daily Puzzle**. **Push Trial** gives you a budget based on a known solution. **Shift Rush** gives you a countdown. Clear rooms to unlock warehouse themes and track your fewest pushes.

Crates turn red when the rules can prove they are stuck. In **Tools**, **Show dead squares** marks floor squares that can never lead a crate to a goal. **Undo last push** is also available through **Select** during play. It rewinds the last push and any walking that followed it.

### Slant

Steer a ball down an endless track through a wireframe city, all in neon green, black and red. The ball is a black globe whose green grid lines roll with it; the platforms and towers are solid black with glowing green grids. The ball rolls by itself and keeps speeding up; steering left and right with the D-pad or the analog nub is the only control, and the nub steers harder the further you push it. Steering has momentum, so the ball slides a little.

The track is a descending series of separate platforms with a short drop between each, and it comes in sections. Each section opens with a red speed tunnel (every run starts inside one), then an early, a middle and a late group of three platforms, each group one kind picked at random. Early: RNG Blocks (short wide platforms with one red block anywhere but the right edge), Slants (wide platforms tilted left or right), or Straights (long narrow strips that end in a ramp). Middle: Treblocks (always the same five blocks: centre, round the big one, centre again), green tunnels, or Snakes (narrow strips that curve out and back, reached by a bigger drop). Late: Hors (a block sliding from edge to edge) or Verts (three blocks rising and falling, each starting its cycle 0, 3 or 6 seconds after the section's speed tunnel). From 50 points, Straights and Snakes stop appearing. The shapes stay the same all run; it gets harder because the ball keeps getting faster.

Green tunnels are safe all over: roll through them, along their sides, or up and over the curved roof. Speed tunnels have red arches that end the run if you touch them, green chevrons down the floor, an exit ramp at the far end, and a boost the first time you go through each one; low green ramps run along both sides if you'd rather go round. The ball flies off crests and ramps, steers less in the air, and bounces when it lands hard. Touching anything red ends the run, and so does falling off. You score a point for each new platform you reach. The weights, group lengths and shapes are starting values in `src/slant.c`, not measured from any other game; `tests/slant_gen/run.sh` builds thousands of sections on your computer and checks them, and building with `-DSLANT_DEV=1` shows the generator's state on screen.

### Solitaire modes and helpers

Solitaire's setup screen has a **Mode** row: Classic (draw one), Draw Three (the stock turns up three, fanned, and only the top one plays), Daily Deal (one deal per calendar day, the same all day, with today's best time and moves), Blitz (three minutes: 10 points a card home, 5 a card turned up, 5 a second left if you clear it) and the Ladder run below.

Outside the Ladder: Triangle undoes (the last 40 moves), R gives a hint (it lights the cards and where they go, and puts the cursor on them), Square is a quick move (home if it can, else the best tableau spot), and Select twice deals again. When no move is left the game says so. The top bar shows moves and time (Blitz: points and the clock, which turns red in the last 20 seconds and ticks in the last 10). Cards sent home one after another build a combo, and a card turned face up flashes. Wins, best times, fewest moves and the best Blitz score are kept in `solitaire.dat`.

### Solitaire Ladder

Choose **Mode: Ladder run** on Solitaire's setup screen for a roguelike climb. A run is 8 tiers of 3 deals: a Low deal, a High deal (1.5x the target) and a Keeper deal (2x) with a rule that bends play (the Miser, the Mute, the Fog, the Toll or the Tide). Each deal is ordinary Klondike with a score target.

Every card you send to a suit pile adds its pips to the tally (number cards their value, J, Q and K 10, aces 11). Turning a hidden card, sending two of a suit home in a row, and emptying a column add heat. Press Triangle, or turn the stock over, to cash in: the tally pays pips x heat. You get 3 passes (cash-ins) a deal. Reach the target and you earn marks: 3 plus the deal number, 1 for each pass you didn't use, and 1 for every 5 marks you hold (up to 5). Miss it after your last pass and the run ends. Each card pays only once a deal, so moving cards back and forth earns nothing.

Between deals the Trinket Stall offers two trinkets and a suit polish. Trinkets change the rules (15 of them; you can hold 5), polish adds pips to one suit, rerolling costs 2 marks and goes up each time, and Square sells a trinket for half its price. `tests/sol_run/run.sh` checks the rules on your computer and runs bot players over thousands of runs; the targets were set from those runs.

### Bedazzled

Swap two adjacent gems to make a line of three. Matches of four create row or column powers. A line of five or a crossing match creates a Nova that clears in both directions. Match powered gems to set them off and chain their effects. Consecutive cascades multiply your score. A board with no valid swaps deals a fresh grid without spending a move.

- **Survey** gives you 22 moves per sector to beat an increasing score target.
- **Orbit** rotates gravity after every successful swap. You have 30 moves.
- **Gem Rush** gives you 90 seconds and unlimited swaps.
- **Daily Puzzle** uses the same starting board on the same calendar date and gives you 24 moves.
- **Zen** removes the clock and move limit.

Use the D-pad and confirm to select two gems, or tap them on 3DS. Use the hint button to highlight a legal swap, **L** to choose a mode, and **R** to toggle raised gems. Pause to save. Rules are tested by `tests/gems/run.sh`.

## Saved games

There are 3 save slots, shared by every game. Pause any game and choose **Save or load** (or press Select while paused): Cross saves to the highlighted slot, and Square loads one. On the title screen, Select opens the saved games: Cross loads and Triangle deletes. Each slot shows the game, how far it had got and when it was saved. When every slot is full, you pick one to save over, and the game asks before replacing it. Loading keeps the save in its slot, so you can go back to it. A loaded game starts paused.

Saves are `state1.sav` to `state3.sav` next to the game's other save files, on the memory stick (PSP) or in `sdmc:/3ds/Roadtrip/` (3DS). Each file records a format number, the game's own save version and the layout of what it saved, plus a checksum. Roadtrip loads compatible older layouts and registered migrations. An unrecognized or damaged save stays in its slot until you delete or overwrite it. Best scores and achievements are not part of a saved game, so loading one never lowers them. `tests/savestate/run.sh` checks the file format on your computer.

For future save changes, keep the base regions and existing appended fields in order. Add new fields at the end of the appended list and initialize any required defaults after loading. For an incompatible change, bump the game's save version, keep its previous region list in `SaveHooks.legacy`, and provide a migration from those fields to the current state. Retain earlier migrations and test every supported layout. Loading a save never rewrites the file.

## Build

### PSP

Install [PSPDEV](https://pspdev.github.io/) and put its bin directory on your PATH. On Windows, PSPDEV can run under WSL. From this source directory:

```sh
psp-cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The build produces `build/EBOOT.PBP`. Put it in `PSP/GAME/PocketArcade/`.

To profile, add `-DPERF_HUD=ON` when configuring. A strip along the bottom of the screen then shows the average and worst time, in microseconds, spent on game logic, drawing, and finishing each frame on the GPU over the last 30 frames. In slither the GPU draws the arena, so DRAW is the CPU recording sprites and GPU is the wait for the GPU to draw them. A frame at 60fps has 16,667 microseconds to spare.

For a log on PSP hardware, build with `tools/timing_build.sh` and run **Roadtrip timing**. Play any of the three games, then use **Return to Title** to save `perf.txt`. Each gameplay sample identifies the game and reports missed vblanks. Slither also records its drawing and game logic splits and marks stress and spark burst samples. If the buffer fills, the HUD shows **LOG FULL** and the saved log reports how many frames were dropped.

### Nintendo 3DS

Install [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the `3ds-dev` group (libctru and citro3d). From this source directory:

```sh
$DEVKITPRO/portlibs/3ds/bin/arm-none-eabi-cmake -S platform/3ds -B build-3ds
make -C build-3ds
```

The build produces `build-3ds/Roadtrip.3dsx`. If [makerom](https://github.com/3DSGuy/Project_CTR) and [bannertool](https://github.com/diasurgical/bannertool) are on the PATH (or in `~/.local/ctr-tools`), it also produces `build-3ds/Roadtrip.cia`, using `platform/3ds/roadtrip.rsf` and the banner and chime from `tools/make_banner_3ds.py`. Set the version with `-DCIA_VERSION=0.12.0`. The QR code in `docs/qr_cia.png` was made with [segno](https://pypi.org/project/segno/): `python3 -c "import segno; segno.make('https://github.com/jorgechavezxyz/RoadTrip/releases/latest/download/Roadtrip.cia', error='m').save('docs/qr_cia.png', scale=8, border=3)"`. The 3DS version shares every game's source with the PSP one. `platform/3ds/` holds the citro3d drawing back end, input, the lower screen, and small stand-ins for the PSP headers the games include. The top screen renders directly at 800×240 on supported hardware. The original 2DS uses 400×240. Shared layouts use a 480×288 coordinate space to preserve the same on-screen proportions in both modes. The 320×240 lower screen is drawn separately by `platform/3ds/bottom_3ds.c`.

Hold **L + R** while starting Roadtrip to use 400×240 for that session. For Azahar, configure a separate build with `-DWIDE_TOP=OFF` and launch `Roadtrip-400.3dsx`. Azahar currently [crops wide framebuffers](https://github.com/azahar-emu/azahar/issues/2082).

### Benchmark

`tools/bench_build.sh [3ds|psp|all] [seconds]` builds **Roadtrip bench**, which plays all 22 games by itself, each in its heaviest situation (bots on both sides in the board games, stress mode in the arenas), for 20 seconds a game by default. It writes `bench.txt` (a summary per game: frames per second, worst frame, slow frames, logic and drawing time) and `bench_seconds.csv` (one row per game per second) to `sdmc:/3ds/Roadtrip-bench/` on 3DS, or next to its EBOOT on PSP. Start+Select stops early and keeps what was measured.

### Adding a game

Each game supplies a `Game` descriptor with its name, description, and callbacks for starting, updating, drawing, and checking whether its pause menu is open. Its optional `SaveHooks` lists the memory a saved game holds and fixes up pointers after loading; bump the hooks' `version` whenever that state changes so older saves are refused. Register the descriptor in `src/main.c` and list the source in `CMakeLists.txt` to add a game to the launcher.

Source code and built-in artwork are available under the MIT license.

On the first launch after the language update, choose English, Mandarin Chinese (Simplified Chinese), Hindi, Spanish or Standard Arabic, and choose Normal or OpenDyslexic. The choices are also in **Settings → Language** and **Settings → Reading font**. OpenDyslexic gives letters heavier bottoms and distinct shapes that may help some people with dyslexia tell them apart. Action labels beside controller icons use the chosen language and reading font. The controller symbols, including A/B/X/Y, L/R, START and SELECT, and game logo art keep their original lettering. The alternate reading font supports English and Spanish. Simplified Chinese, Devanagari and Arabic text use the corresponding Noto faces.

Normal uses [Libre Bodoni](https://github.com/googlefonts/Libre-Bodoni) for headings and [Noto Sans](https://github.com/notofonts/latin-greek-cyrillic) for small text. The alternate face uses [OpenDyslexic Regular](https://opendyslexic.org/). Both builds include pre-rendered glyphs. See `LICENSE-LIBRE-BODONI`, `LICENSE-NOTO-SANS` and `LICENSE-OPENDYSLEXIC`.

To regenerate the alternate glyphs, run `python3 tools/make_ui_fonts.py --opendyslexic OpenDyslexic-Regular.otf src/ui_font_data.h src/ui_font_dyslexic_data.h` with Pillow and the Regular OTF from [the upstream revision used for the glyphs](https://github.com/antijingoist/opendyslexic/blob/1824da5c0e41dc3e13ffc7f3a636dcaf695d61b7/compiled/OpenDyslexic-Regular.otf).

The XMB icon, `assets/ICON0.PNG`, is drawn by `tools/make_icon.py` and the 3DS icon, `assets/icon_3ds.png`, by `tools/make_icon_3ds.py`; the game's synthesized sound clips come from `tools/make_sounds.py`.

To regenerate the tables with Pillow installed, run `python tools/make_ui_fonts.py NotoSans.ttf LibreBodoni.ttf src/ui_font_data.h` with the variable fonts.

### Audio credits

The title screen uses [Game Music Loop 6 by XtremeFreddy](https://pixabay.com/sound-effects/musical-game-music-loop-6-144641/) under the [Pixabay Content License](https://pixabay.com/service/license-summary/). The in-game version is downmixed, trimmed for looping, and encoded for handheld playback. This recording is covered by its own license.

Voidrun plays [ZenoStar by Centurion_of_war](https://opengameart.org/node/126662) under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). The in-game version is downmixed, resampled, and encoded for handheld playback.

Navigation, stat confirmation, denied actions, panel opening, and card draws use [Kenney Interface Sounds](https://kenney.nl/assets/interface-sounds) under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). The clips come from `click_001`, `confirmation_001`, `error_001`, `open_001`, and `drop_001`. The other tracks and synthesized cues are original to Roadtrip.


### Updating translations

The English display strings and translations are in `src/locales/messages.json`. Each row is ordered Simplified Chinese, Hindi, Spanish, Standard Arabic. A marker such as `qz00zq` refers to the corresponding value in a formatted message (starting at zero). Markers can move to follow the grammar of the translation. Save files continue to use their original strings and byte layouts.

The initial translations were machine-assisted. To regenerate the shaped glyph data, install `freetype-py`, `uharfbuzz` and `python-bidi` in the build environment and supply the corresponding [Noto font files](https://github.com/google/fonts/tree/97b86ff6f36da243cc5de16185f9e82eebec2970/ofl) as `zh.ttf` (Noto Sans SC), `hi.ttf` (Noto Sans Devanagari), `es.ttf` (Noto Sans) and `ar.ttf` (Noto Sans Arabic), alongside `OpenDyslexic-Regular.otf`. Then run `python3 tools/make_locale_data.py src/locales/messages.json FONT_DIRECTORY src/locales/data.h`. The release builds include the shaped glyphs and work offline.
