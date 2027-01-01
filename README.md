[English](README.md) | [Português](README.pt-BR.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Deutsch](README.de.md) | [简体中文](README.zh-CN.md) | [العربية](README.ar.md)

# The Simpsons: Hit & Run — Android Mod Support 🍩

An Android port of *The Simpsons: Hit & Run* with native support for PC mods.

Springfield is open for business: install the universal APK, bring your own copy of the PC game, drop a mod into the `mods` folder, and select it in-game. No desktop launcher, injected DLL, or `Android/data` spelunking required.


Only the **universal APK** is published. It contains both `arm64-v8a` and `armeabi-v7a` libraries, so the same download works on modern 64-bit phones and older 32-bit devices.

## What this port does

PC mods were built for Windows and, in many cases, for features provided by Lucas' Mod Launcher. This project implements the important parts of that environment directly in the Android engine instead of trying to run Windows code on a phone.

Highlights include:

- **Mod folders and `.lmlm` archives** — place either one in the `mods` folder.
- **CustomFiles support** — loose-file overrides, path redirections, `AdditionalFiles`, and case-insensitive file lookup over the original `.rcf` archives.
- **Lua support** — `CustomFiles.lua`, mod settings, PathHandlers, generated files, and the scripting used by supported mods.
- **CustomText** — mission titles, briefings, objectives, popups, and failure messages come from the mod instead of leaking vanilla text into Springfield.
- **Custom audio and dialogue** — mod voices, car sounds, music, and Ogg Vorbis files load from the mod.
- **Custom shops and interiors** — mod sellers, shop conversations, interior centres, exit prompts, and restored player control after entering an interior.
- **3D phone-booth previews** — mod cars appear as proper 3D side profiles on the pedestal instead of empty black shells.
- **Custom limits** — supported limits such as the vehicle pool can be raised by the mod; long missions are no longer restricted to the old 25-stage ceiling.
- **Mission scripting** — additional objectives, conditions, checkpoints, triggers, and other commands used by PC mods.
- **Menu support** — mod frontends, static menu-camera backdrops, and `NoMainMenuCameraAnimations` are handled by the engine.
- **Rendering fixes** — environment reflections on car paint and material colours that stay correct in dark scenes. Mayor Quimby is yellow again, as nature intended.
- **Safe Frontend** — if a mod menu misbehaves, the game can use the complete original menu while keeping the rest of the mod active.
- **Diagnostic gamelog** — detailed logs for tracking down missing files, unknown script commands, mission stages, crashes, and other mod problems.

This is still an experimental port. It is tested with real mods on real hardware, but every mod is its own small traffic accident waiting to happen.

## Before you start

You need:

1. The universal APK from the latest release.
2. Your own copy of the PC version of *The Simpsons: Hit & Run*.
3. A mod folder or `.lmlm` file, if you want to play with mods.

No game assets are included in this repository or in the APK. You must provide the files from your own copy of the game.

## Installation

### 1. Install the APK

Download the universal APK from **Releases** and install it on your Android device.

### 2. Launch the game once

Open the game and grant the storage permission it requests.

### Why you do not need to touch `Android/data`

On newer Android versions, each app's private folder under `Android/data/` is locked down: file managers cannot freely browse or copy files into another app's folder there, which makes installing game files and mods painful. This port avoids that folder entirely.

Instead, it asks for the **All files access** permission (`MANAGE_EXTERNAL_STORAGE`). With that permission granted, the game reads and writes in a normal, visible folder in shared internal storage, `Internal storage/Simpsons Hit and Run/`, which any file manager can open. The game files, mods, configuration, saves and `gamelog.txt` all live there, so you can copy, replace and back them up like any other folder on the phone. No root, no computer and no digging through restricted `Android/data` folders are needed.

If you deny the permission, the game cannot reach that folder, so grant it before copying your game files.

The game creates this structure:

```text
/storage/emulated/0/Simpsons Hit and Run/
├── files/                    <- original PC game files
├── mods/                     <- mod folders and .lmlm files
└── Simpsons_configuration/
    └── Simpsons_configuration.txt
```

In most file managers, `/storage/emulated/0/` is simply shown as **Internal storage**, so look for:

```text
Internal storage/Simpsons Hit and Run/
```

### 3. Copy the original game files

Copy the assets from your PC copy into:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

This includes the `.rcf` archives and folders such as `movies/`, for example:

```text
files/
├── art.rcf
├── dialog.rcf
├── missions.rcf
├── music.rcf
├── scripts.rcf
├── sound.rcf
└── movies/
```

The exact set of files can vary by release and language. Copy the game data as it came from your PC installation.

### 4. Add a mod

Place a mod folder or `.lmlm` file in:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Examples:

```text
mods/
├── Cops in Springfield/
│   ├── Meta.ini
│   └── CustomFiles/
└── Some Law Enforcement Mod.lmlm
```

Do not bury the mod inside extra folders. For an extracted mod, its `Meta.ini` and `CustomFiles` should be directly inside the mod's own folder.

### 5. Select the mod in-game

1. Launch the game.
2. Open **Options → Mods**.
3. Select the mod you want to play.
4. Close and reopen the game.

The restart matters. Mods replace menus, scripts, missions, sounds, and other data while the game is loading, so the selected mod needs a fresh start to load completely.

