# GoldSrc HUD Studio

Turn a GoldSrc v10 `.mdl` into weapon selection icons for Half-Life, Counter-Strike 1.6, or a custom mod. Preview the idle, selected, and ammo icons at both HUD resolutions, then export a GoldSrc sprite and its weapon-list file.

**[Download for Windows x64](https://github.com/ZeroDiamond7601/goldsrc-hud-studio/releases/latest)** · [First export](#make-your-first-hud) · [Command line](#command-line) · [Build from source](docs/development.md)

![GoldSrc HUD Studio showing the angle and scale controls alongside a Counter-Strike rifle panel and 7.62 mm ammo icon](docs/studio.png)

## Run on Windows

1. Download the `win-x64.zip` asset from the [latest release](https://github.com/ZeroDiamond7601/goldsrc-hud-studio/releases/latest).
2. Extract the whole ZIP and launch **GoldSrcHudStudio.exe**. Keep the DLLs and plugin folders beside it.

The ZIP includes the desktop app and command-line tool. No Python installation is needed. If Windows reports a missing Visual C++ runtime, install the [Microsoft x64 Redistributable](https://aka.ms/vc14/vc_redist.x64.exe).

## Make your first HUD

1. **Open a model.** Drag a `.mdl` onto the window. A world model such as `w_ak47.mdl` is a good starting point. Keep any companion textures (`*T.mdl`) and numbered animation files beside it.
2. **Isolate the weapon.** In **Model**, choose a skin, bodygroup, sequence, and frame. For a first-person model, hide the hands or sleeves by part or texture.
3. **Frame the icon.** Start with the automatic angle in **View**. Adjust yaw, pitch, roll, or mirroring. **Overall** changes the icon size. The X, Y, and Z sliders change the model's proportions before rotation.
4. **Choose a style.** In **HUD**, set the preset, label, and optional ammo icon. Switch between **320 HUD** and **640 HUD** to check the crops decoded from the actual export sprite. Clear **Actual size** to zoom in.
5. **Export.** In **Export**, set the sprite name, weapon-list name, optional sprite subfolder, and destination. Click **Export bundle** once the preview is up to date. The app asks before overwriting files.

Use **Project → Save project** to keep your model, HUD, and export settings in a `.hudproj`. The project references the original files, so keep them together when moving it. **Recents** reopens both models and projects.

## Icon styles

| Preset | Appearance |
| --- | --- |
| **Counter-Strike Panel** (default) | Gold preview with a glowing selection panel and slanted bitmap lettering. |
| **Half-Life Panel** | Orange preview with upright lettering and corner brackets. |
| **Transparent Icon** | Weapon artwork without a panel or label. |

![The HUD tab with Half-Life Panel selected and enlarged idle, selected, and ammo previews for a .357 Magnum](docs/half-life.png)

Panel colors are preview tints. Your mod controls the in-game color of the additive sprite.

**Counter-Strike assets.** The app looks for CS 1.6 in your Steam libraries. You can also browse to your Half-Life, `cstrike`, or `sprites` folder under **HUD**. The app reads stock lettering and ammo icons from your installation and flags fallback characters beneath the preview. **Auto** matches recognized weapon names to stock ammo and uses a model silhouette otherwise. For a custom gun, you can choose a caliber manually.

## Install the exported files

For a sprite named `rifle`, a sprite subfolder named `custom`, and a weapon-list name of `weapon_rifle`, the export looks like this.

```text
hud-output/
├── rifle_idle.png
├── rifle_selected.png
├── rifle_ammo.png
└── sprites/
    ├── custom/
    │   └── rifle.spr
    └── weapon_rifle.txt
```

Copy the **sprites** folder into your mod directory, preserving the subfolder structure. Use the weapon-list name your mod expects. Back up any existing descriptor and carry over custom crosshair or `ammo2` rows before replacing it.

The PNGs are 170 × 45 for weapon icons and 24 × 24 for ammo. The 256 × 128 GoldSrc v2 sprite holds both HUD sizes. The optional TXT defines the `weapon`, `weapon_s`, and optional `ammo` crops for each size. [Valve SDK weapon HUD loader](https://github.com/ValveSoftware/halflife/blob/master/cl_dll/ammo.cpp)

> **Updating a HUD already distributed to players?** Give both the sprite and weapon list fresh names. The app writes the new sprite path into the TXT. Update your mod's `WeaponList` string to the new TXT basename and precache both new paths. If you use FastDL, upload both files at the same relative paths before changing maps.

## Command line

From PowerShell in the extracted release folder, replace the model path with yours.

```powershell
$model = 'C:\Games\Half-Life\cstrike\models\w_ak47.mdl'
.\goldsrc-hud.exe $model --inspect
.\goldsrc-hud.exe $model --output .\hud-output --preset classic --label RIFLE --sprite rifle --weapon-list weapon_rifle --sprite-path custom
.\goldsrc-hud.exe --help
```

The default is `--preset classic` for Counter-Strike Panel. Choose `--preset half-life` or `--preset transparent` for the other styles. Use `--inspect` to find zero-based indices for `--sequence`, `--frame`, `--skin`, `--bodygroup part:variant`, `--hide-part`, and `--hide-texture`. The CLI also accepts wildcard exclusions and the packed GoldSrc body value. Pass `--no-ammo` or `--no-list` to omit those exports. Pass `--overwrite` to explicitly approve replacing existing files.

See the [developer guide](docs/development.md) for Windows builds, tests, packaging, and GitHub Actions releases.
