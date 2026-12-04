# Pocket Arcade

Pocket Arcade is a PSP homebrew launcher with three offline games. Use Up and Down to pick slither, agar, or diep. Use Left and Right to choose Easy, Normal, or Hard bots for that game, then press Cross to play. Each game remembers its difficulty for the current session and when you retry.

## Play

Download `PocketArcade-PSP.zip` from [Releases](https://github.com/jorgechavezxyz/pocket-arcade/releases). In PPSSPP, open `PSP/GAME/PocketArcade/EBOOT.PBP` after extracting the ZIP. On a PSP set up to run homebrew, extract the ZIP to the root of the game storage, then launch Pocket Arcade from the Game menu.

| PSP input | Action |
| --- | --- |
| Cross | Confirm or retry. Hold to boost in slither. Press to split in agar. |
| R trigger | Boost in slither |
| Square | Eject mass in agar |
| Analog nub or D-pad | Move |
| Start | Pause or resume during play, or return to the game picker after a run ends |
| Circle | Return to the game picker from the pause menu, or exit from the game picker |

Normal uses the standard bot behavior. On Easy, snakes focus on sparks, cells forage, and tanks aim less accurately and shoot less often. On Hard, snakes try harder to cut off rivals, cells pursue prey from farther away and split more readily, and tanks lead moving targets.

### slither

In the skin carousel, press left or right to browse 66 original skins, or up and down to switch collections. Press Cross to play with the selected skin. Retries use your current skin.

Collect sparks to grow. Boost spends length and leaves sparks behind. Hitting an opponent or the arena wall ends your run and scatters sparks along your trail. You can cross your own trail. The arena ranking updates during play and your best length is tracked for the current session.

The camera pulls back as your snake grows. Reaching 70 and 180 length opens two outer rings with fresh sparks. An unlocked ring stays open for the rest of the run.

### agar

Use the D-pad to choose a skin, then press Cross to enter the pool. Your skin stays selected when you retry or return from the launcher during the same session.

The in-round control guide stays visible as you grow.

Collect nutrients and absorb smaller rivals while avoiding larger ones. The stick sets a shared target for all your pieces. Press Cross to split a cell with at least 35 mass, or hold Square to eject mass toward the target. You can have up to 16 pieces, and they can rejoin after at least 15 seconds when brought close together. Green blooms are safe for smaller cells. A cell large enough to absorb a bloom bursts into pieces. Feed a bloom to make it launch another. The round ends when all your pieces are eaten.

agar's arena grid and several rules are based on the MIT-licensed [staghuntrpg/agar reference](https://github.com/staghuntrpg/agar/tree/f9e5318de31e529789bc27697210edc0f876f7da). See `LICENSE-AGAR-REFERENCE`.

### diep

Move with the analog nub. Aim with the D-pad or steer to turn your turret. Hold Select to keep the turret pointed in its current direction while moving. Hold Cross to shoot. Tap L to toggle autofire and R to toggle auto spin; the HUD shows both. Break shapes and tag rival tanks to earn points. Tank classes use diep.io names and its upgrade tree, with refits at levels 15, 30, and 45. Auto turrets fire on their own, heavy guns recoil, and drones follow your aim while you shoot. Classes have their own barrel timing, damage, recoil, field of view and drone limits. Stalker, Manager and Landmine turn invisible when still, Necromancer converts squares, and Predator looks ahead while Circle is held. Bots start as a Tank and upgrade as they level. The picker opens automatically when new choices become available. Use the analog nub or D-pad to browse, and Cross to equip a tank or choose Ignore. Square closes the picker and can reopen it later.

Triangle pauses the arena and opens Stat Build. Use Up or Down on the nub or D-pad to select a stat, Cross to spend a point, and Triangle to close. The HUD shows your unspent points. Earn up to 33 points by leveling, with a limit of seven per stat. Stats carry over between refits and reset when you retry.

Bullet Range adds 10 percent of a projectile's base lifetime per point, allowing bullets and tracking shots to travel farther. Stationary traps use their usual lifetime.

## Build

Install [PSPDEV](https://pspdev.github.io/) and put its bin directory on your PATH. On Windows, PSPDEV can run under WSL. From this source directory:

```sh
psp-cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The build produces `build/EBOOT.PBP`. Put it in `PSP/GAME/PocketArcade/`.

To profile, add `-DPERF_HUD=ON` when configuring. A strip along the bottom of the screen then shows the average and worst time, in microseconds, spent on game logic, drawing, and copying each frame to video memory over the last 30 frames. A frame at 60fps has 16,667 microseconds to spare.

Each game supplies a `Game` descriptor with its name, description, and callbacks for starting, updating, drawing, and checking whether its pause menu is open. Register the descriptor in `src/main.c` and list the source in `CMakeLists.txt` to add a game to the launcher.

Source code and built-in artwork are available under the MIT license.

The interface uses [Libre Bodoni](https://github.com/googlefonts/Libre-Bodoni) for headings and [Noto Sans](https://github.com/notofonts/latin-greek-cyrillic) for small text. See `LICENSE-LIBRE-BODONI` and `LICENSE-NOTO-SANS`. The PSP build includes pre-rendered glyphs, so it needs no font files at runtime.

To regenerate the tables with Pillow installed, run `python tools/make_ui_fonts.py NotoSans.ttf LibreBodoni.ttf src/ui_font_data.h` with the variable fonts.
