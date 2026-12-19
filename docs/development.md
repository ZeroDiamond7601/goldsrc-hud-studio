# Developing GoldSrc HUD Studio

[Back to the user guide](../README.md)

The desktop app and CLI share a C++20 library for model loading, QImage rendering, and export. Neither requires Python.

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

## Publish a release

The **Windows release** workflow builds and tests pushes to `main` and runs started from the Actions tab. Every successful build attaches the ZIP and checksum as workflow artifacts.

To publish from GitHub, set the version in `CMakeLists.txt` and commit it to `main`. Open **Actions → Windows release → Run workflow**, select `main`, and enter the matching tag, such as `v1.0.2`. After the tests and checksum pass, the workflow creates the tag on the built commit and publishes the ZIP, checksum, and release notes. Leave the tag field blank to build without publishing.

You can also publish by pushing a commit to `main` with the entire commit message `Publish Windows release`. This uses the version from the tested Windows ZIP. Other commit messages produce workflow artifacts only.

Pushing a matching Git tag also publishes a release.

```powershell
git tag v1.0.2
git push origin v1.0.2
```

The workflow requires the tag to match the executable version. The repository's built-in Actions token handles publishing.

### Automatic release notes

Every build previews the notes in the Actions run summary and includes `release-notes.md` in the workflow artifact. All three publishing methods use that same file for the public release description.

The generator reads non-merge commit titles since the highest earlier stable GitHub release tag in the build's history. This includes direct pushes and commits from merged branches. For squash merges, write the squash title for users.

- `feat: Add a custom ammo picker` appears under **New features**.
- `fix(preview): Keep labels sharp at 320 HUD size` appears under **Fixes**.
- Other titles appear under **Other changes**. Plain titles starting with `Add` or `Fix` are also recognized.
- Include `[skip notes]` in a housekeeping commit title to leave it out of the summary. The full changelog still links to the complete comparison.

The generator uses the commit wording directly. Write a short description of the visible change. Existing releases are left untouched.
