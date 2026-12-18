<nav class="nav-bar">
  <a href="#features">Features</a>
  <a href="#get-amiberry">Install</a>
  <a href="#code-signing-policy">Signing</a>
  <a href="#documentation">Docs</a>
  <a href="#sponsors">Sponsors</a>
  <a href="#community">Community</a>
</nav>

<div class="hero">
  <img src="https://i2.wp.com/blitterstudio.com/wp-content/uploads/2020/01/Logo-v3-1.png?resize=768%2C543&ssl=1" alt="Amiberry Logo"/>

  <div class="hero-badges">
    <a href="https://github.com/BlitterStudio/amiberry/actions/workflows/c-cpp.yml">
      <img src="https://github.com/BlitterStudio/amiberry/actions/workflows/c-cpp.yml/badge.svg" alt="Build and release"/>
    </a>
    <a href="https://nightly.link/BlitterStudio/amiberry/workflows/c-cpp.yml/master">
      <img src="https://img.shields.io/badge/Dev%20Builds-nightly.link-orange" alt="Development Builds"/>
    </a>
    <a href="https://discord.gg/wWndKTGpGV">
      <img src="https://img.shields.io/badge/Discord-Chat-5865F2?logo=discord&logoColor=white" alt="Discord"/>
    </a>
    <a href="https://ko-fi.com/X8X4FHDY4">
      <img src="https://img.shields.io/badge/Ko--fi-Support-FF5E5B?logo=ko-fi&logoColor=white" alt="Ko-fi"/>
    </a>
  </div>

  <p class="hero-description">
    Built on the WinUAE core, Amiberry delivers full Amiga compatibility across ARM, x86, RISC-V, and LoongArch64 hardware.
    From a Raspberry Pi to a desktop workstation, from Linux to Android, FreeBSD to Haiku — the Amiga runs everywhere.
  </p>

  <div class="hero-cta">
    <a href="https://github.com/BlitterStudio/amiberry/releases/latest" class="btn-primary">Get Latest Release</a>
    <a href="https://github.com/BlitterStudio/amiberry/wiki" class="btn-secondary">Read the Wiki</a>
  </div>
</div>

<div class="highlight-grid">
  <div class="highlight-card">
    <div class="highlight-icon">⚡</div>
    <h3>Blazing Fast</h3>
    <p>Custom JIT compiler for ARM64 and x86-64 delivers maximum emulation speed</p>
  </div>
  <div class="highlight-card">
    <div class="highlight-icon">🎯</div>
    <h3>Highly Compatible</h3>
    <p>Industry-standard WinUAE emulation core with proven accuracy</p>
  </div>
  <div class="highlight-card">
    <div class="highlight-icon">🌍</div>
    <h3>Truly Multi-Platform</h3>
    <p>Linux, macOS, Windows, Android, FreeBSD, and Haiku on ARM, x86, and RISC-V</p>
  </div>
</div>

---

## Features

Everything you need for the ultimate Amiga experience.

<div class="feature-grid">
  <div class="feature-card">
    <div class="feature-icon">⚡</div>
    <div class="feature-content">
      <h4>JIT Compiler</h4>
      <p>Custom just-in-time compilation for ARM64 and x86-64 — maximum speed on modern hardware</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🎮</div>
    <div class="feature-content">
      <h4>WHDLoad Support</h4>
      <p>Launch WHDLoad titles directly with automatic configuration — no manual setup required</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🖼️</div>
    <div class="feature-content">
      <h4>Custom Bezels</h4>
      <p>Apply CRT monitor frames and overlay effects with full shader support</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🎛️</div>
    <div class="feature-content">
      <h4>RetroArch Ready</h4>
      <p>Seamless controller mapping for RetroArch setups out of the box</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🖥️</div>
    <div class="feature-content">
      <h4>Modern GUI</h4>
      <p>Clean, responsive interface navigable by mouse or gamepad</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">📂</div>
    <div class="feature-content">
      <h4>Drag &amp; Drop</h4>
      <p>Drop floppy images, hard files, and config files directly into the emulator</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🔄</div>
    <div class="feature-content">
      <h4>Auto-Update</h4>
      <p>Built-in update checker with SHA256-verified downloads</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">✨</div>
    <div class="feature-content">
      <h4>Shader Support</h4>
      <p>Built-in shaders plus support for external GLSL shaders for the perfect retro look</p>
    </div>
  </div>
