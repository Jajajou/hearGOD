#!/bin/bash
# Looks at hearGOD without touching what the user hears. Run: check.sh probe <files> | cpu | paint [checkout] | shot | layout
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; repo="$(cd "$here/../../.." && pwd)"
out="${TMPDIR:-/tmp}/heargod-check"; mkdir -p "$out"
case "${1:-}" in
  probe)  # engine cost, ear delay and EQ error for .sofa and EQ .txt files; makes no sound
    shift
    lib="$(pkg-config --variable=libdir libmysofa)"
    ( cd "$repo" && clang++ -std=c++20 -O3 -ffast-math -march=native -Iinclude $(pkg-config --cflags libmysofa) \
        "$here/probe.cpp" src/io/sofa_loader.cpp src/core/{nuols_engine,fdl,dfe_compensator,output_limiter}.cpp src/eq/*.cpp \
        $(pkg-config --libs libmysofa) -Wl,-rpath,"$lib" -framework Accelerate -o "$out/probe" )
    "$out/probe" "$@" ;;
  cpu)    # 3 runs of 10 s: % of one core for the app and for the main thread (drawing), and memory
    pid="$(pgrep -x hearGOD)" || { echo "hearGOD does not run"; exit 1; }
    now() { # seconds of processor time: app, main thread
      ps -o time= -p "$pid" | awk -F: '{t=0; for(i=1;i<=NF;i++) t=t*60+$i; printf "%s ", t}'
      ps -M -p "$pid" | awk 'NR==2 {for(k=7;k<=8;k++){n=split($k,p,":"); v=0; for(i=1;i<=n;i++) v=v*60+p[i]; s+=v} print s}'
    }
    for _ in 1 2 3; do
      read -r a m <<<"$(now)"; sleep 10; read -r a2 m2 <<<"$(now)"
      awk -v a="$a" -v b="$a2" -v m="$m" -v n="$m2" -v r="$(ps -o rss= -p "$pid")" \
        'BEGIN {printf "app %.1f %%  drawing %.1f %%  memory %d MB\n", (b-a)*10, (n-m)*10, r/1024}'
    done ;;
  paint)  # ms per paint of the graph and the meter; second argument: another checkout, for old against new
    if [ -z "${XEP_HANG:-}" ] && command -v xep-hang >/dev/null; then exec xep-hang --mot-minh "$0" "$@"; fi
    hg="$(cd "${2:-$repo}" && pwd)"; b="$out/paint-$(basename "$hg")"
    cmake -S "$here/bench" -B "$b" -DHG="$hg" -DJUCE_SRC="$repo/build_juce/_deps/juce-src" -DCMAKE_BUILD_TYPE=Release >"$b.log" 2>&1 \
      && cmake --build "$b" --parallel 4 >>"$b.log" 2>&1 || { tail -20 "$b.log"; exit 1; }
    bin="$(find "$b" -name paint_bench -type f -perm +111 | head -1)"
    for run in 1 2 3; do echo "run $run"; "$bin" "$repo/eq/ic100_dsp.txt" | grep ms; done ;;
  shot)   # picture of the hearGOD window only
    id="$(swift "$here/window.swift")"; [ -n "$id" ] || { echo "no hearGOD window"; exit 1; }
    screencapture -x -o -l"$id" "$out/window.png"; echo "$out/window.png" ;;
  layout) swift "$here/layout.swift" ;;  # speaker order that macOS reports for BlackHole 16ch
  *) echo "usage: check.sh probe <files> | cpu | paint [checkout] | shot | layout"; exit 2 ;;
esac
