# Open Nectar 1.4 — Your own characters in Pikmin 2, the mouse in Pikmin 2's menus and a Content manager

Characters made with the Model Maker now play in Pikmin 2 too, as new
captains and as Pikmin of every colour. Pikmin 2's menus work with the mouse,
the launcher can import, export and remove maps and characters, and the Map
Maker gains terrain blocks and better support for levels made in Blender.
Saves, settings, texture packs, maps and characters carry over.

**Updating:** press **Update** in your launcher. On Android, install the new
APK over the old one. **Do not uninstall first**, or your data is lost.

## Model Maker and custom characters

* **One Model Maker for both games:** it has a single button, centred under
  both games in the launcher, and works with either game installed. Olimar and
  the red, yellow and blue Pikmin can be saved to Pikmin, to Pikmin 2 or to
  both, with a **Save to Pikmin** and a **Save to Pikmin 2** button.
* **Pikmin 2's own Pikmin:** with Pikmin 2 installed you can also make purple
  Pikmin, white Pikmin and Bulbmin, shown with their own models and
  animations from your copy of the game.
* **Custom captains in Pikmin 2:** every character you install is a new card
  in the Captains screen, for either captain, after the nine built-in ones.
  The choice is remembered by the character, so installing or removing others
  does not change it.
* **Pages in the Captains screen:** nine cards per page, as in Pikmin. With
  more than one page, **LB/RB** or **Q/E** turn it, and there are arrows to
  tap or click next to Start.
* **Custom Pikmin in Pikmin 2:** Options > Graphics has a model row for red,
  yellow, blue, purple and white Pikmin and for Bulbmin. A model made for all
  Pikmin takes each one's colour, and the leaf sits on the model's own stem.
* **Fix:** a captain saved from the Model Maker could be installed as a blue
  Pikmin.

## Launcher

* **Content:** each game has a **Content** button that lists what you added:
  maps (VS, Solo and Co-op missions) and campaigns in Pikmin, and captains and
  Pikmin in both games. **Export** saves any of them as a file to share,
  **Remove** deletes it (after asking), and **Import** installs a map pack or
  a character. On Android it uses the system file picker.
* **Pikmin 2 saves from a GameCube:** importing a European (PAL) Pikmin 2
  `.gci` is accepted and the save loads correctly, instead of being rejected
  or showing a broken Ship's Log (#363, #323).
* **Shortcuts:** **Create shortcut** makes a desktop or home-screen shortcut
  that opens Pikmin or Pikmin 2 directly (#336).
* **Controller navigation:** move between the launcher's controls and press
  them with a gamepad (#325).
* **Version label:** the version is shown next to the Open Nectar logo (#327).
* **Windows:** a disc image or folder whose path ends in `\` (such as a
  drive root, `D:\`) no longer breaks the disc conversion or the game launch.

## Pikmin 1

* **Chain Pikmin actions:** a yellow Pikmin that drops a bomb at a wall now
  runs back instead of staying to hit the wall next to the lit bomb (#374).
* **Thrown Pikmin Return** is its own setting, off by default: with Better
  Pathfinding on, Pikmin thrown onto a ledge or across water now wait there,
  so every area can be finished.
* **Mouse:** clicks work on the file screens, the diary, the map, the day-end
  and challenge results and the Onion menu.
* **Throws** keep the 30 Hz arc at 60 and 120 FPS (#320).
* **The end-of-day cutscene** (the sunset march and the takeoff) can be
  skipped with A or Start in every region, as on the PAL disc. It stays on in
  Speedrun mode (#322).
* **Carry counters** are blue over red again, as on the GameCube; the
  Onion-coloured look from Pikmin 2 is a setting, F1 > Gameplay > Pikmin 2
  Carry Colours.
* **Randomizer:** a ship part is no longer left on a Candypop Bud that cannot
  spawn (#328).
* **Stability:** fixes for a sound event write past its buffer (#329) and for
  several crashes found by compiler checks, and a disc read that could write
  past its buffer when a file's size could not be read.

## Pikmin 2

* **Mouse in the menus:** the title menu, Options, the pause menus, the file
  and New Game prompts, the Onion, the radar (wheel zoom and drag to pan),
  the Piklopedia and treasure hoard, the Bonuses, Challenge and 2-Player
  selects, the treasure appraisal and day-end results all respond to hover
  and clicks, with button plates for the mouse.
* **Keys:** Enter, Space and left click advance text and skip cutscenes, the
  number keys 1-4 work as D-pad shortcuts, and the **backtick** key opens the
  settings menu (#385).
* **Fixes:** no grey square around creatures wading in water, no dashed
  whistle rings, the far plane stays behind the camera when zooming out with
  the wheel, and the touch layout drops a duplicate charge button.
* **Custom characters:** their per-model caches are emptied on every area
  change, so long sessions no longer keep growing in memory.

## Map Maker

* **Terrain blocks:** ground, wall and water boxes that you stretch, raise and
  turn, also on top of an imported level. On an imported level the Water tool
  places a water block instead of covering the level with a square of terrain
  (#376).
* **Levels made in Blender:** import the collision, the visible mesh and the
  objects as separate files, aligned with the level automatically, and paint
  the game's ground materials onto the imported mesh (#376).
* **Mirrored map** can be turned off outside VS, which removes the copies of
  walls and paths that showed up in Solo and Co-op maps (#376).
* Non-UTF-8 asset paths no longer crash the editor (#326).

## Platforms

* **Android:** a Bluetooth DualShock 4 works as a controller instead of a
  keyboard (#213).
* **macOS:** Enter accepts menus on a laptop keyboard, Left Option opens the
  pause menu, and the window is centred after resizing.

## Thanks

Thanks to Kyle Nakamura (knakamura13) for the pull requests in this release.