</div>

---

## Get Amiberry

Choose your platform and start emulating in minutes.

<div class="platform-grid">
  <div class="platform-card linux">
    <h3>🐧 Linux</h3>
    <p>Install via the official package repository:</p>
    <pre><code>curl -fsSL https://packages.amiberry.com/install.sh | sudo sh
sudo apt install amiberry    # Debian, Ubuntu, Raspberry Pi OS
sudo dnf install amiberry    # Fedora, AlmaLinux/Rocky Linux/RHEL 10</code></pre>
    <p class="platform-alt">
      Also available via
      <a href="https://launchpad.net/~midwan-a/+archive/ubuntu/amiberry">PPA</a> ·
      <a href="https://copr.fedorainfracloud.org/coprs/midwan/amiberry/">COPR</a> ·
      <a href="https://flathub.org/apps/com.blitterstudio.amiberry">Flatpak</a> ·
      <a href="https://aur.archlinux.org/packages/amiberry">AUR</a> ·
      <a href="https://github.com/BlitterStudio/amiberry/releases/latest">.deb/.rpm</a>
    </p>
    <p class="platform-alt">
      <strong>AppImage:</strong> no installation needed. Download the <code>x86_64</code> or <code>aarch64</code> AppImage from <a href="https://github.com/BlitterStudio/amiberry/releases/latest">Releases</a>, make it executable with <code>chmod +x</code> and run it. Requires glibc 2.35 or newer; see the <a href="/linux-packages#appimage">AppImage guide</a>.
    </p>
  </div>

  <div class="platform-card macos">
    <h3>🍎 macOS</h3>
    <p>Install via Homebrew (Intel &amp; Apple Silicon):</p>
    <pre><code>brew install --cask amiberry</code></pre>
    <p class="platform-alt">
      Also available as a
      <a href="https://github.com/BlitterStudio/amiberry/releases/latest">.dmg download</a>
    </p>
  </div>

  <div class="platform-card windows">
    <h3>🪟 Windows</h3>
    <p>Download from <a href="https://github.com/BlitterStudio/amiberry/releases/latest">Releases</a>. Both <strong>x64</strong> and <strong>ARM64</strong> (Windows-on-ARM / Snapdragon&nbsp;X, Copilot+) builds are published:</p>
    <ul>
      <li><strong>Installer</strong> — run the <code>.exe</code> installer for a guided setup (pick the one matching your CPU)</li>
      <li><strong>Portable ZIP</strong> — extract the <code>*-portable.zip</code> archive and run <code>Amiberry.exe</code>; it already includes the <code>amiberry.portable</code> marker</li>
    </ul>
    <p class="platform-alt">
      Running ARM64 in a VM (VMware Fusion / Parallels / Hyper-V)?  Drop <code>opengl32.dll</code> from <a href="https://github.com/mmozeiko/build-mesa/releases"><code>mesa-llvmpipe-arm64</code></a> next to <code>Amiberry.exe</code> so the GUI can start — guest VMs typically lack an OpenGL ICD.
    </p>
    <p class="platform-alt">
      An <a href="#experimental-windows-11-native-ui">experimental Windows 11 WinUI 3 frontend</a> is available separately for x64 and ARM64. Default Windows releases still use Dear ImGui.
    </p>
  </div>

  <div class="platform-card android">
    <h3>🤖 Android</h3>
    <p>AArch64 &amp; x86_64 with full ARM64 JIT support for maximum performance.</p>
    <p>Currently in Closed Testing on Google Play for <a href="https://ko-fi.com/midwan">Ko-fi</a> members. Open Testing is planned after the next release, followed by a public paid release.</p>
    <p class="platform-alt">
      See the <a href="https://github.com/BlitterStudio/amiberry/wiki/Android">Android guide</a> for details, or the <a href="https://github.com/BlitterStudio/amiberry/wiki/Compile-from-source#android">build instructions</a> to build it yourself.
    </p>
  </div>
