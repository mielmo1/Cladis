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
Left buttons: REC, PLAY, STOP, FLIP. Right buttons: MENU, STEP
(and NEXT / HOLD while stepping). The pause menu has a BOT button.
PC keys: B menu, R record, P play, K stepper, G next frame.

To record: enter practice mode, press REC, place checkpoints, finish the level.
The macro saves automatically. Then restart in normal mode and press PLAY.

**Flip on Death:** alternates on each death: one respawn clicks and holds, the
next doesn't. Options in the Clicks tab: Swift (click and instantly release on
every respawn) and Both (click both players).

**Clicks tab:** Auto Swift, Swift Autoclick, Straight Fly (ship, player 1),
Keep Gravity (player 1) and Extra Clicks. These follow features in Scarlet Utils
but are written separately. Turn off the matching options there if you run both.

## Pathfinder
Press PATH (or Find Path in the Finder tab). It switches on practice mode, tries
holding or releasing at each step, and on death goes back and tries the other
choice. A finished run is saved as `pathfinder`. Don't tap or restart while it
searches.

- **Lookahead (5):** how many clicks back it may change.
- **Auto Widen:** if all of those fail, reach further back instead of stopping.
- **Ticks per click (12):** 240 ticks = 1 second. Lower finds tighter timings but
  searches far longer.

Worst case doubles with every extra click, so hard sections can take hours or
never finish. Classic levels only, not platformer. It keeps the last 300 choices.

## Accuracy
Keep Frame Fixes on. Record and play on the same level version, game version and
tick rate, with Click Between Frames off. Macros are not xdBot-compatible.
