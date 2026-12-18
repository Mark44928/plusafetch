#!/data/data/com.termux/files/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="$ROOT/plusafetch"

out="$("$BIN" --no-color --modules os,cpu,memory --exclude cpu)"
grep -Eq '^OS *:' <<<"$out"
grep -Eq '^Memory *:' <<<"$out"
if grep -Eq '^CPU *:' <<<"$out"; then
    echo "exclude did not drop CPU:"
    printf '%s\n' "$out"
    exit 1
fi

# --- 0.7.0 additions: localip / cpufreq / processes -----------------------
# Each new module must (a) be registered, (b) render a labelled line or N/A,
# (c) never crash or hang, and (d) appear in --list-modules.

list="$("$BIN" --list-modules)"
for m in localip cpufreq processes; do
    grep -q "^$m" <<<"$list" || { echo "--list-modules missing $m"; exit 1; }
done

# localip: either N/A or an IPv4 dotted-quad (loopback allowed as fallback).
lip="$("$BIN" --no-color --modules localip | sed -E 's/^Local IP *: //')"
if [ "$lip" != "N/A" ]; then
    ip="${lip%% *}"                       # strip any " (iface)" suffix
    echo "$ip" | grep -Eq '^([0-9]{1,3}\.){3}[0-9]{1,3}$' \
        || { echo "localip not an IPv4 address: '$lip'"; exit 1; }
fi

# cpufreq: either N/A or "<n> GHz" / "<n> MHz" (optionally with a max).
cf="$("$BIN" --no-color --modules cpufreq | sed -E 's/^CPU Freq *: //')"
if [ "$cf" != "N/A" ]; then
    echo "$cf" | grep -Eq '^[0-9]+(\.[0-9]+)? (GHz|MHz)' \
        || { echo "cpufreq not a frequency: '$cf'"; exit 1; }
fi

# processes: either N/A or a non-negative integer (a saturated u16 renders
# as "65535+" so it is never mistaken for an exact count).
pr="$("$BIN" --no-color --modules processes | sed -E 's/^Processes *: //')"
if [ "$pr" != "N/A" ]; then
    echo "$pr" | grep -Eq '^[0-9]+\+?$' || { echo "processes not a count: '$pr'"; exit 1; }
fi

# --format must resolve the new placeholders (value or empty, never the literal).
fmt="$("$BIN" --no-color --format 'ip={localip}|freq={cpufreq}|proc={processes}')"
case "$fmt" in
    *'{localip}'*|*'{cpufreq}'*|*'{processes}'*)
        echo "--format leaked a placeholder: $fmt"; exit 1 ;;
esac

# --json must carry the new keys (string values or null when unsupported).
js="$("$BIN" --json --modules localip,cpufreq,processes)"
for k in "Local IP" "CPU Freq" "Processes"; do
    grep -q "\"$k\"" <<<"$js" || { echo "--json missing key '$k'"; exit 1; }
done

# Default layout must render end-to-end and now carry the new fast lines
# (value or N/A — the label is always printed).
full="$("$BIN" --no-color)"
grep -Eq '^CPU Freq *:' <<<"$full" || { echo "default layout missing CPU Freq"; exit 1; }
grep -Eq '^Local IP *:' <<<"$full" || { echo "default layout missing Local IP"; exit 1; }

# --- 0.7.0 audit fixes ------------------------------------------------------

CFG="$(mktemp -d "${TMPDIR:-$HOME/.cache}/plusafetch-modsmoke.XXXXXX")"
trap 'rm -rf "$CFG"' EXIT

# duplicate --modules entries are deduped (first occurrence wins)
dedup="$("$BIN" --no-color --modules memory,memory,os)"
memLines=$(grep -cE '^Memory *:' <<<"$dedup" || true)
[ "$memLines" -eq 1 ] || { echo "duplicate module not deduped ($memLines Memory lines)"; exit 1; }

