# Changelog

## [0.8.0] - 2026-12-18

Output and color overhaul — same subprocess-free default path, a calmer and more
legible frame.

- **Aligned key column**: keys are padded so every `:` and value lines up across the
  layout; `"alignKeys": false` in the config restores the compact `Key: value` form.
  The shipped ricer skins drop their hand-padded key strings (alignment does it now).
- **Theme-driven title and keys**: the title and key column share the theme colour;
  `greenit` (`#7BD88F`) is the real default now, matching what `--doctor` already
  reported (the old unstyled fallback was blue `#78B4FF`). On terminals without
  truecolor, keys fall back to ANSI cyan instead of emitting 24-bit SGR codes.
- **Dimmed `N/A`**: unsupported module values render dim grey when color is on, so
  missing data no longer competes with real values.
- **Color resolution**: colors now auto-enable only on a TTY, honour the standard
  `NO_COLOR=1` and `TERM=dumb`, and stay overridable with `--color` / `--no-color`.
  Piped output is plain by default. `--doctor` reports the resolved colour mode and
  the reason it is off, plus the key alignment state.
- **`--list-themes` previews**: each preset shows a coloured `Key: value` sample
  when colour output is active (`--no-color` and pipes keep the plain two-column list).
- **Richer values**: Memory, Swap and Disk append a `(NN%)` usage percentage; CPU
  appends the machine architecture from `uname()` (e.g. `MT6762 (8 cores, aarch64)`).
- **Config/help cleanup**: `alignKeys` joins `--gen-config`, `--verify-config` warns
  on an `alignKeys` or `theme` of the wrong type, and `--help` is grouped by display,
  output modes, themes, alerts and diagnostics (documenting `NO_COLOR` too).
- Tests, README, skins, screenshots and the homepage updated for 0.8.0.

## [0.7.0] - 2026-12-16

