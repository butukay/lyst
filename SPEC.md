# Lyst Technical Specification (v0.1.1)

This document defines the architecture, IPC protocol, configuration schema, search algorithm, instant calculator, Sway bare-Super tap detector, icon rendering pipeline, UI invariants, resource budgets, and security model of **Lyst** (C++20 implementation built for Sway).

---

## 1. Design Goals & Resource Budgets

Lyst is a local-first Wayland desktop application launcher optimized for instantaneous invocation, minimal resident memory, and zero idle CPU consumption.

### 1.1 Hard Constraints

| Dimension | Target / Budget | Mechanism |
|---|---|---|
| **CLI invocation latency** | `< 2 ms` (`lyst toggle` / `status`) | Zero-GTK `lyst` binary linked only against `libc`/`libstdc++` |
| **Idle CPU usage** | `0.00%` | Single-threaded event-driven `GMainContext` (`g_unix_fd_add`); no polling loops or custom threads |
| **Idle Private Dirty RAM** | `< 10 MB` (measured: `6.8 MB`) | Defer row construction while hidden; destroy transient widgets on `hide()`; `malloc_trim(0)`; `mallopt(M_ARENA_MAX, 2)` |
| **Search latency** | `< 1 ms` per keystroke (200+ apps) | Pre-normalized UTF-32 search index built once on `Catalog::reload()`; zero heap allocation per scored candidate |
| **Icon extraction latency** | `< 0.5 ms` per 96×96 icon | Stack-allocated `uint32_t[1331]` color histogram; bounded 160-entry LRU cache of cropped A8 surfaces |
| **Runtime dependencies** | No interpreter, no third-party JSON/TOML libs | Self-contained C++20 JSON, TOML 1.0, POSIX shlex, and UTF-8 modules; direct C GTK 3 / Layer Shell / Cairo / GIO APIs |

### 1.2 Non-Goals

- Network requests, telemetry, cloud sync, or built-in LLM/shell execution modes.
- Mutating system or user `.desktop` files (all customizations live exclusively in `config.toml`).
- Custom Wayland widget toolkit re-implementation (GTK 3 provides native IME, clipboard, accessibility, HiDPI, and X11 fallback).

---

## 2. Process & Component Architecture

Lyst splits into two native ELF executables compiled with `-std=c++20 -O2 -flto -fno-rtti -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--as-needed`:

1. **`lyst` (CLI client, `src/cli/main.cpp` + `liblyst_common.a`)**
   - Links only standard C/C++ runtime libraries.
   - Handles `toggle`, `apps`, `close`, `settings`, `status`, `reload`, `quit`, `config`, `hide`, `unhide`, and `doctor` directly.
   - Delegates `daemon` and `list` via `execlp` to `lystd` (resolved via `$LYST_DAEMON`, sibling binary directory, `../libexec/lystd`, or `$PATH`).
   - If the daemon is not running on an interactive command (`toggle`, `apps`, `settings`, `reload`), `ensure_running()` attempts `systemctl --user start lyst.service` (when `~/.config/systemd/user/lyst.service` exists) before falling back to a detached `setsid` spawn of `lystd` logging to `${XDG_STATE_HOME:-~/.local/state}/lyst/lyst.log`.

2. **`lystd` (Resident daemon, `src/daemon/main.cpp` + `liblyst_daemon_lib.a`)**
   - Runs a single `GMainContext` / `gtk_main()` event loop.
   - Integrates the listening Unix socket, per-client non-blocking I/O, client read timeouts, `SIGTERM`/`SIGINT` handlers (`g_unix_signal_add`), and `GAppInfoMonitor` change notifications into the same main loop.
   - Spawns **zero** custom threads.

---

## 3. IPC Protocol & Locking

### 3.1 Runtime Directory Security

- Path: `${XDG_RUNTIME_DIR:-/tmp/lyst-<uid>}/lyst`
- Created with mode `0700` and verified via `lstat(2)`: MUST be a real directory (`S_ISDIR`, not a symlink) owned by `getuid()`. If verification fails, both client and daemon abort immediately.

