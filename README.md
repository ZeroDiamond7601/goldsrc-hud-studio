# GoldSrc HUD Studio

Generate weapon HUD icons from GoldSrc Studio v10 models. The Windows desktop app and CLI use the same C++20 library for model loading, QImage rendering, and export. Neither build nor runtime requires Python.

## Run the Windows release

Download the Windows x64 ZIP and open `GoldSrcHudStudio.exe` from the extracted folder. Keep the DLLs and plugin folders beside it. The same folder includes `goldsrc-hud.exe` for command-line use. If Windows reports a missing Visual C++ runtime, install the x64 redistributable. [Latest release](https://github.com/ZeroDiamond7601/goldsrc-hud-studio/releases/latest) · [Microsoft Visual C++ Redistributable](https://aka.ms/vc14/vc_redist.x64.exe)

## Build and run on Windows

Install Visual Studio with **Desktop development with C++**, CMake 3.21 or later, and a matching x64 MSVC build of Qt 6.5 or later. Run these commands from a Developer PowerShell in the project folder. Adjust the Qt path to match your installation.

```powershell
$qt = 'C:\Qt\6.8.3\msvc2022_64'
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_PREFIX_PATH=$qt"
cmake --build build --config Release --parallel
$env:Path = "$qt\bin;$env:Path"
.\build\Release\GoldSrcHudStudio.exe
.\build\Release\goldsrc-hud.exe --help
```

For Visual Studio 2026, use a CMake version that provides the `Visual Studio 18 2026` generator and select that generator on the configure line.

To run the executables outside your development environment, install them to a common folder and deploy Qt with `windeployqt`. Keep that folder together and install the Microsoft Visual C++ x64 Redistributable on the target machine. [Qt Windows deployment guide](https://doc.qt.io/qt-6/windows-deployment.html#the-windows-deployment-tool)

```powershell
pwsh -File scripts/package-windows.ps1 -BuildDirectory build -QtRoot $qt
```

The packaging script uses PowerShell 7.4 or later and Qt 6.8.3. It writes a ZIP and SHA-256 checksum to `dist`.

## Publish a release

The **Windows release** workflow builds and tests pushes to `main` and runs started from the Actions tab. Every successful build attaches the ZIP and checksum as workflow artifacts.

To publish from GitHub, set the version in `CMakeLists.txt` and commit it to `main`. Open **Actions → Windows release → Run workflow**, select `main`, and enter the matching tag, such as `v1.0.1`. After the tests and checksum pass, the workflow creates the tag on the built commit and publishes the ZIP and checksum with GitHub-generated notes. Leave the tag field blank to build without publishing.

You can also publish by pushing a commit to `main` with the entire commit message `Publish Windows release`. This uses the version from the tested Windows ZIP. Other commit messages produce workflow artifacts only.

Pushing a matching Git tag also publishes a release.

```powershell
git tag v1.0.1
git push origin v1.0.1
```

The workflow requires the tag to match the executable version. The repository's built-in Actions token handles publishing.

## Make a HUD bundle

1. Open a `.mdl` with **Open model** or drag it from File Explorer onto the window. Use **Recents** to reopen a previously loaded model, even after restarting the app. Keep its texture companion, typically `<model>T.mdl`, and any numbered animation groups beside it. The chosen sequence determines which animation group is read. For blended sequences, the renderer uses the first blend.
2. In **Model**, choose the skin, sequence, frame, and visible meshes. In **View**, use the yaw, pitch, and roll sliders or enter exact angles. Moving either automatic angle switches it to manual. **Overall** scales the artwork, while the X, Y, and Z sliders scale the model's own axes before rotation. The scales combine, and the panel reports when it has to fit oversized artwork into the available space. The preview updates as you drag.
3. In **HUD**, choose **Counter-Strike Panel** (the default), **Half-Life Panel**, or **Transparent Icon**. Counter-Strike Panel uses bitmap lettering from your local CS 1.6 install and identifies fallback characters. Half-Life Panel uses upright lettering, square brackets, and an orange preview tint. Both panels fit labels to their 154-pixel text area. **Auto** selects stock Counter-Strike 1.6 ammo for recognized gun names and uses a model silhouette for unmatched models. To use a stock caliber on a custom gun, select it in the ammo source picker. The app searches Steam libraries, or you can choose your Half-Life, `cstrike`, or `sprites` folder.
4. In **Export**, set your sprite and weapon-list basenames, an optional sprite subfolder, and the destination. Export becomes available when the preview is current and a destination is set. Existing bundle files require explicit confirmation.

Use **Project → Save project** to store a `.hudproj` with all model settings, HUD styling, ammo, and export settings. **Open** and **Recents** reopen projects. Project files reference the model and any companion assets on disk. Move those files with the project to preserve relative paths.

**Sprite preview** shows the idle, selected, and ammo crops decoded from the same `.spr` bytes used for export. Switch between **320 HUD** and **640 HUD**. Turn off **Actual size** to enlarge the crops for inspection.

The bundle contains 170 × 45 idle and selected PNGs and an optional 24 × 24 ammo PNG. It also contains a single-frame 256 × 128 additive GoldSrc v2 atlas at `sprites/<subfolder>/<sprite>.spr`. The optional descriptor at `sprites/<weapon-list>.txt` points to the atlas and defines 320 and 640 crops for `weapon`, `weapon_s`, and, if enabled, `ammo`. Use the weapon-list basename expected by your mod and carry over any mod-specific crosshair or ammo2 rows from its current descriptor when needed. Copy the generated `sprites` tree into the mod folder. [Valve SDK weapon HUD loader](https://github.com/ValveSoftware/halflife/blob/master/cl_dll/ammo.cpp)

For an update to a distributed HUD, choose a fresh **Sprite name** and **Weapon-list name**. The exported TXT uses the new sprite name in its crop rows. Update the mod's `WeaponList` string to the new TXT basename and point the server's precache entries at both new paths. If the server uses FastDL, publish both files at their matching relative paths before loading the updated plugin on a new map. [Valve SDK weapon HUD loader](https://github.com/ValveSoftware/halflife/blob/master/cl_dll/ammo.cpp)

## CLI examples

```powershell
.\goldsrc-hud.exe 'C:\path\to\v_model.mdl' --inspect
.\goldsrc-hud.exe 'C:\path\to\v_model.mdl' --output .\hud-output --preset classic --size 80 --scale-z 90 --ammo-source 762 --label 'CUSTOM' --sprite custom --weapon-list weapon_custom --sprite-path custom/weapons --omit-part '*hand*'
```

The default is `--preset classic` for Counter-Strike Panel. Choose `--preset half-life` or `--preset transparent` for the other styles. Use `--inspect` to find zero-based indices for `--sequence`, `--frame`, `--skin`, `--bodygroup part:variant`, `--hide-part`, and `--hide-texture`. The CLI also accepts wildcard exclusions and the packed GoldSrc body value. Pass `--no-ammo` or `--no-list` to omit those exports. Pass `--overwrite` to explicitly approve replacing existing files.

## Verification

```powershell
$env:Path = "$qt\bin;$env:Path"
ctest --test-dir build -C Release --output-on-failure -V
```

The suite generates its own fixtures for malformed-file rejection, external textures and animations, sprite crop boundaries, stale preview gating, overwrite confirmation, and byte-for-byte GUI/CLI export parity. To also test installed game assets, point `HUD_TEST_GOLDSRC` to your Half-Life directory and rerun CTest.

```powershell
$env:HUD_TEST_GOLDSRC = "${env:ProgramFiles(x86)}\Steam\steamapps\common\Half-Life"
ctest --test-dir build -C Release --output-on-failure -V
```

The installed-asset checks use Counter-Strike's `w_ak47.mdl` and `v_ak47.mdl`, Half-Life's `hgrunt.mdl` with its external textures and animation groups, and the local Counter-Strike lettering atlases.