Putting a mod in the `mods` folder does not activate it by itself. Select **None / Vanilla** in **Options → Mods** and restart when you want the original game again. Vanilla really means vanilla: no files are taken from the mod folders.

## Safe Frontend

Some mods replace the entire main menu. If a mod menu is broken, blank, or crashes before you can reach the options, enable Safe Frontend.

Open:

```text
/storage/emulated/0/Simpsons Hit and Run/Simpsons_configuration/Simpsons_configuration.txt
```

Set:

```ini
safe_frontend=true
```

Then restart the game.

With Safe Frontend enabled, the original menu is used as one coherent whole while the selected mod's gameplay remains active. Because the complete menu asset tree is bypassed, menu and HUD tweaks supplied through those assets are also bypassed.

Set it back to `false` and restart to use the mod's own menu again.

## Troubleshooting

### The game cannot find the original files

Check that the `.rcf` files are directly inside:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

They should not be inside another nested `files` folder.

### The mod does not appear in Options → Mods

Check that the mod folder or `.lmlm` file is directly inside:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

For an extracted mod, open its folder and confirm that `Meta.ini` is there. If you see another folder with the same mod name inside it, the mod was probably extracted one level too deep.

### The mod was selected, but nothing changed

Close the game completely and reopen it. Selecting a mod does not reload the menus, scripts, and missions that are already in memory.

### The menu is broken or the game closes immediately

Enable `safe_frontend=true` as described above and restart. If the game then reaches the original menu, the problem is in the mod's frontend assets or in frontend support that is not implemented yet.

### A mission behaves strangely or the game crashes

Enable the gamelog, reproduce the problem, and inspect:

```text
/storage/emulated/0/Simpsons Hit and Run/gamelog.txt
```

The gamelog can be enabled from the in-game options or by setting this in `Simpsons_configuration.txt`:

```ini
enable_gamelog=true
```

It records the active configuration, mission stages, missing files, unknown script commands, Lua errors, and crash information. When reporting a problem, include the gamelog from the same session, the mod name and version, and a short description of exactly where it happened. A screenshot or video of the moment helps more than a dramatic retelling from the Springfield police blotter.

## Limitations

Not every Lucas' Mod Launcher feature is implemented yet.

In particular:

- Windows DLLs and x86 memory hooks cannot run on Android. Their behaviour has to be reimplemented in the engine.
- Some hacks involving custom characters, traffic, trigger actions, animations, bonus missions, road behaviour, statistics, and additional internal limits are incomplete or not implemented.
- A mod may load and still fail later when a mission uses a feature the port does not support yet.
- Mods are not guaranteed to work merely because they work on PC. Compatibility improves as more real mods are tested and the missing engine features are implemented generally, rather than patched one mod at a time.

If a mod fails, the gamelog is the best place to start. It usually shows whether the problem is a missing file, an unknown command, an unsupported objective or condition, or a crash in the engine.

## Mods tested successfully

The current release was tested on device with:

- **Cops in Springfield** — missions, custom text and voices, shops, phone-booth previews, interiors, retry paths, and gameplay.
- **Some Law Enforcement** — custom menu, New Game loading, missions, dialogue, and gameplay.
- **Hell Inspector's Mod of Stupidity** — a full mission mod, played through on device, including its final mission, passengers, custom areas and retry paths. It can also run together with its soundtrack mod as a second active mod.
- **Skin mods in general** — character skin mods load and appear in-game as expected.

Other mods may work, especially if they use the same standard features, but they have not all been tested.

## Encrypted mods: why this port cannot run them

Some PC mods are distributed **encrypted**. Their authors use the protection offered by Donut Team's Lucas' Mod Launcher (called `EncryptionSupport`): the mod's files are scrambled, like a locked box, and only the official launcher on PC holds the key and the mechanism to open that box while the game runs.

This Android port does not have that key, and it will not try to break or bypass the encryption. That protection exists because the author chose it, and respecting it is part of respecting the author's work. Without the key, the port simply cannot read the mod's missions, scripts or assets — there is nothing inside the box it is allowed to open.

So when you select an encrypted mod, the port detects the encryption, shows a short warning, and returns that mod slot to Vanilla instead of crashing or looping on every launch. The other mod slot, if you use one, keeps working.

A real example: **Operation Think of the Children** is an encrypted mod, and it is refused in exactly this way.

What can you do?

- Use mods that are distributed without encryption — most mods are.
- If a mod you love is encrypted, ask its author whether they can publish an unencrypted version for other platforms. Only the author can decide that.

## Credits

- Original console ports for Nintendo Switch and PS Vita: [ZenoArrows/The-Simpsons-Hit-and-Run](https://github.com/ZenoArrows/The-Simpsons-Hit-and-Run)
- Android port foundation: [Carlox33/The-Simpsons-Hit-and-Run-Android](https://github.com/Carlox33/The-Simpsons-Hit-and-Run-Android)
- Native Android mod support, engine fixes, storage handling, and continued development: this repository.

Thanks also to the mod authors whose work exposes the missing pieces. Every broken mission in Springfield teaches the engine something new.

## Contributing

Testing, bug reports, and code contributions are welcome.

For a useful bug report, include:

- Device model and Android version
- APK version
- Mod name and version
- Whether Safe Frontend was enabled
- What you were doing when the problem happened
- `gamelog.txt` from the same session
- A screenshot or video, if possible

Please do not upload original game assets or copyrighted mod files unless you have the right to share them.