### 3.2 Single-Instance Lock

- File: `<runtime_dir>/daemon.lock` (`O_WRONLY | O_CREAT | O_CLOEXEC`, mode `0600`).
- Acquired via `flock(fd, LOCK_EX | LOCK_NB)`.
- On `EWOULDBLOCK` / `EAGAIN`, a duplicate `lystd` exits cleanly with status `0` **without** touching or unlinking the active `control.sock`.
- The file descriptor remains open for the daemon's entire lifetime and holds the daemon PID.

### 3.3 Control Socket Protocol

- Socket: `<runtime_dir>/control.sock` (`AF_UNIX`, `SOCK_STREAM`, mode `0600`).
- Framing: newline-delimited UTF-8 JSON (`\n`), max request `4096` bytes, max response `65536` bytes.
- Client timeout: `2 seconds` server-side per connection; `3 seconds` default client-side.

#### Request Format

```json
{"command": "<name>"}
```

#### Supported Commands

| Command | Behavior |
|---|---|
| `toggle` | Hides window if visible; reloads config/catalog, picks monitor, resets trail, and shows main search view if hidden. |
| `apps` | Shows main search view (or resets to `main` if currently on another view). |
| `hide` | Hides window, destroys transient content widgets, and calls `malloc_trim(0)`. (`lyst close` maps to `hide`.) |
| `settings` | Shows window if hidden and switches to the `settings` view. |
| `reload` | Reloads `config.toml` and `Catalog`, reapplies CSS/geometry, resets trail, and preserves current visibility. |
| `status` | Returns current daemon status JSON without mutating state. |
| `quit` | Hides window, exits `gtk_main()`, removes `control.sock`, and releases `daemon.lock`. |

#### Response Format

Success response:

```json
{
  "visible": false,
  "view": "main",
  "query": "",
  "results": 0,
  "selected": 0,
  "config_errors": []
}
```

Error responses:
- Non-object JSON payload: `{"error":"expected object"}\n`
- Unrecognized or retired command (e.g. `ai`, `shell`): `{"error":"unknown command"}\n`
- Malformed JSON: connection closed cleanly without affecting the server loop.

---

## 4. Configuration Schema (`config.toml`)

Path: `${XDG_CONFIG_HOME:-~/.config}/lyst/config.toml`.

### 4.1 Persistence & Atomicity

- Parsed and serialized by `src/common/toml.{hpp,cpp}` (zero-dependency TOML 1.0 implementation).
- Preserves unknown root scalar keys, unknown tables, inline tables, arrays, and RFC 3339 dates/times/datetimes across round-trip saves.
- Atomic writes: create `.config-XXXXXX` in the config parent directory via `mkstemp(3)` with `fchmod(fd, 0600)`, write full content, `fsync(fd)`, `close(fd)`, and `rename(2)` over `config.toml`. Temporary files are unlinked on any error.
- `update_app()` and `reset_app()` validate against a candidate copy and roll back in-memory state if validation or disk persistence fails.

### 4.2 Legacy Migration

On load, retired sections (`[modes]`, `[ai]`, `[shell]`) and unused keys (`apps.icon_style`) are stripped so credentials or stale keys are never written back. If `[shell].terminal` exists and `[apps].terminal` is unset, `shell.terminal` migrates to `apps.terminal`.

### 4.3 Schema & Validation Bounds

Invalid or out-of-range fields are repaired in place to their defaults and recorded in `config.errors()`:

