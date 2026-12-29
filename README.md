# Hide the Bible If God Watchin

A controller mod for the game's story mode. The game keeps score of your morality: violence takes points away, good deeds add them. This mod lets you switch the penalties off for a while, without leaving the couch.

## How to use it

1. Pause the game.
2. Click **both analogue sticks** (L3 + R3) together.

| The controller | What it means |
| --- | --- |
| One long buzz | The Bible is hidden: penalties are ignored |
| Two short buzzes | The Bible is back out: penalties count again |

A message over the pause menu says the same and stays until you resume. If it can't be shown, a short hint appears after resuming instead. Do it again to switch back. Closing the game also switches it back: every session starts with penalties on.

While it is on:

- Anything that would lower either character's morality is ignored, breaking points included.
- Good deeds still raise it.
- What you lost before switching it on stays lost.
- Loading a save doesn't switch it off, and loads that save's own morality.

The game saves your morality as usual, so points you didn't lose stay with you. The mod itself writes nothing to your save.

### Custom missions

While a custom mission is on, penalties are off by themselves, and count again a few seconds after it ends. There is no buzz and no message; `vise.log` says when it starts and ends, and how many penalties were ignored. The switch on the sticks works as before.

A mission mod says that its mission is on through VISE's events, about once a second:

```luau
vise.events.emit("sm.mission_on", { owner = "my mission", on = true }) -- and once with on = false at the end
```

## What you need

- Version **1.0.2.1** of the game, running on [VODKA](https://github.com/skuza-oss/vodka). On any other version the mod stays off and says so in `vise.log`.
- [VISE](https://github.com/letilav0/VISE) 0.9.8 or newer, installed beside `vodka.exe`.
- An Xbox controller, or one that shows up as one (XInput).

### Sounds

To hear a sound on each switch, make a folder named `HideTheBible` beside `HideTheBible.asi` and put two files in it:

- `on.wav` plays when penalties go off
- `off.wav` plays when they come back

Use 16-bit PCM WAV files. Either one can be left out. The game's volume sliders don't change them. The mod comes without sounds: bring your own.

## If nothing happens

Look for `hide-the-bible:` in `vise.log` after resuming. `saw a pause` means the mod noticed the pause menu; `controllers 0` on that line means it found no XInput controller, and `toggles 0` that it saw no click of both sticks.

## Install

Copy `HideTheBible.asi` into the `plugins` folder beside `vodka.exe`, then start the game. `vise.log` has the line `hide-the-bible: ready` once it runs. To remove the mod, delete the file.

On Linux, Proton has to load VISE: start with `WINEDLLOVERRIDES=xinput1_4=n,b`.

Other mods that lower morality on purpose, such as a trainer, are ignored too while the Bible is hidden.

## Build

On Linux with CMake and MinGW-w64. The tests of the mod itself run through Wine.

```bash
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw.cmake
cmake --build build
WINEDLLOVERRIDES=xinput1_4=n ctest --test-dir build --output-on-failure
```

Without the toolchain file, CMake builds only the unit tests of the rules (`src/logic.hpp`). VISE's two plugin headers are downloaded at configure time and checked by hash.

## How it works

Pausing stops the game's scripts, and script mods with them, so the mod reads the controller on its own thread, and only while the game says it is paused or its pause menu is on screen.

Every morality change earned in play goes through one function of the game. The mod hooks it and drops the negative changes. It also hooks the two functions scripts use to set the score and the breaking points directly, and drops a lower score or a higher count. Before it hooks anything it compares the code at each place with what version 1.0.2.1 has there.

## Credits

- [VISE](https://github.com/letilav0/VISE) by letilav0 and contributors: the plugin host and its hooks.
- *No Honor* by noburu, and the community's native function research: how the game stores morality.

[MIT licence](LICENSE). This repository holds no game files, and the project is not affiliated with the game's developer or publisher.