# empty CSV tokens are skipped silently, valid ones still render
sparse="$("$BIN" --no-color --modules 'os,,cpu' 2>&1)"
grep -Eq '^OS *:' <<<"$sparse" || { echo "sparse --modules lost OS"; exit 1; }
grep -Eq '^CPU *:' <<<"$sparse" || { echo "sparse --modules lost CPU"; exit 1; }
if grep -q "unknown module ''" <<<"$sparse"; then
    echo "empty CSV token produced an unknown-module warning"; exit 1
fi

# --watch 0 / --watch=0 must be rejected (a 0s interval is not a watch and
# would silently degrade to a one-shot fetch)
set +e
"$BIN" --watch 0 >/dev/null 2>&1; w0=$?
"$BIN" --watch=0 >/dev/null 2>&1; w0e=$?
"$BIN" --watch abc >/dev/null 2>&1; wbad=$?
set -e
{ [ "$w0" -eq 64 ] && [ "$w0e" -eq 64 ] && [ "$wbad" -eq 64 ]; } \
    || { echo "--watch 0/abc accepted (rc $w0/$w0e/$wbad)"; exit 1; }

# --modules with an empty list must be rejected, not silently defaulted
set +e
"$BIN" --modules '' >/dev/null 2>&1; me=$?
set -e
[ "$me" -ne 0 ] || { echo "--modules '' silently accepted"; exit 1; }

# mutually exclusive output modes must be rejected, not silently shadowed
set +e
"$BIN" --json --format '{os}' >/dev/null 2>&1; jf=$?
"$BIN" --statusline --check-alerts >/dev/null 2>&1; sc=$?
set -e
{ [ "$jf" -eq 64 ] && [ "$sc" -eq 64 ]; } || { echo "output-mode conflict accepted (rc $jf/$sc)"; exit 1; }
# report + html-report remain one compatible group
set +e
"$BIN" --report --html-report "$CFG/combo.html" --report-file "$CFG/combo.jsonl" >/dev/null 2>&1; combo=$?
set -e
[ "$combo" -eq 0 ] || { echo "--report --html-report rejected (rc $combo)"; exit 1; }

# --gen-config round-trips through --verify-config and carries the full
# default layout (swap + loadavg included — they are in kDefaultStructure)
PLUSAFETCH_CONFIG="$CFG/config.jsonc" "$BIN" --gen-config >/dev/null 2>&1 \
    || { echo "--gen-config failed"; exit 1; }
PLUSAFETCH_CONFIG="$CFG/config.jsonc" "$BIN" --verify-config >/dev/null 2>&1 \
    || { echo "gen-config does not round-trip verify-config"; exit 1; }
grep -q '"swap"' "$CFG/config.jsonc" || { echo "gen-config missing swap"; exit 1; }
grep -q '"loadavg"' "$CFG/config.jsonc" || { echo "gen-config missing loadavg"; exit 1; }
PLUSAFETCH_CONFIG="$CFG/config.jsonc" "$BIN" --no-color >/dev/null \
    || { echo "generated config fails to run"; exit 1; }

# --doctor: exactly one theme line; unknown config theme => rc 65 and runs exit 2
printf '{ "theme": "nosuchtheme" }\n' > "$CFG/badtheme.jsonc"
set +e
PLUSAFETCH_CONFIG="$CFG/badtheme.jsonc" "$BIN" --doctor >"$CFG/doctor.out" 2>&1; doc=$?
PLUSAFETCH_CONFIG="$CFG/badtheme.jsonc" "$BIN" --modules os >/dev/null 2>&1; runrc=$?
set -e
[ "$doc" -eq 65 ] || { echo "doctor with unknown theme rc=$doc (want 65)"; exit 1; }
[ "$(grep -c '^  theme' "$CFG/doctor.out")" -eq 1 ] || { echo "doctor printed the theme line more than once"; cat "$CFG/doctor.out"; exit 1; }
[ "$runrc" -eq 2 ] || { echo "run with unknown config theme rc=$runrc (want 2)"; exit 1; }
# the default doctor output shows the greenit hex exactly once
# (isolated from any ambient user config)
PLUSAFETCH_CONFIG="$CFG/none.jsonc" "$BIN" --doctor >"$CFG/doctor2.out" 2>&1 || true
[ "$(grep -c '^  theme' "$CFG/doctor2.out")" -eq 1 ] || { echo "doctor default theme line duplicated"; exit 1; }
grep -q 'greenit (default) #7BD88F' "$CFG/doctor2.out" || { echo "doctor default theme missing hex"; exit 1; }