- Added three fast, syscall-only modules to the registry (no subprocesses, all degrade gracefully to `N/A`):
  - `cpufreq` — current and max CPU frequency from `/sys/devices/system/cpu/cpu0/cpufreq/{scaling_cur_freq,scaling_max_freq}` (kHz → GHz), falling back to `cpuinfo_max_freq` then to `cpu MHz` in `/proc/cpuinfo` (x86). SELinux-denied or absent sysfs renders `N/A`.
  - `localip` — the first non-loopback IPv4 address plus interface name via `getifaddrs(3)`; loopback (`127.x`) is shown only when no other address is assigned. Pure syscall — never any network call (RESEARCH.md non-goal: no public-IP lookup).
  - `processes` — running task count from `sysinfo(2)` `procs` (the same syscall the load-average detector already uses; SELinux-allowed unrooted on Android, where `/proc` hides other UIDs' processes). Shown in the `--all` layout.
- `os` on Android now appends the API level from `ro.build.version.sdk`, rendered as `Android 12 (SDK 31)`; still a single NDK property read with no subprocess.
- `cpufreq` and `localip` join the default layout; `processes` joins `--all`. The default path stays subprocess-free.
- `--format` and `--json` expose the new modules (`{localip}`, `{cpufreq}`, `{processes}`; JSON keys `Local IP`, `CPU Freq`, `Processes`).
- Extended `tests/modules-smoke.sh` with per-module value-shape checks, `--list-modules`/`--format`/`--json` coverage and a default-layout assertion; bumped the public version to 0.7.0.
- Deep bug-audit fixes on top of the above (all with regression tests unless noted):
  - `execCapture` now captures **stdout only** — the child's stderr goes to `/dev/null`. Termux-api applet wrappers print diagnostic noise (`Unsupported argument type: --el ...`) to stderr on every call; merging it corrupted JSON parsing (battery/sensors/telephony/wifi rendered `N/A` even when termux-api worked) and could surface stderr noise as a module value (Command/Clipboard).
  - `execCapture` gained a per-call timeout: the 2 s default stays for local commands (alert hooks, config command, lspci, rpm), while termux-api detectors (battery fallback, sensors, telephony, wifi, clipboard, `--notify`) get 10 s — cold/loaded devices measured 5–15 s round trips, so the old 2 s cap killed working calls.
  - `processes`: a saturated `sysinfo` u16 now renders `65535+`, never mistaken for an exact count.
  - Sensors wishlist matching falls back to case-insensitive when no exact `-l` name matches (devices reporting `ACCELEROMETER` instead of `Accelerometer` rendered `N/A` forever); the `-l` name is still used verbatim for the `-s` query and JSON key.
  - The Android default path no longer forks `rpm` when the dpkg DB is absent (rpm fallback is desktop-Linux only — the default path stays fork-free, per RESEARCH.md).
  - Clipboard truncation stops at a UTF-8 boundary (never splits a multibyte character).
  - `--watch 0` / `--watch=0` are rejected (previously they silently degraded to a one-shot fetch); a bad `-w` value now gives a watch-specific error instead of "unknown option".
  - `--modules ''` is rejected instead of silently falling back to config/default; empty CSV tokens no longer warn.
  - Conflicting output modes (`--json`+`--format`, `--statusline`+`--check-alerts`, `--format`+`--report`, …) are rejected with rc 64 instead of being silently shadowed.
  - `--gen-config` template now includes `swap` + `loadavg`, matching the default layout (generating a config and running it used to silently drop those two lines).
  - `--doctor` prints the theme line exactly once, shows the default theme's hex, and no longer claims "greenit will be used" for an unknown config theme (runs exit 2 there).
  - Report-log hardening: `--report` refuses a symlinked log (mirrors `--html-report`); `readReport` skips lines > 16 KiB and keeps a rolling 30-sample window, so a corrupt/huge JSONL cannot buffer unboundedly.
  - `writeConfigAtomic` retries `EINTR` on partial writes.
  - Completions: `--exclude` is offered in bash+zsh and the missing `yellen` theme added to both; a new test asserts the completion word lists never drift from `--list-modules`/`--list-themes`.
  - Dead code removed: unused `FFContext` fields (`jsonMode`, `formatText`, `androidRelease`/`androidModel`/`androidManufacturer` — the last three were written but never read and not covered by `resetDetection`), unused `fileReadable()`, unused `renderModuleLine()`.
  - `rpm -qa` count fixes an off-by-one for output whose last line lacks a trailing newline.

## [0.6.0] - 2026-11-18

- Added `--html-report [FILE]`: renders the report JSONL log into a standalone, offline HTML page — title, generation timestamp, sample count (last 30 max), SVG bar trends for `mem`/`swap`/`disk`/`load` plus `battery`/`temp` when present, and a table of the last 30 samples. No external assets and no JavaScript.
- `--html-report` is a pure render: it never appends a sample. Combine `--report --html-report` to append, print the text report and write the HTML in one run. `--report-file FILE` selects the input log; the output defaults to `$XDG_STATE_HOME/plusafetch/report.html` (or `~/.local/state/plusafetch/report.html`), or `$TMPDIR/plusafetch-report.html` when both XDG vars are absent.
- All interpolated values are HTML-escaped; a missing or corrupt JSONL log renders an empty page with a stderr warning instead of crashing; `temp` `-999` (sensor absent) is never rendered; an existing symlink at the output path is refused; the output path is printed on success.
- Documented the HTML report in README, `--help` and shell completions; extended `tests/report-smoke.sh`; bumped the public version to 0.6.0.

## [0.5.0] - 2026-11-17

- Extended `--report` with battery percentage and battery-temperature samples when the Android battery source exposes them.
- Documented the new report metrics and kept missing values out of the JSONL log instead of fabricating zeros.

## [0.4.0] - 2026-11-17

- Added `--report` to save up to 30 `mem`/`swap`/`disk`/`load` samples as JSONL and print a plain-text trend sparkline with deltas.
- Added `--report-file FILE` for isolated report logs and a `tests/report-smoke.sh` gate for output and JSON validation.
- Documented the trend report in README, shell completions and `--help`; bumped the public version to 0.4.0.

## [0.1.0] - 2026-11-12

Initial release plus on-device additions (no version bump — same public tag):
- `--verify-config`: validate `config.jsonc` (exit 0 if OK/missing, 65 if invalid; suspicious types reported to stderr as warnings).
- Per-glyph font fallback chain in `scripts/ansi2png.py` (CaskaydiaCove NF → DejaVu Sans Mono) — re-rendered example screenshot.
- Cross-family README links and release `v0.1.0` published. of Plusafetch (C++23, fastfetch-style A–Z module registry, zero-allocation FFstrbuf, std::expected, jthread parallel detection, single-write output). Everything below shipped in this one release:

- fastfetch-style A–Z module registry (`FFModuleBaseInfo`: `name`, `displayName`, `description`, `initOptions`, `destroyOptions`, `parseJsonObject`, `detect`, `moduleValue`, `printModule`, `generateJsonResult`, `generateJsonConfig`, `formatArgs`).
- 23 modules: title, os, kernel, host, gpu, cpu, memory, disk, uptime, packages, shell, terminal, locale, datetime, separator, colors, battery, brightness, sensors, telephony, wifi, clipboard, command.
- Parallel detection via `std::jthread`; single `write()` frame; zero subprocesses on the default path.
- Android/Termux: OS/host via NDK `__system_property_get` (no subprocess); Linux fallback: `/etc/os-release`, sysfs battery, `lspci` GPU.
- `--json`, `--format FMT` (placeholders `{os}`, slicing `{os~0,5}`), `--modules`, `--all`, `--list-modules`, `--notify`, `--gen-config`, `--values-only`, `--no-color`/`--color`, truecolor detection.
- JSONC config at `$HOME/.config/plusafetch/config.jsonc` (comments stripped). Atomic writes via `$TMPDIR` (`mkstemp`, 0600) + `rename()`.
- Customization: per-module key renames (`{"name":"cpu","key":"Processor"}`), `keyColor` (hex/`[r,g,b]`), `boldKeys`, `hideKeys`/`--values-only`, `separatorLength`.
- Uptime on unrooted Android via `CLOCK_BOOTTIME` (kernel boot time incl. suspend); `/proc/uptime` as fallback.
- Disk reports `/data` (Android user storage) instead of the read-only system partition; Linux keeps `/`.
- GitHub Actions CI: ubuntu Clang, ubuntu GCC, macOS Apple Clang matrix + clang-tidy (all green).

### Known limitations (honest)
- `<15 ms` target not fully met including process startup on Helio P22 (≈23 ms measured; detection itself sub-ms).
- Brightness always `N/A` on Android (`termux-api` is write-only).
- `--all` spawns termux-api subprocesses (~0.5 s) — never on the default path.
