# Amiberry

[![Build and release](https://github.com/BlitterStudio/amiberry/actions/workflows/c-cpp.yml/badge.svg)](https://github.com/BlitterStudio/amiberry/actions/workflows/c-cpp.yml)
[![Development Builds](https://img.shields.io/badge/Dev%20Builds-nightly.link-orange)](https://nightly.link/BlitterStudio/amiberry/workflows/c-cpp.yml/master)
[![macOS builds](https://github.com/BlitterStudio/amiberry/actions/workflows/macos.yml/badge.svg)](https://github.com/BlitterStudio/amiberry/actions/workflows/macos.yml)
[![macOS Development Builds](https://img.shields.io/badge/macOS%20Dev%20Builds-nightly.link-orange)](https://nightly.link/BlitterStudio/amiberry/workflows/macos.yml/master)
[![Discord](https://img.shields.io/badge/Discord-Chat-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWndKTGpGV)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/X8X4FHDY4)

**Optimized Amiga emulator for Linux, macOS, Windows, Android, iOS, FreeBSD and Haiku.**

Amiberry is based on the WinUAE emulation core. It runs on 64-bit ARM, x86-64, RISC-V and LoongArch64 hosts, from a Raspberry Pi to a desktop workstation, and has its own JIT compilers for ARM64 and x86-64. 32-bit hosts are not supported.

## Sponsors

Thank you to the companies and individuals who support Amiberry development.

### Certified Partners

[![Certified Partner](https://amiberry.com/assets/badges/badge-certified-partner.svg)](https://ko-fi.com/midwan)

### Partners

[![Partner](https://amiberry.com/assets/badges/badge-partner.svg)](https://ko-fi.com/midwan)

### Supporters

[![Supporter](https://amiberry.com/assets/badges/badge-supporter.svg)](https://ko-fi.com/midwan)

> **[View full sponsor details on amiberry.com](https://amiberry.com#sponsors)**

---

## Commercial use and sponsorship

Amiberry is free and open source under the [GPL v3 license](LICENSE).
You are welcome to use, modify, and redistribute it under those terms.

**If you are shipping a commercial product, paid subscription service, or
hardware bundle that includes Amiberry**, we ask that you support the project
financially. One developer maintains Amiberry, and the features and platforms
your product depends on exist because of community and corporate support.

### Corporate sponsorship tiers

| Tier | Monthly | Benefits |
|------|---------|----------|
| Supporter | €50/mo | Named on website, listed in release notes |
| Partner | €150/mo | Logo on website and README, early release access, priority issue responses |
| Certified Partner | €300/mo | Everything above, plus an "Amiberry Certified Partner" badge for your product and marketing |

[Become a corporate sponsor on Ko-fi](https://ko-fi.com/midwan).
For other arrangements, email **midwan@gmail.com**.

*Individual supporters keep this project alive too, and
[any contribution is appreciated](https://ko-fi.com/midwan).*

> **[Visit amiberry.com](https://amiberry.com)** for the full documentation site.

![Custom shaders and bezel overlays](docs/resources/screenshots/shader-bezel-showcase-1.jpg)
![CRT shader with monitor bezel](docs/resources/screenshots/shader-bezel-showcase-2.jpg)

## Features

- **JIT compiler** for ARM64 and x86-64 hosts. On multi-core hosts, 68020-68060 configurations at the fastest CPU speed run the Amiga CPU on its own thread.
- **WHDLoad:** start a WHDLoad archive directly; the game database supplies the hardware settings.
- **Bezels and shaders:** CRT monitor frames, overlays and GLSL shaders.
- **Interface:** Dear ImGui on the desktop, usable with a mouse or a gamepad. Android and iOS have native apps, and Windows 11 has an [experimental native interface](https://github.com/BlitterStudio/amiberry/wiki/Windows-Native-UI).
- **Drag and drop** of floppy images, hard files and configuration files.
- **Update checker** that verifies downloads by SHA-256.
- **RetroArch:** controller mappings from RetroArch configuration files, and a libretro core.

## Install

### Linux

```bash
curl -fsSL https://packages.amiberry.com/install.sh | sudo sh
sudo apt install amiberry    # Debian, Ubuntu, Raspberry Pi OS
sudo dnf install amiberry    # Fedora, AlmaLinux/Rocky Linux/RHEL 10
```

See the [Linux package guide](https://amiberry.com/linux-packages) for supported releases and manual setup.

Also available from [PPA](https://launchpad.net/~midwan-a/+archive/ubuntu/amiberry) · [COPR](https://copr.fedorainfracloud.org/coprs/midwan/amiberry/) · [Flatpak](https://flathub.org/apps/com.blitterstudio.amiberry) · [AUR](https://aur.archlinux.org/packages/amiberry) · [.deb/.rpm](https://github.com/BlitterStudio/amiberry/releases/latest).

**AppImage (no installation):** each release includes `Amiberry-<version>-x86_64.AppImage` for Intel/AMD and `Amiberry-<version>-aarch64.AppImage` for 64-bit ARM. Download the one for your CPU from [Releases](https://github.com/BlitterStudio/amiberry/releases/latest), then:

```bash
chmod +x Amiberry-<version>-x86_64.AppImage
./Amiberry-<version>-x86_64.AppImage
```

The AppImage needs glibc 2.35 or newer (Ubuntu 22.04 or later). See the [AppImage guide](https://amiberry.com/linux-packages#appimage) for running without FUSE, keeping data beside the image, and updates.

### macOS

```bash
brew install --cask amiberry
```

### Windows

Download the [installer or portable ZIP](https://github.com/BlitterStudio/amiberry/releases/latest) for x64 or ARM64 (Snapdragon X and other Windows on ARM PCs). The portable ZIP includes the `amiberry.portable` marker, so settings and other writable files stay next to `Amiberry.exe`.

> **Windows ARM64 in a VM (VMware Fusion, Parallels, Hyper-V):** these guests usually have no OpenGL driver, so Amiberry fails to start. Put Mesa3D's `opengl32.dll` (`mesa-llvmpipe-arm64` from [mmozeiko/build-mesa](https://github.com/mmozeiko/build-mesa/releases)) next to `Amiberry.exe` for software OpenGL 3.3. Windows on ARM hardware does not need this.

**Windows 11 native interface (experimental):** a WinUI 3 interface for x64 and ARM64 is built as separate, unsigned test packages by the [Windows native CI workflow](https://github.com/BlitterStudio/amiberry/actions/workflows/windows-native.yml). Release downloads keep the Dear ImGui interface. See [Windows Native UI](https://github.com/BlitterStudio/amiberry/wiki/Windows-Native-UI).

### Android

The Android app is in closed testing on [Google Play](https://play.google.com/store/apps/details?id=com.blitterstudio.amiberry) for [Ko-fi](https://ko-fi.com/midwan) members, who receive a 100% discount code that also covers the final release. Open testing follows the next release, then a paid public release. Builds are for AArch64 (with the ARM64 JIT) and x86_64. See the [Android wiki page](https://github.com/BlitterStudio/amiberry/wiki/Android).

### iPhone and iPad

The iPhone and iPad app is in testing on TestFlight, available only to monthly [Ko-fi](https://ko-fi.com/midwan) members. It will be published on the App Store once it is ready.

### FreeBSD

Install from the FreeBSD package repository:

```bash
pkg install amiberry
```

Each Amiberry release also ships packages for FreeBSD 14 and 15 (amd64 and aarch64) on the [releases page](https://github.com/BlitterStudio/amiberry/releases/latest), which can be newer than the ports tree. Download the one matching your FreeBSD version and CPU, then install it with `pkg install`, which fetches the dependencies from your configured repository:

```bash
pkg install ./amiberry-v8.6.2-freebsd15-amd64.pkg
```

These packages are built against the `quarterly` package branch, which is the default on FreeBSD. If your system uses `latest`, a dependency may have moved to a newer library version; use the ports package in that case.

To build it from the ports tree instead:

```bash
git clone --depth 1 https://github.com/freebsd/freebsd-ports /usr/ports
cd /usr/ports/emulators/amiberry
make install
```

### Haiku

Each release ships a Haiku (R1/beta) package for 64-bit x86 on the [releases page](https://github.com/BlitterStudio/amiberry/releases/latest). Download the `.hpkg` and install it with `pkgman`, which pulls the dependencies in from HaikuPorts, or double-click the downloaded file:

```bash
pkgman install ./amiberry-v8.6.2-haiku-x86_64.hpkg
```

The package installs the binary into `/boot/system/bin`, its data into `/boot/system/data/amiberry`, and a Deskbar entry under Applications. Its dependencies (SDL3, FFmpeg and others) come from HaikuPorts. HaikuPorts has no Amiberry recipe, so the release package is the only supported way to install it.

## Code signing

Windows release binaries are signed with a Certum open source code signing certificate. See the [Code signing policy](https://amiberry.com/code-signing-policy) for signing scope, roles, and privacy notes.

## Documentation

- [Quick start guide](https://github.com/BlitterStudio/amiberry/wiki/Quick-start-guide)
- [Wiki](https://github.com/BlitterStudio/amiberry/wiki) with the full documentation
- [Compile from source](https://github.com/BlitterStudio/amiberry/wiki/Compile-from-source)
- [Troubleshooting](https://github.com/BlitterStudio/amiberry/wiki/Troubleshooting)

### RetroArch

For CD32 games, select **CD32 Pad** under **Quick Menu → Controls** for the
controller on the Amiga joystick port (normally RetroArch Port 1).
A `.uae` configuration also loads as content: set `cdimage0` to mount a disc
and `joyport1mode=cd32joy` for a CD32 pad on the joystick port. Selecting
**Joystick** in RetroArch gives a standard joystick instead.
See the [Libretro Core](https://github.com/BlitterStudio/amiberry/wiki/Libretro-Core) page for the core options.

## Building from source

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

The [build guide](https://github.com/BlitterStudio/amiberry/wiki/Compile-from-source) lists the dependencies for each platform and the build options, such as `USE_FFMPEG`, `USE_WEBP` and `USE_ZZ9000_CRYPTO`. Building the Windows 11 native interface is described on the [Windows Native UI](https://github.com/BlitterStudio/amiberry/wiki/Windows-Native-UI) page.

## Contributing

Bug reports, feature suggestions and pull requests are welcome. See [CONTRIBUTING.md](.github/CONTRIBUTING.md) for the workflow and the regression checks to run.

## Community

[![Discord](https://img.shields.io/badge/Discord-Join%20Chat-5865F2?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/wWndKTGpGV)
[![Mastodon](https://img.shields.io/badge/Mastodon-Follow-6364FF?style=for-the-badge&logo=mastodon&logoColor=white)](https://mastodon.social/@midwan)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/X8X4FHDY4)

## License

Amiberry is licensed under the [GNU General Public License v3.0](LICENSE).
The copyright holders named in an
[additional permission under GPLv3 section 7](packaging/licences/texts/GPL-3.0-AppStore-permission.txt)
allow their code to be distributed through Apple's App Store.

---

Supported by [JetBrains](https://jb.gg/OpenSourceSupport).