# termux-api detectors must tolerate slow calls and wrapper stderr noise.
# Android-only (the battery fallback exists there) and only when the sysfs
# path is unavailable, so the fake binary is actually consulted. The fake
# sleeps 3 s (past the old 2 s timeout) and prints noise on stderr.
if [ -n "${TERMUX_VERSION:-}" ] \
   && [ ! -r /sys/class/power_supply/battery/capacity ] \
   && [ ! -r /sys/class/power_supply/bms/capacity ]; then
    mkdir -p "$CFG/fakebin"
    cat >"$CFG/fakebin/termux-battery-status" <<'EOS'
#!/data/data/com.termux/files/usr/bin/sh
sleep 3
echo '{"percentage":42,"status":"CHARGING"}'
echo "wrapper noise that must never reach stdout" >&2
EOS
    chmod +x "$CFG/fakebin/termux-battery-status"
    bat="$(PATH="$CFG/fakebin:$PATH" "$BIN" --no-color --modules battery | sed -E 's/^Battery *: //')"
    case "$bat" in
        "42% (CHARGING)") ;;
        *) echo "battery via fake termux-api failed (timeout or stderr merge?): '$bat'"; exit 1 ;;
    esac
fi

# completion word-lists must not drift from the registry: every module in
# --list-modules appears as a whole word in the bash --modules/--exclude
# lists, every theme in --list-themes appears in both completion files, and
# --exclude is offered by both.
for m in $("$BIN" --list-modules | cut -d' ' -f1); do
    grep -Eq "(^|[[:space:]\"'()])$m([[:space:]\"'()]|$)" "$ROOT/completions/plusafetch.bash" \
        || { echo "bash completion missing module '$m'"; exit 1; }
done
for t in $("$BIN" --list-themes | cut -d' ' -f1); do
    grep -Eq "(^|[[:space:]\"'()])$t([[:space:]\"'()]|$)" "$ROOT/completions/plusafetch.bash" \
        || { echo "bash completion missing theme '$t'"; exit 1; }
    grep -Eq "(^|[[:space:]\"'()])$t([[:space:]\"'()]|$)" "$ROOT/completions/_plusafetch" \
        || { echo "zsh completion missing theme '$t'"; exit 1; }
done
grep -q -- '--exclude' "$ROOT/completions/plusafetch.bash" || { echo "bash completion missing --exclude"; exit 1; }
grep -q -- '--exclude' "$ROOT/completions/_plusafetch" || { echo "zsh completion missing --exclude"; exit 1; }

# --- 0.8.0 overhaul checks --------------------------------------------------
# aligned key column: every "Key: value" row puts its colon in the same column
aligned="$(PLUSAFETCH_CONFIG="$CFG/none.jsonc" "$BIN" --no-color --modules os,kernel,cpufreq,localip)"
cols="$(awk '{print index($0, ":")}' <<<"$aligned" | sort -u)"
[ "$(printf '%s\n' "$cols" | wc -l | tr -d ' ')" -eq 1 ] \
    || { echo "key column not aligned:"; printf '%s\n' "$aligned"; exit 1; }
# alignKeys:false disables the padding
printf '{ "modules": ["os", "kernel"], "alignKeys": false }\n' > "$CFG/align-off.jsonc"
unaligned="$(PLUSAFETCH_CONFIG="$CFG/align-off.jsonc" "$BIN" --no-color)"
grep -q '^OS: ' <<<"$unaligned" || { echo "alignKeys:false still padded"; printf '%s\n' "$unaligned"; exit 1; }

