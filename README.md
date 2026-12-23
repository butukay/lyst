<div align="center">

<h1>Lyst</h1>

<p><strong>A fast, minimal C++20 application launcher built for Sway.</strong></p>

<p>
  <a href="https://github.com/butukay/lyst/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/butukay/lyst/ci.yml?style=flat-square&label=CI" alt="CI" /></a>
  <img src="https://img.shields.io/badge/C%2B%2B-20-5e548e?style=flat-square&logo=cplusplus&logoColor=white" alt="C++20" />
  <img src="https://img.shields.io/badge/Sway-Wayland-35303f?style=flat-square" alt="Sway Wayland" />
  <img src="https://img.shields.io/badge/RAM-~7%20MB-a5c9ad?style=flat-square&labelColor=1c1926" alt="Private RAM ~7 MB" />
  <img src="https://img.shields.io/badge/License-MIT-35303f?style=flat-square" alt="MIT License" />
</p>

<br />

<img src="assets/preview.png" alt="Lyst application launcher on Sway" width="640" />

</div>

<br />

**Lyst** is a lightweight native launcher for **Sway** (and other `wlr-layer-shell` compositors). A tiny CLI (`lyst`) wakes a quiet background daemon (`lystd`) in ~1 ms, while idle memory stays around **7 MB** and **0% CPU**.

## Features

- **Built for Sway** — Targets the focused output directly via `$SWAYSOCK` and handles bare-`Super` tap (`< 200 ms`) in-process without breaking `Super+drag` or `Super+<key>`.
- **Instant calculator** — Type `1920 / 16 * 9`, `100 + 15%`, `sqrt(144)`, or `0xff + 1`, then press `Enter` to copy the result.
- **Bilingual fuzzy search** — Handles typos, aliases, and **QWERTY ↔ ЙЦУКЕН** layout switches automatically (`сркщьу` finds Chrome).
- **Monochrome icons you control** — Ships with crisp monochrome SVGs in `~/.local/share/lyst/assets/icons` (or `/usr/share/lyst/icons`), auto-tints other app icons to match your theme, and supports live overrides in `~/.config/lyst/icons/`.
- **Built-in settings & app editor** — Switch between 7 themes, pin and reorder apps, or override titles, icons, commands, and aliases without editing `.desktop` files.
- **Zero-bloat C++20** — No Python, Electron, or third-party JSON/TOML libraries; `lyst` CLI links only `libc` and `libstdc++`.

---

## Install

### One-line installer (latest release — Arch, Debian/Ubuntu, Fedora)

```sh
curl -fsSL https://github.com/butukay/lyst/releases/latest/download/install.sh | bash
```

Pass `--integrate` to replace existing `fuzzel` bindings in Sway and Waybar, or `--no-start` to skip starting the user service.

### Build from source

Install build dependencies (`cmake`, `ninja`, `g++`/`clang++`, `pkg-config`, `gtk3`, `gtk-layer-shell`, `librsvg`):

```sh
# Arch Linux
sudo pacman -S --needed cmake ninja gcc pkgconf gtk3 gtk-layer-shell librsvg

# Debian 12+ / Ubuntu 24.04+
sudo apt install cmake ninja-build g++ pkg-config libgtk-3-dev libgtk-layer-shell-dev librsvg2-common

# Fedora
sudo dnf install cmake ninja-build gcc-c++ pkgconf-pkg-config gtk3-devel gtk-layer-shell-devel librsvg2
```

Build, test, and install to `~/.local/bin`:

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./scripts/install --no-integrate
```

### Sway configuration

Add to `~/.config/sway/config`:

```sway
set $menu ~/.local/bin/lyst toggle
bindsym $mod+d exec $menu

