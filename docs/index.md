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
    <a href="https://github.com/BlitterStudio/amiberry/actions/workflows/macos.yml">
      <img src="https://github.com/BlitterStudio/amiberry/actions/workflows/macos.yml/badge.svg" alt="macOS builds"/>
    </a>
    <a href="https://nightly.link/BlitterStudio/amiberry/workflows/macos.yml/master">
      <img src="https://img.shields.io/badge/macOS%20Dev%20Builds-nightly.link-orange" alt="macOS Development Builds"/>
    </a>
    <a href="https://discord.gg/wWndKTGpGV">
      <img src="https://img.shields.io/badge/Discord-Chat-5865F2?logo=discord&logoColor=white" alt="Discord"/>
    </a>
    <a href="https://ko-fi.com/X8X4FHDY4">
      <img src="https://img.shields.io/badge/Ko--fi-Support-FF5E5B?logo=ko-fi&logoColor=white" alt="Ko-fi"/>
    </a>
  </div>

  <p class="hero-description">
    Amiberry is an Amiga emulator based on the WinUAE emulation core. It runs on 64-bit ARM, x86-64, RISC-V and LoongArch64 hosts, from a Raspberry Pi to a desktop workstation,
    on Linux, macOS, Windows, Android, iOS, FreeBSD and Haiku.
  </p>

  <div class="hero-cta">
    <a href="https://github.com/BlitterStudio/amiberry/releases/latest" class="btn-primary">Get Latest Release</a>
    <a href="https://github.com/BlitterStudio/amiberry/wiki" class="btn-secondary">Read the Wiki</a>
  </div>
</div>

<div class="highlight-grid">
  <div class="highlight-card">
    <div class="highlight-icon">⚡</div>
    <h3>Fast</h3>
    <p>JIT compilers for ARM64 and x86-64 hosts</p>
  </div>
  <div class="highlight-card">
    <div class="highlight-icon">🎯</div>
    <h3>Compatible</h3>
    <p>Based on the WinUAE emulation core</p>
  </div>
  <div class="highlight-card">
    <div class="highlight-icon">🌍</div>
    <h3>Multi-Platform</h3>
    <p>Linux, macOS, Windows, Android, iOS, FreeBSD and Haiku on 64-bit hosts</p>
  </div>
</div>

---

## Features

<div class="feature-grid">
  <div class="feature-card">
    <div class="feature-icon">⚡</div>
    <div class="feature-content">
      <h4>JIT Compiler</h4>
      <p>JIT compilers for ARM64 and x86-64. On multi-core hosts, 68020-68060 configurations at the fastest CPU speed run the Amiga CPU on its own thread.</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🎮</div>
    <div class="feature-content">
      <h4>WHDLoad Support</h4>
      <p>Start a WHDLoad archive directly; the game database supplies the hardware settings</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🖼️</div>
    <div class="feature-content">
      <h4>Custom Bezels</h4>
      <p>CRT monitor frames and overlays, usable together with shaders</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🎛️</div>
    <div class="feature-content">
      <h4>RetroArch</h4>
      <p>Controller mappings from RetroArch configuration files, and a libretro core</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">🖥️</div>
    <div class="feature-content">
      <h4>Interface</h4>
      <p>Dear ImGui on the desktop, usable with a mouse or a gamepad. Android and iOS have native apps.</p>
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
      <h4>Update Checker</h4>
      <p>Checks for new releases and verifies downloads by SHA-256</p>
    </div>
  </div>
  <div class="feature-card">
    <div class="feature-icon">✨</div>
    <div class="feature-content">
      <h4>Shader Support</h4>
      <p>Built-in shaders, plus external GLSL shaders and <code>.glslp</code> presets</p>
    </div>
  </div>
</div>

---

## Get Amiberry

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
      Running ARM64 in a VM (VMware Fusion, Parallels, Hyper-V)? These guests usually have no OpenGL driver. Put <code>opengl32.dll</code> from <a href="https://github.com/mmozeiko/build-mesa/releases"><code>mesa-llvmpipe-arm64</code></a> next to <code>Amiberry.exe</code> so the GUI can start.
    </p>
    <p class="platform-alt">
      <strong>Windows 11 native interface (experimental):</strong> a WinUI 3 interface for x64 and ARM64 is built as separate, unsigned test packages by the <a href="https://github.com/BlitterStudio/amiberry/actions/workflows/windows-native.yml">Windows native CI workflow</a>. Release downloads keep the Dear ImGui interface. See <a href="https://github.com/BlitterStudio/amiberry/wiki/Windows-Native-UI">Windows Native UI</a>.
    </p>
  </div>

  <div class="platform-card android">
    <h3>🤖 Android</h3>
    <p>Builds for AArch64 (with the ARM64 JIT) and x86_64.</p>
    <p>In closed testing on <a href="https://play.google.com/store/apps/details?id=com.blitterstudio.amiberry">Google Play</a> for <a href="https://ko-fi.com/midwan">Ko-fi</a> members, who receive a 100% discount code that also covers the final release. Open testing follows the next release, then a paid public release.</p>
    <p class="platform-alt">
      See the <a href="https://github.com/BlitterStudio/amiberry/wiki/Android">Android guide</a> for details, or the <a href="https://github.com/BlitterStudio/amiberry/wiki/Compile-from-source#android">build instructions</a> to build it yourself.
    </p>
  </div>

  <div class="platform-card macos">
    <h3>iPhone and iPad</h3>
    <p>In testing on TestFlight, available only to monthly <a href="https://ko-fi.com/midwan">Ko-fi</a> members. It will be published on the App Store once it is ready.</p>
  </div>

  <div class="platform-card">
    <h3>FreeBSD and Haiku</h3>
    <p>FreeBSD: <code>pkg install amiberry</code>. Each release also ships FreeBSD 14 and 15 packages (amd64 and aarch64), which can be newer than the ports tree.</p>
    <p>Haiku: each release ships an x86_64 <code>.hpkg</code>; install it with <code>pkgman install</code>.</p>
    <p class="platform-alt">
      Download the packages from <a href="https://github.com/BlitterStudio/amiberry/releases/latest">Releases</a>.
    </p>
  </div>
</div>

---

## Code Signing Policy

Windows release binaries are signed with a Certum open source code signing certificate. See the [Code signing policy](/code-signing-policy) for signing scope, roles, and privacy notes.

---

## Documentation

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

Bug reports, feature suggestions and pull requests are welcome. See the [contribution guidelines](https://github.com/BlitterStudio/amiberry/blob/master/.github/CONTRIBUTING.md).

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