</div>

### Experimental Windows 11 native UI

The optional WinUI 3 frontend targets **Windows 11, build 22000 or newer**, on x64 and ARM64. It is experimental and disabled by default. [Windows native CI](https://github.com/BlitterStudio/amiberry/actions/workflows/windows-native.yml) provides separate unsigned artifacts; these do not replace the standard Windows releases or their CI.

Extract the complete portable package and run `Amiberry.exe`. Keep `native-ui/` beside it: this contains `Amiberry.Windows.exe` and its self-contained **.NET 10 and Windows App SDK runtimes**. No separate runtime installation is needed. The core launches and connects the frontend; do not launch the frontend directly. Portable packages keep writable data beside the emulator using `amiberry.portable`, as usual.

To build, use Windows 11 with **.NET SDK 10** on `PATH`, plus the existing Windows llvm-mingw, vcpkg, CMake and Ninja setup (`LLVM_MINGW_ROOT` and `VCPKG_ROOT`):

```powershell
cmake --preset windows-native-release
cmake --build --preset windows-native-release
cmake --install out/build/windows-native-release --prefix out/install/windows-native-release
```

For ARM64, substitute `windows-arm64-native-release`. Debug presets are `windows-native-debug` and `windows-arm64-native-debug`. These inherit the existing Windows presets and set `AMIBERRY_NATIVE_WINDOWS_UI=ON`. The Windows-only option defaults to `OFF`; enabling it excludes ImGui and requires `USE_VULKAN=OFF` (the default). The normal presets and releases remain unchanged.

The UI project is `windows/Amiberry.Windows/Amiberry.Windows.csproj`. CMake publishes it for the core's architecture (`win-x64` or `win-arm64`) to `out/build/<preset>/native-ui/`. Run `out/build/<preset>/Amiberry.exe` for development, or `out/install/<preset>/Amiberry.exe` after installation; the complete UI directory is copied with the core. Use separate build directories for native and default frontends.

---

## Code Signing Policy

Windows release binaries are signed with a Certum open source code signing certificate. See the [Code signing policy](/code-signing-policy) for signing scope, roles, and privacy notes.

---

## Documentation

Guides, tutorials, and references to help you get the most out of Amiberry.

<div class="resource-grid">
  <a href="https://github.com/BlitterStudio/amiberry/wiki/Quick-start-guide" class="resource-link">
    <span class="resource-icon">🚀</span>
    Getting Started
  </a>
  <a href="/linux-packages" class="resource-link">
    <span class="resource-icon">🐧</span>
    Linux Packages &amp; AppImage
  </a>
  <a href="https://github.com/BlitterStudio/amiberry/wiki" class="resource-link">
    <span class="resource-icon">📘</span>
    Full Wiki
  </a>
  <a href="https://github.com/BlitterStudio/amiberry/wiki/Compile-from-source" class="resource-link">
    <span class="resource-icon">🔨</span>
    Build from Source
  </a>
  <a href="/plugin-locations" class="resource-link">
    <span class="resource-icon">PLG</span>
    Plugin Locations
  </a>
  <a href="/ppc-qemu-plugin" class="resource-link">
    <span class="resource-icon">PPC</span>
    QEMU-UAE PPC Plugin
  </a>
  <a href="/zz9000" class="resource-link">
    <span class="resource-icon">RTG</span>
    ZZ9000 Emulation
  </a>
  <a href="/ipc" class="resource-link">
    <span class="resource-icon">IPC</span>
    IPC Controller Interface
  </a>
  <a href="/gdb-debugging" class="resource-link">
    <span class="resource-icon">GDB</span>
    GDB Remote Debugging
  </a>
  <a href="https://github.com/BlitterStudio/amiberry/wiki/Troubleshooting" class="resource-link">
    <span class="resource-icon">🔍</span>
    Troubleshooting
  </a>
</div>

---

## Sponsors

Amiberry is free and open source. Corporate sponsors help keep development sustainable.

<div class="sponsor-tiers">
  <div class="sponsor-tier">
    <div class="tier-header certified">
      <span class="tier-badge">🥇</span>
      <h3>Certified Partners</h3>
      <p class="tier-price">€300/mo</p>
    </div>
    <p class="tier-description">Logo on website + README, early access, priority support, "Amiberry Certified Partner" badge for your product and marketing.</p>
    <div class="sponsor-slots">
      <a href="https://ko-fi.com/midwan" class="sponsor-badge">
        <img src="/assets/badges/badge-certified-partner.svg" alt="Become a Certified Partner"/>
      </a>
    </div>
  </div>

  <div class="sponsor-tier">
    <div class="tier-header partner">
      <span class="tier-badge">🥈</span>
      <h3>Partners</h3>
      <p class="tier-price">€150/mo</p>
    </div>
    <p class="tier-description">Logo on website + README, early release access, priority issue responses.</p>
    <div class="sponsor-slots">
      <a href="https://ko-fi.com/midwan" class="sponsor-badge">
        <img src="/assets/badges/badge-partner.svg" alt="Become a Partner"/>
      </a>
    </div>
  </div>

  <div class="sponsor-tier">
    <div class="tier-header supporter">
      <span class="tier-badge">🥉</span>
      <h3>Supporters</h3>
      <p class="tier-price">€50/mo</p>
    </div>
    <p class="tier-description">Named on website, listed in release notes.</p>
    <ul class="sponsor-names">
      <li><a href="https://lame.team/" target="_blank" rel="noopener">Lame</a></li>
    </ul>
    <div class="sponsor-slots">
      <a href="https://ko-fi.com/midwan" class="sponsor-badge">
        <img src="/assets/badges/badge-supporter.svg" alt="Become a Supporter"/>
      </a>
    </div>
  </div>
</div>

<div class="sponsor-cta">
  <a href="https://ko-fi.com/midwan" class="btn-primary">Become a Sponsor</a>
  <p class="sponsor-cta-note">Using Amiberry in a commercial product? <a href="mailto:midwan@gmail.com">Contact us</a> for custom arrangements.</p>
</div>

---

## Community

Join the conversation, get help, and contribute to the project.

<div class="community-links">
  <a href="https://discord.gg/wWndKTGpGV">
    <img src="https://img.shields.io/badge/Discord-Join%20Chat-5865F2?style=for-the-badge&logo=discord&logoColor=white" alt="Discord"/>
  </a>
  <a href="https://mastodon.social/@midwan">
    <img src="https://img.shields.io/badge/Mastodon-Follow-6364FF?style=for-the-badge&logo=mastodon&logoColor=white" alt="Mastodon"/>
  </a>
  <a href="https://ko-fi.com/X8X4FHDY4">
    <img src="https://img.shields.io/badge/Ko--fi-Support-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white" alt="Ko-fi"/>
  </a>
</div>

### Contributing

Contributions are welcome — bug reports, feature suggestions, and pull requests all help make Amiberry better.

1. Fork the repository
2. Create your feature branch: `git checkout -b feature/my-feature`
3. Commit your changes: `git commit -m 'Add my feature'`
4. Push to the branch: `git push origin feature/my-feature`
5. Open a Pull Request

---

<div class="site-footer">
  <div class="sponsor-section">
    <p class="sponsor-label">Supported by</p>
    <a href="https://jb.gg/OpenSourceSupport">
      <img src="https://resources.jetbrains.com/storage/products/company/brand/logos/jetbrains.svg" alt="JetBrains" width="100"/>
    </a>
  </div>
  <p class="footer-meta">
    Licensed under <a href="https://github.com/BlitterStudio/amiberry/blob/master/LICENSE">GPLv3</a>
  </p>
</div>