| Section | Key | Type | Default | Constraint |
|---|---|---|---|---|
| `[window]` | `width` | int | `640` | `440..1400` |
| `[window]` | `rows` | int | `6` | `3..12` |
| `[window]` | `radius` | int | `14` | `0..40` |
| `[window]` | `padding` | int | `20` | `12..40` |
| `[window]` | `position` | string | `"center"` | `"center"`, `"top"`, or `"bottom"` |
| `[window]` | `top_margin` | int | `240` | `0..1600` |
| `[window]` | `opacity` | float | `1.0` | `0.5..1.0`, finite |
| `[window]` | `font` | string | `"Adwaita Sans"` | `1..200` codepoints, alnum + `_ ,.-` only (blocks CSS injection) |
| `[window]` | `font_size` | int | `15` | `11..24` |
| `[window]` | `row_height` | int | `54` | `40..80` |
| `[window]` | `monitor` | string | `""` | `0..200` codepoints, no control chars (`< 0x20`) |
| `[window]` | `close_on_focus_loss` | bool | `false` | boolean |
| `[theme]` | 11 color keys | string | Graphite Lavender | Exact `#RRGGBB` hex (`background`, `surface`, `selection`, `text`, `muted`, `secondary`, `accent`, `border`, `hover`, `success`, `error`) |
| `[apps]` | `hidden`, `pinned`, `favorites` | string[] | `[]` / `[]` / 8 defaults | Valid desktop IDs (`*.desktop`, `<= 512` bytes, no `/`, `\`, or `< 0x20`), deduplicated |
| `[apps]` | `terminal` | string | `"kitty"` | Non-empty, valid POSIX `shlex` quoting |
| `[apps.overrides.<id>]` | `name`, `subtitle` | string | `""` | `<= 200` codepoints, no control chars |
| `[apps.overrides.<id>]` | `command`, `cwd`, `icon` | string | `""` | `<= 4096` codepoints, no control chars; non-empty `command` must parse via `shlex` |
| `[apps.overrides.<id>]` | `aliases` | string[] | `[]` | `<= 64` items, each trimmed `1..200` codepoints, deduplicated |
| `[apps.overrides.<id>]` | `pinned`, `hidden`, `terminal` | bool | `false`/`false`/inherit | Strict boolean |

---

## 5. Desktop Catalog, Search Ranking & Launching

### 5.1 Application Discovery

- Enumerates installed desktop entries via `g_app_info_get_all()` (respecting XDG precedence, `NoDisplay`, `Hidden`, `OnlyShowIn`, `NotShowIn`, `TryExec`, and localized display names).
- Deduplicates by desktop ID; overlays `[apps.overrides.<id>]` and synchronizes per-app `hidden` overrides with `[apps].hidden`.
- Subscribes to `GAppInfoMonitor::changed` to reload entries live when packages are installed or removed.

### 5.2 Text Normalization & Layout Translation

- Search normalization (`utf8::normalize_search_cps`): decodes UTF-8 into UTF-32 codepoints, casefolds ASCII/Latin/Cyrillic/Greek, and maps `Ё`/`ё` (`U+0401`/`U+0451`) to `е` (`U+0435`).
- Queries are evaluated across up to 3 deduplicated layout variants:
  1. Original normalized query
  2. QWERTY → ЙЦУКЕН translation (`qwertyuiop[]asdfghjkl;'zxcvbnm,.` → `йцукенгшщзхъфывапролджэячсмитьбю`)
  3. ЙЦУКЕН → QWERTY translation

### 5.3 Field Weights & Scoring Formula

Precomputed per `AppEntry` on `Catalog::reload()`:

| Field | Weight |
|---|---:|
| Custom `aliases` (each) | `1.40` |
| Display `name` (or override) | `1.20` |
| `original_name` | `1.10` |
| Desktop ID (without `.desktop`) | `1.00` |
| Executable basename | `1.00` |
| Primary semantic aliases (dot-segment or `-<key>` suffix match) | `0.95` |
| Desktop `Keywords` + semantic aliases (substring or exact executable match) | `0.75` |
| `Description` + `Categories` + `subtitle` | `0.50` |

For each whitespace-separated query token $t$ (length $L$) against field $f$:
- **Substring match** at codepoint index $p$:
  $$\text{score} = 90 + (30 \text{ if word boundary}) + (30 \text{ if } t = f) - 0.15 \cdot p$$
- **Tight subsequence match** (only when $L \ge 2$ and $\text{spread} = p_{\text{last}} - p_{\text{first}} + 1 \le \max(12, 3L)$):
  $$\text{score} = 40 - 2(\text{spread} - L) - 0.1 \cdot p_{\text{first}}$$

A variant matches iff every token matches at least one field; its score is the sum of best weighted token scores. The entry's final search score is:
$$\text{total} = \max_{\text{variants}} \text{score} + 2 \cdot \ln(1 + \max(0, \text{launch\_count}))$$

### 5.4 Ordering & History

- **Empty query**: sorted by `(-pinned, -last_launched_timestamp, -favorite_rank, name_casefold)`.
- **Non-empty query**: sorted by `(-total_score, -pinned, name_casefold)`.
- Launch history is persisted atomically (`mkstemp` + `fsync` + `rename`) to `${XDG_STATE_HOME:-~/.local/state}/lyst/apps.json` as `{ "<desktop_id>": { "count": N, "last": epoch_sec } }`.

### 5.5 Process Launching

- **No shell invocation**: commands are split via POSIX `shlex` and executed directly via `g_spawn_async` (double-forked without `G_SPAWN_DO_NOT_REAP_CHILD`, `setsid()` in child setup, `/dev/null` stdio) — **zero zombie processes and zero reaper threads**.
- **Native `Terminal=true` or overrides**: expands Freedesktop Exec field codes (`%i` → `--icon <Icon>`, `%%` → `%`, `%c` → app name, `%k` → desktop filename, strips `%[fFuUdDnNvm]`). When terminal execution is enabled, prepends `shlex::split(apps.terminal)` + `"-e"`.
- **Standard desktop launch**: invokes `g_app_info_launch()` with `GdkAppLaunchContext` for Wayland `xdg-activation` focus handoff.

---

## 6. Monochrome Icon Pipeline

1. **Resolution Order** (skipped bundled lookup if `icon_override` is set):
   1. Explicit desktop ID lookup in bundled monochrome SVG table (`assets/icons/*.svg`, plus `(jconsole|jshell)-java\d+-openjdk.desktop` → `java.svg`).
   2. `GFileIcon` path.
   3. System `GtkIconTheme` symbolic variant (`<name>-symbolic`).
   4. `gtk_icon_theme_lookup_by_gicon()` → `gtk_icon_theme_lookup_icon(<id_stem>)`.
   5. **Lettermark fallback**: 2 uppercase initials rendered in bold `Adwaita Sans` (never substitutes generic category icons).

2. **Monochrome Mask Extraction (`monochrome_mask`)**:
   - Symbolic/vector icons use the alpha channel directly (`alpha_only = true`).
   - Full-color artwork builds a stack-allocated `11×11×11` quantized RGB histogram (`channel / 24`) over visible pixels (`alpha > 190`).
   - Single-bin opaque squares (all 4 corners `alpha > 240`) return `nullptr` to fall back to a clean lettermark instead of a solid square.
   - If the dominant bin covers $\ge 22\%$ of visible pixels, per-pixel max-channel distance against the dominant mean color extracts interior geometry with $\gamma = 0.65$ (`baseline = 0.0` for opaque tiles $>95\%$ filled, else `0.12`). Otherwise Rec. 709 luminance normalization (`0.2..1.0`) is applied.
   - Cropped tightly to pixels with `alpha > 3` into a `CAIRO_FORMAT_A8` surface.

3. **Caching & Rendering**:
   - Bounded **160-entry LRU cache** keyed by `(path, pixel_size, symbolic)` independent of theme color.
   - Painted at display scale (`max(96, 4 * size * scale_factor)`) using `CAIRO_FILTER_BEST` and the widget's live GTK CSS foreground color.

---

## 7. Wayland Layer Shell, Sway IPC & UI Invariants

### 7.1 Layer Shell & Monitor Selection

- Layer: `GTK_LAYER_SHELL_LAYER_OVERLAY`, namespace: `"lyst"`, keyboard mode: `EXCLUSIVE`, exclusive zone: `0`.
- Position `"center"` leaves all anchors unset; `"top"` / `"bottom"` anchors the corresponding edge with `top_margin`.
- **Native Sway IPC (`src/daemon/sway_ipc.cpp`)**: connects directly to `$SWAYSOCK`, sends the 14-byte `i3-ipc` header (`"i3-ipc"` + `len=0` + `type=3 GET_OUTPUTS`), parses the JSON response, and matches `rect.{x,y}` against `GdkMonitor` geometry. Falls back to `gdk_display_get_monitor_at_point()` on non-Sway compositors.

### 7.2 Layout & Typography Invariants

- Constants: `APP_ICON_SIZE = 26`, `ICON_TEXT_GAP = 16`, `HEADER_ICON_SIZE = 34`, `HEADER_OFFSET = 4`.
- Result row height: `max(window.row_height, 3 * window.font_size)`.
- Fixed body viewport height: `window.rows * result_height(window)` — switching between `main`, `settings`, `app_manager`, `hidden`, and `app_edit` (including expanding advanced fields or typing arbitrarily long queries/errors) **never resizes the panel** (default `640` px width).
- Column alignment: header search/back icon center aligns identically with result app icon centers; header entry/placeholder/title left edge aligns identically with result title/detail left edge across all padding values (`12..40`).
- Smooth typography: `CAIRO_ANTIALIAS_GRAY`, `CAIRO_HINT_STYLE_SLIGHT`, `CAIRO_HINT_METRICS_OFF`, and `pango_context_set_round_glyph_positions(ctx, FALSE)`.

### 7.3 Views & Navigation Trail

Views: `main`, `app_manager`, `hidden`, `settings`, `app_edit`.
A navigation stack (`trail_`) records `(view, query, selected_id)` when descending into sub-views and restores both selection and scroll offset via `Alt+←` or the header back button.

---

## 8. Security & Failure Isolation

- **No shell execution**: prevents command injection from malicious `.desktop` `Exec` lines or user overrides.
- **CSS injection guard**: `window.font` restricts characters to alphanumerics and `_ ,.-`; all theme colors enforce strict `#RRGGBB`.
- **Path traversal guard**: desktop IDs forbid `/`, `\`, control characters, and names not ending in `.desktop`.
- **Private runtime & config files**: runtime dir `0700`, control socket `0600`, lock file `0600`, `config.toml` `0600`.
- **Graceful degradation**: corrupt `config.toml`, corrupt `apps.json`, missing icons, or malformed IPC payloads never crash `lystd`.

---

## 9. Verification Suite

Run all automated tests via CTest (`ctest --test-dir build --output-on-failure`):

| Target | Coverage |
|---|---|
| `test_common` | JSON, TOML 1.0 round-trip & unknown keys, shlex, UTF-8/layout mapping, 14+ Config validation/migration/atomicity/override suites |
| `test_catalog` | Hidden filtering, favorites, Russian aliases, QWERTY↔ЙЦУКЕН search, scoring precedence, Exec field expansion, history persistence, custom terminal launch |
| `test_icons` | All 17 bundled SVG logos, uniqueness, monochrome mask contrast extraction, opaque tile rejection, alpha preservation, CSS recoloring, lettermark fallback, LRU cache identity |
| `test_ipc` | Real `ControlServer` + `DaemonLock` + `AF_UNIX`, private permissions (`0700`/`0600`), malformed payloads, unknown commands, 20 concurrent serialized toggles, clean quit & lock release |
| `test_ui` | English pluralization, offscreen GTK3 panel geometry (`640` px width invariance), icon/text column alignment across paddings, long-query resilience, smooth font options, keyboard navigation, Russian hardware keycodes, app editor validation & persistence |