# Optional: open on bare Super tap (< 200 ms), handled natively by lystd
bindsym --release Super_L nop lyst-tap
```

---

## Shortcuts

All `Ctrl` shortcuts work on both English and Russian layouts.

| Action | Key |
|---|---|
| Navigate | `↑` / `↓` or `Tab` / `Shift+Tab` |
| Launch / copy calc result | `Enter` |
| Close | `Esc` or `lyst toggle` |
| Settings | `Ctrl+,` |
| Edit selected app | `Ctrl+E`, `F2`, or right-click |
| Pin / unpin app | `Ctrl+P` |
| Reorder pinned app | `Ctrl+↑` / `Ctrl+↓` or `Alt+↑` / `Alt+↓` |
| Hide app / view hidden | `Ctrl+H` / `Ctrl+Shift+H` |
| All apps (including hidden) | `Ctrl+Shift+E` |
| Back / Save editor | `Alt+←` / `Ctrl+S` |

---

## Settings & App Editor

Press **`Ctrl+,`** for themes and layout, or **`Ctrl+E`** to customize any application:

<div align="center">
  <img src="assets/preview-settings.png" alt="Lyst settings" width="640" />
  <br /><br />
  <img src="assets/preview-app-settings.png" alt="Lyst app editor" width="640" />
</div>

---

## Configuration

- **Config file:** `~/.config/lyst/config.toml` (reloaded automatically on open).
- **Custom icons:** drop `<app>.svg` or `<app>.png` into `~/.config/lyst/icons/` — changes apply on next open.

<details>
<summary>Example <code>config.toml</code></summary>

```toml
[window]
width = 640
rows = 6
radius = 14
padding = 20
position = "center"       # center | top | bottom
top_margin = 240
opacity = 1.0
font = "Adwaita Sans"
font_size = 15
row_height = 54
monitor = ""              # empty = focused Sway output
close_on_focus_loss = false

[theme]
background = "#14121b"
surface = "#1c1926"
selection = "#35303f"
text = "#e4dfed"
muted = "#a49caf"
secondary = "#b7afc4"
accent = "#c4b5fd"
border = "#393340"
hover = "#302b3c"
success = "#a5c9ad"
error = "#ef9aa9"

[apps]
hidden = []
pinned = ["minecraft.desktop", "discord.desktop"]
favorites = ["google-chrome.desktop", "kitty.desktop", "thunar.desktop"]
terminal = "kitty"

[apps.overrides."google-chrome.desktop"]
name = "Browser"
aliases = ["web", "chrome", "хром"]
subtitle = "Work profile"
pinned = true
hidden = false
command = "google-chrome --incognito"
cwd = "~"
terminal = false
icon = "google-chrome-symbolic"
```

</details>

<details>
<summary>CLI commands</summary>

```sh
lyst toggle               # open or close the launcher (default)
lyst apps                 # open the application list
lyst close                # hide the window
lyst settings             # open settings
lyst list                 # print installed desktop IDs and names
lyst hide steam.desktop   # hide an application
lyst unhide steam.desktop # restore a hidden application
lyst config               # print config.toml path
lyst reload               # reload config and desktop catalog
lyst status               # daemon status (JSON)
lyst doctor               # environment diagnostics (JSON)
lyst quit                 # stop the background daemon
lyst daemon               # run lystd in the foreground
```

</details>

---

## Performance

Measured on Arch Linux (Sway, GCC, Release + LTO) — reproduce locally with `./scripts/bench`. See [SPEC.md](SPEC.md) for architecture and protocol details.

| Metric | Value |
|---|---:|
| Daemon idle RAM (Private Dirty / PSS) | `~7 MB` / `9.6 MB` |
| Daemon idle CPU | `0.00%` |
| CLI IPC latency (`p50` / `p99`) | `1.1 ms` / `1.6 ms` |
| Search (250 apps, EN+RU+layout) | `65.7 µs` |
| Calculator evaluation | `0.29 µs` |

---

## Uninstall

```sh
./scripts/uninstall
```

Removes binaries, desktop entry, icon, and systemd unit. Your `~/.config/lyst/` and `~/.local/state/lyst/` are kept intact.