# piped default output is plain (colors auto-enable only on a TTY)
plain="$(PLUSAFETCH_CONFIG="$CFG/none.jsonc" "$BIN" --modules os)"
case "$plain" in *$'\033['*) echo "piped default output emitted ANSI color"; exit 1 ;; esac
# --color forces ANSI in a pipe; --no-color strips it
forced="$(PLUSAFETCH_CONFIG="$CFG/none.jsonc" COLORTERM=truecolor "$BIN" --color --modules os)"
case "$forced" in *$'\033['*) ;; *) echo "--color did not emit ANSI color"; exit 1 ;; esac
case "$(PLUSAFETCH_CONFIG="$CFG/none.jsonc" "$BIN" --no-color --modules os)" in
    *$'\033['*) echo "--no-color leaked ANSI"; exit 1 ;;
esac
# the default theme is greenit (#7BD88F -> 123;216;143), matching --doctor
case "$forced" in *"38;2;123;216;143m"*) ;; *) echo "default theme is not greenit"; exit 1 ;; esac
# unsupported values print a dimmed N/A (command without config -> N/A)
dim="$(PLUSAFETCH_CONFIG="$CFG/none.jsonc" COLORTERM=truecolor "$BIN" --color --modules command)"
case "$dim" in *$'\033[2mN/A\033[0m'*) ;; *) echo "N/A value is not dimmed"; exit 1 ;; esac

# memory and disk carry a usage percent
mem="$("$BIN" --no-color --modules memory | sed -E 's/^Memory *: //')"
echo "$mem" | grep -Eq '^[0-9]+\.[0-9] GiB used / [0-9]+\.[0-9] GiB \([0-9]+%\)$' \
    || { echo "memory missing usage percent: '$mem'"; exit 1; }
disk="$("$BIN" --no-color --modules disk | sed -E 's/^Disk *: //')"
echo "$disk" | grep -Eq '^[0-9]+\.[0-9] GiB used / [0-9]+\.[0-9] GiB \([0-9]+%\)$' \
    || { echo "disk missing usage percent: '$disk'"; exit 1; }

# --list-themes: plain in a pipe, colour previews with --color
case "$("$BIN" --list-themes)" in *$'\033['*) echo "--list-themes colored in a pipe"; exit 1 ;; esac
case "$("$BIN" --color --list-themes)" in
    *$'\033[38;2;'*'Key'*': value'*) ;;
    *) echo "--list-themes preview missing"; exit 1 ;;
esac

# --gen-config documents alignKeys and it round-trips --verify-config
grep -q 'alignKeys' "$CFG/config.jsonc" || { echo "gen-config missing alignKeys"; exit 1; }
printf '{ "modules": ["os"], "alignKeys": "yes" }\n' > "$CFG/badalign.jsonc"
PLUSAFETCH_CONFIG="$CFG/badalign.jsonc" "$BIN" --verify-config >/dev/null 2>"$CFG/badalign.err"
grep -q "'alignKeys' is string" "$CFG/badalign.err" || { echo "verify-config missed alignKeys type"; exit 1; }

# --doctor honours --color / --no-color in its color line
COLORTERM=truecolor PLUSAFETCH_CONFIG="$CFG/none.jsonc" "$BIN" --doctor --color >"$CFG/doctor3.out" 2>&1 || true
grep -q '  color       truecolor' "$CFG/doctor3.out" || { echo "doctor --color not reflected"; cat "$CFG/doctor3.out"; exit 1; }
PLUSAFETCH_CONFIG="$CFG/none.jsonc" "$BIN" --doctor --no-color >"$CFG/doctor4.out" 2>&1 || true
grep -q 'off (--no-color)' "$CFG/doctor4.out" || { echo "doctor --no-color not reflected"; cat "$CFG/doctor4.out"; exit 1; }

echo "modules smoke OK"
