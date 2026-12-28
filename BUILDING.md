# Building for Windows x64

English · [Русский](BUILDING.ru.md)

The verified environment uses MSVC 19.44, Qt 6.11.2 MSVC x64, CMake 3.31.6,
Ninja 1.12.1, JDK 17, and the Windows SDK. Required Qt modules include NetworkAuth, SVG, and ImageFormats.

## Local build

Open Developer PowerShell for VS 2022 (x64) and clone the repository.

```powershell
git clone --recurse-submodules https://github.com/bincews/svin-launcher.git
cd svin-launcher
```

Set `JAVA_HOME` to the JDK 17 directory and `CMAKE_PREFIX_PATH` to the Qt MSVC x64 directory.
CMake and Ninja must be on `PATH`.

```powershell
cmake --preset default -DVCPKG_HOST_TRIPLET=x64-windows -DVCPKG_TARGET_TRIPLET=x64-windows -DLauncher_BUILD_PLATFORM=svin-local-windows-x64
cmake --build --preset default --config Release
ctest --preset default --build-config Release --exclude-regex '^FileSystem$' --timeout 120
cmake --install build --config Release
cmake --install build --config Release --component portable
```

For r10, add `-DLauncher_SVIN_RELEASE=10` to the CMake configure command.
To set a separate revision number, add `-DLauncher_SVIN_REVISION=1`.
For a new release rN, set its release number and revision 0.
The archive `Svin-Launcher-Windows-x64-rN.zip`, or `Svin-Launcher-Windows-x64-rN.M.zip` for revision M,
must contain a `Svin-Launcher-Windows-x64` folder holding the installation files, including `svinlauncher_updater.exe`.
Attach all revisions of a release to the same GitHub release tagged `svin-rN`.

Before archiving a release, use Python 3.11 or newer to run
`python scripts/stamp-svin-package.py install` after adding all files to the installation folder.
The script writes a build identifier to `portable.txt` and prints the label to use for the GitHub archive asset.
When replacing an archive with the same version number, regenerate the label and set the uploaded ZIP asset's **Label** field to it.
After installing through the updater, Svin also records the downloaded archive's checksum.

The output is `install/svinlauncher.exe` with its dependencies alongside it.
Portable packages also need the DLLs from the installed Visual Studio's
`VC/Redist/MSVC/<version>/x64/Microsoft.VC143.CRT` directory.

FileSystem is excluded from the general test command because its symbolic-link tests require elevated permissions.

## GitHub Actions

Open **Actions → Build Svin Launcher for Windows → Run workflow**.
The artifact is named `Svin-Launcher-Windows-x64-portable`.
This build method has not yet been verified on GitHub.

<a id="ключи-сервисов"></a>

## Service keys

| Service | Local CMake option | GitHub setting |
| --- | --- | --- |
| CurseForge | `Launcher_CURSEFORGE_API_KEY` | Secret `LOCAL_CURSEFORGE_API_KEY` |
| Microsoft | `SVIN_MSA_CLIENT_ID` | Variable `LOCAL_MSA_CLIENT_ID` |

Both values are empty by default.

## Arch Linux

To build a package on GitHub, open **Actions → Build Svin Launcher for Arch Linux → Run workflow** and enter the release number. The tested package is available under Artifacts.

The x86-64 package uses system Qt libraries and supports Arch Linux and CachyOS.
To prepare a source bundle from a checkout with the libnbtplusplus submodule initialized, run
`python scripts/package-arch.py 10`. The archive is written next to the repository.

Copy it to a Linux filesystem and run the following commands as your normal user.

```bash
sudo pacman -S --needed base-devel
tar -xzf svinlauncher-arch-r10.tar.gz
cd svinlauncher-arch-r10
makepkg -si
```

The build checks the launcher version and LAN agent before installation.
Start Svin from the application menu or run `svinlauncher`. To upgrade, install a newer package with pacman.

### When Prism catalogs time out

If connections to `meta.prismlauncher.org` and `i18n.prismlauncher.org` time out but
`raw.githubusercontent.com` works, pass `-DLauncher_USE_PRISM_GITHUB=ON` to CMake.
For Arch packages, add the flag to the CMake invocation in `PKGBUILD`.
This fetches metadata and translations directly from the PrismLauncher repositories.
Custom mirror URLs still take precedence.
