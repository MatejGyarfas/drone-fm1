#!/bin/sh
# Local helper (macOS): one command for the edit -> try loop.
#   ./dev.sh host [script]  quick check on the Mac: build/host/dinghy.wav + screen PNGs
#   ./dev.sh build   firmware package for the FM-1 / emulator: build/drone.fwsc (Docker must be running)
#   ./dev.sh plugin  the same firmware as a VST3 plugin (plugin/): build/plugin/Drone_artefacts/Release/VST3/DRONE.vst3
#   ./dev.sh emu     build, then open the browser emulator (pick build/drone.fwsc with "Open .fwsc...")
set -e
cd "$(dirname "$0")"
export PATH="$PWD/.venv/bin:/Applications/Docker.app/Contents/Resources/bin:/usr/local/bin:$PATH"
case "${1:-host}" in
    host)  tests/run_host.sh ${2:+"$2"} ;;
    build) ./build.sh ;;
    plugin) cmake -S plugin -B build/plugin -DCMAKE_BUILD_TYPE=Release -G "Unix Makefiles" >/dev/null && cmake --build build/plugin --target Drone_VST3 -j8 && echo "build/plugin/Drone_artefacts/Release/VST3/DRONE.vst3" ;;
    emu)   ./build.sh && open "https://joakimeriksson.github.io/fm1-emu/" && open -R build/drone.fwsc ;;
    *)     echo "usage: ./dev.sh host|build|plugin|emu"; exit 1 ;;
esac
