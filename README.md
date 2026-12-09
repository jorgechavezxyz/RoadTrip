# Roadtrip

Roadtrip is a PSP homebrew collection with 18 offline web, board, and card games. Use L and R to switch tabs, the D-pad to choose a game, and Cross to open its setup screen, where you pick that game's options before playing. The cog in the top corner (or Triangle) opens Settings for music and sound effects, and the trophy button (or Square) shows the 40 achievements. Win and a card pops up with confetti; lose and a glum card appears in the rain to a sad trumpet. Either way the end menu follows once the card has gone.

## Play

Download `PocketArcade-PSP.zip` from [Releases](https://github.com/jorgechavezxyz/pocket-arcade/releases). In PPSSPP, open `PSP/GAME/PocketArcade/EBOOT.PBP` after extracting the ZIP. On a PSP set up to run homebrew, extract the ZIP to the root of the game storage, then launch Roadtrip from the Game menu.

| PSP input | Action |
| --- | --- |
| Cross | Confirm the highlighted action. Hold to boost in slither. Press to split in agar. |
| R trigger | Boost in slither |
| Square | Eject mass in agar |
| D-pad | Browse menus. Use Up and Down to choose an action when paused or after a run ends. |
| Analog nub or D-pad | Move during play |
| Start | Pause or resume during play, or return to the title screen after a run ends |
| Circle | Return to Title from a skin picker, pause menu, or end screen. Open the exit confirmation from the title screen. |

Normal uses the standard bot behavior. On Easy, snakes focus on sparks, cells forage, and tanks aim less accurately and shoot less often. On Hard, snakes try harder to cut off rivals, cells pursue prey from farther away and split more readily, and tanks lead moving targets.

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

Run down a tunnel floating in space as a little 8-bit alien. Pick its colours on the Skin row: Grey, Green, Nebula, Ember, Shadow or Gold. You run forward on your own. Move with the D-pad or the analog nub, and jump with Cross or Up. Walk off the edge of a wall and the next wall becomes the floor; the camera rolls to match. Fall through a hole and you are lost in the void. Cracked tiles give way a moment after you step on them, and gold power cells float over the tiles.

Levels mode has 20 tunnels, each longer and faster than the last; clearing one unlocks the next. Endless mode never ends, speeds up as you go, and changes the tunnel's shape at glowing gates. Your score is the distance plus 10 per power cell. Easy, Normal and Hard change the speed and how many holes there are. The tunnels are generated, not drawn by hand.

### Slant

Steer a ball down an endless track through a wireframe city, all in neon green, black and red. The ball is a black globe whose green grid lines roll with it; the platforms and towers are solid black with glowing green grids. The ball rolls by itself and keeps speeding up; steering left and right with the D-pad or the analog nub is the only control, and the nub steers harder the further you push it. Steering has momentum, so the ball slides a little.

Every run starts in a speed tunnel. After it the track throws everything at you: red cubes in set patterns, tall pillars, wide barriers, long blocks running along the track, gateways, blocks that slide across alone or in pairs, narrow strips, platforms that shift sideways, gaps, ramps that launch you over them, steep dives, platforms banked to one side, long stretches of scattered blocks around a winding way through, and speed tunnels. A tunnel is an arch as wide as the track, green outside and red inside: roll down the middle for the boost without touching its walls, or hug the track's edge, run into the arch's foot and steer in to roll up its curve onto the top. Some launch ramps drop you straight onto an arch's top. The ball flies off crests and the tops of dives, steers less in the air, and bounces when it lands hard. Touching anything red ends the run, and so does falling off. You score a point for each new section you reach. The track is generated as you go, sized to your speed so every section can be crossed.

## Build

Install [PSPDEV](https://pspdev.github.io/) and put its bin directory on your PATH. On Windows, PSPDEV can run under WSL. From this source directory:

```sh
psp-cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The build produces `build/EBOOT.PBP`. Put it in `PSP/GAME/PocketArcade/`.

To profile, add `-DPERF_HUD=ON` when configuring. A strip along the bottom of the screen then shows the average and worst time, in microseconds, spent on game logic, drawing, and finishing each frame on the GPU over the last 30 frames. In slither the GPU draws the arena, so DRAW is the CPU recording sprites and GPU is the wait for the GPU to draw them. A frame at 60fps has 16,667 microseconds to spare.

For a log on PSP hardware, build with `tools/timing_build.sh` and run **Roadtrip timing**. Play any of the three games, then use **Return to Title** to save `perf.txt`. Each gameplay sample identifies the game and reports missed vblanks. Slither also records its drawing and game logic splits and marks stress and spark burst samples. If the buffer fills, the HUD shows **LOG FULL** and the saved log reports how many frames were dropped.

Each game supplies a `Game` descriptor with its name, description, and callbacks for starting, updating, drawing, and checking whether its pause menu is open. Register the descriptor in `src/main.c` and list the source in `CMakeLists.txt` to add a game to the launcher.

Source code and built-in artwork are available under the MIT license.

The interface uses [Libre Bodoni](https://github.com/googlefonts/Libre-Bodoni) for headings and [Noto Sans](https://github.com/notofonts/latin-greek-cyrillic) for small text. See `LICENSE-LIBRE-BODONI` and `LICENSE-NOTO-SANS`. The PSP build includes pre-rendered glyphs, so it needs no font files at runtime.

The XMB icon, `assets/ICON0.PNG`, is drawn by `tools/make_icon.py`; the game's synthesized sound clips come from `tools/make_sounds.py`.

To regenerate the tables with Pillow installed, run `python tools/make_ui_fonts.py NotoSans.ttf LibreBodoni.ttf src/ui_font_data.h` with the variable fonts.

### Audio credits

The title screen uses [Game Music Loop 6 by XtremeFreddy](https://pixabay.com/sound-effects/musical-game-music-loop-6-144641/) under the [Pixabay Content License](https://pixabay.com/service/license-summary/). The in-game version is downmixed, trimmed for looping, and encoded for PSP playback. This recording is covered by its own license.

Voidrun plays [ZenoStar by Centurion_of_war](https://opengameart.org/node/126662) under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). The in-game version is downmixed, resampled, and encoded for PSP playback.

Navigation, stat confirmation, denied actions, panel opening, and card draws use [Kenney Interface Sounds](https://kenney.nl/assets/interface-sounds) under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). The clips come from `click_001`, `confirmation_001`, `error_001`, `open_001`, and `drop_001`. The other tracks and synthesized cues are original to Roadtrip.
