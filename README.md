# SideBot

## Build (free, no tools to install)
1. Make a new GitHub repository and upload everything in this folder,
   including the hidden `.github` folder.
2. Open the **Actions** tab and wait for "Build Geode Mod" to finish.
3. Download **Build Output**, unzip it, and take `local.sidebot.geode`.
4. Put it in your Geode mods folder (PC: `Geometry Dash/geode/mods`,
   Android: `Android/media/com.geode.launcher/game/geode/mods`).
   Disable xdBot so the two bots don't both send inputs.

Needs GD 2.2091 and Geode 6.2.0 or newer.
If the build fails, copy the red error text and send it back to me.

## Use
Left buttons: REC, PLAY, STOP, FLIP, PATH. Right buttons (MENU, STEP) are off
by default: turn them on in the Buttons tab. The pause menu has a BOT button.
PC keys: C steps forward (hold to keep stepping), V toggles frame advance.
To give an action its own key, use Menu > Keys, or right-click a visible button (in the level, or in the Buttons
tab), then press the key. Esc clears it. The Keys tab also includes hotkeys for Noclip, Autoclicker,
Speedhack, Straight Fly, Keep Gravity, Auto Swift, Hitboxes and Hitbox Trail. No other keys are set to begin with.
On phones, use Buttons > Move Buttons to drag and resize the side buttons.

To record: enter practice mode, press REC, place checkpoints, finish the level.
The macro saves automatically, under a new name (such as `my macro v2`) if the
name is already taken. Then restart in normal mode and press PLAY.

**Flip on Death:** alternates on each death: one respawn clicks and holds, the
next doesn't. Options in the Clicks tab: Swift (click and instantly release on
every respawn) and Both (click both players).

**Clicks tab:** Auto Swift, Swift Autoclick, Straight Fly (ship, player 1),
Keep Gravity (player 1) and Extra Clicks. These follow features in Scarlet Utils
but are written separately. Turn off the matching options there if you run both.

## Settings
Flip tab: how long before your death point it flips, and how long it holds.
240 ticks = 1 second. Style tab: color, button size, opacity, position and
trajectory. Buttons tab: which in-level buttons show. Tools and Clicks tabs:
click timing, speed, step size and fly tolerance. The two keys can be changed in Geode's
mod settings. Your choices are saved.

## Pathfinder
Press PATH (or Find Path in the Finder tab). It switches on practice mode, tries
holding or releasing at each step, and on death goes back and tries the other
choice. A finished run is saved as `pathfinder`. Don't tap or restart while it
searches.

- **Fast Restart (on):** resumes each attempt from a saved point instead of the
  start. A finished path is checked from the start; if it fails, the search carries
  on with full replays.
- **Search time (100ms):** how long it searches between drawn frames. Higher is
  a bit faster, but the screen and STOP button react more slowly.
- **Backstep and Precision:** how far before a death it tries, and the gap between
  the timings it tries.

The simulation still uses Geometry Dash's 240 Hz physics step. Raising this to 3000 TPS would not create
3000 genuine physics frames per second; it would change the game's simulation assumptions and can make
collisions/timing inaccurate. Use Precision = 1t and increase Search time for longer search bursts.
Worst case doubles with every extra click, so hard sections can take hours or never finish. Classic levels only, not platformer. Its restarts do not count towards your
level or profile attempts; the progress screen counts them as tries.

In Eclipse, turn off noclip, autoclicker, bot and instant-respawn style options
while searching.

**Show Trajectory** draws the recorded path ahead. It does not predict new jumps.

## Accuracy
Keep Frame Fixes on. Record and play on the same level version, game version and
tick rate, with Click Between Frames off. Macros are not xdBot-compatible.
