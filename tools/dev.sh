#!/usr/bin/env bash
# Builds and tests the project. On Windows run tools\dev.cmd instead.
#   tools/dev.sh build          cyberfoil.nro for the Switch (needs devkitPro)
#   tools/dev.sh test           unit tests on this computer
#   tools/dev.sh ftp-test       FTP client against local test servers (needs perl and curl)
#   tools/dev.sh package NAME   ../NAME/switch/CyberFoil/cyberfoil.nro for the SD card
#   tools/dev.sh switch ...      build, run and control the app on the Switch, see tools/switch.pl
set -u
SELF="${BASH_SOURCE[0]//\\//}" # Windows paths too.
ROOT="$(cd "$(dirname "$SELF")/.." && pwd)"
OUT="$ROOT/build/dev"
FLAGS=(-std=gnu++20 -O1 -Wall -Wextra -pthread "-I$ROOT/include")
mkdir -p "$OUT"
cd "$ROOT" || exit 1

build() {
    export DEVKITPRO="${DEVKITPRO_UNIX:-/opt/devkitpro}"
    export DEVKITA64="$DEVKITPRO/devkitA64"
    [ -f include/Plutonium/Makefile ] || { echo "Run: git submodule update --init --recursive"; return 1; }
    local jobs=$(( $(nproc) * 3 / 4 ))
    if make -j"$(( jobs > 0 ? jobs : 1 ))" RELEASE=1 "$@" > "$OUT/build.log" 2>&1; then
        if [ -n "${1:-}" ]; then ls -l cyberfoil-dev.nro; else ls -l cyberfoil.nro; fi
    else
        grep -nE 'error|undefined|Error [0-9]' "$OUT/build.log" | head -20
        echo "Build failed, see $OUT/build.log"
        return 1
    fi
}

# Compiles and runs one test in the background; collect prints the result.
NAMES=()
PIDS=()
unit() {
    local name=$1
    shift
    ( cd tests && g++ "${FLAGS[@]}" "$@" -o "$OUT/$name" && "$OUT/$name" "$OUT/$name.txt" ) > "$OUT/$name.log" 2>&1 &
    NAMES+=("$name")
    PIDS+=($!)
}

FAILED=0
collect() {
    local i
    for i in "${!PIDS[@]}"; do
        if wait "${PIDS[$i]}"; then
            echo "ok      ${NAMES[$i]}"
        else
            echo "FAILED  ${NAMES[$i]}"
            tail -20 "$OUT/${NAMES[$i]}.log"
            FAILED=1
        fi
    done
    NAMES=()
    PIDS=()
}

unit_tests() {
    local src=../source/util app='-DAPP_VERSION="test"'
    unit save-data -Isave_data_stubs save_data_policy_tests.cpp
    unit selection file_selection_tests.cpp
    unit ftp-listing ftp_listing_tests.cpp $src/ftp_listing.cpp
    unit ftp-library "$app" -DFTP_LIBRARY_NO_NETWORK ftp_library_tests.cpp $src/ftp_library.cpp $src/ftp_listing.cpp
    collect
    unit ftp-transfer ftp_transfer_tests.cpp $src/ftp_transfer.cpp
    unit ftp-titles "$app" -DFTP_LIBRARY_NO_NETWORK ftp_titles_tests.cpp $src/ftp_titles.cpp $src/ftp_library.cpp $src/ftp_listing.cpp
    unit ftp-bundle "$app" -DFTP_LIBRARY_NO_NETWORK ftp_bundle_tests.cpp $src/ftp_bundle.cpp $src/ftp_titles.cpp $src/ftp_library.cpp $src/ftp_listing.cpp
    unit ftp-localization "$app" -DFTP_LIBRARY_NO_NETWORK ftp_localization_tests.cpp $src/ftp_localization.cpp $src/ftp_titles.cpp $src/ftp_library.cpp $src/ftp_listing.cpp
    unit mod-store mod_store_tests.cpp $src/mod_store.cpp
    unit grid grid_position_tests.cpp
    unit ui ui_dispatcher_tests.cpp
    unit queue install_queue_tests.cpp
    unit contents file_contents_tests.cpp
    unit app-release app_release_tests.cpp $src/app_release.cpp
    unit ftp-queue "$app" -DFTP_LIBRARY_NO_NETWORK ftp_queue_tests.cpp $src/ftp_queue.cpp $src/ftp_library.cpp $src/ftp_listing.cpp
    unit lan lan_discovery_tests.cpp $src/lan_discovery.cpp $src/lan_discovery_scan.cpp
    unit remote "$app" remote_connection_tests.cpp $src/config.cpp
    ( perl tests/translations.pl ) > "$OUT/translations.log" 2>&1 &
    NAMES+=(translations)
    PIDS+=($!)
    unit dev-remote dev_remote_tests.cpp $src/dev_remote_server.cpp
    collect
    echo "skipped theme (needs SDL2 on this computer: make -C tests)"
    return $FAILED
}

SERVERS=()
server() { perl "tests/ftp_integration/$1" "${@:2}" & SERVERS+=($!); }
client() {
    local name=$1 program=$2
    shift 2
    ( timeout 95 "$OUT/$program" "$@" ) > "$OUT/$name.log" 2>&1 &
    NAMES+=("$name")
    PIDS+=($!)
}

ftp_tests() {
    local curl=(-lcurl) dll name
    # MSYS2 has the curl library, but its headers only come with devkitPro.
    dll=$(ls /usr/bin/msys-curl-4.dll /usr/bin/cygcurl-4.dll 2>/dev/null | head -1)
    if [ -n "$dll" ]; then
        mkdir -p "$OUT/include"
        cp -r /opt/devkitpro/portlibs/switch/include/curl "$OUT/include/" || return 1
        curl=("$dll")
    fi
    rm -f "$OUT"/server-*
    for name in transfer scan rescan resume; do
        g++ "${FLAGS[@]}" "-I$OUT/include" '-DAPP_VERSION="test"' "tests/ftp_integration/$name.cpp" \
            source/util/ftp_{client,library,transfer,listing}.cpp source/util/config.cpp "${curl[@]}" -o "$OUT/it-$name" > "$OUT/compile-$name.log" 2>&1 &
        NAMES+=("compile-$name")
        PIDS+=($!)
    done
    collect
    [ $FAILED = 0 ] || return 1

    trap 'kill "${SERVERS[@]}" 2>/dev/null' EXIT
    local port=21220 mode
    server server_file.pl 21210 5000000000 0 "$OUT/server-file.log"
    server server_file.pl 21211 20000000 3000000 "$OUT/server-drop.log"
    for mode in tree ignore cut single deny; do
        server server_tree.pl $port $mode "$OUT/server-$mode.log"
        port=$((port + 1))
    done
    server server_flat.pl 21230 tree 11030 10 "$OUT/server-rescan-tree.log"
    server server_flat.pl 21231 list 300 0 "$OUT/server-rescan-list.log"
    server server_flat.pl 21232 mlsd 300 0 "$OUT/server-rescan-mlsd.log"
    server server_flat.pl 21240 list 300 0 "$OUT/server-resume-list.log"
    server server_flat.pl 21242 tree 4000 4 "$OUT/server-resume-tree.log"
    sleep 1
    client transfer it-transfer 21210 21211 20000000
    client scan-tree it-scan 21220
    client scan-ignore it-scan 21221
    client scan-cut it-scan 21222
    client scan-single it-scan 21223
    client scan-deny it-scan 21224
    collect
    client scan-errors it-scan 21220 21221
    client rescan-tree it-rescan 21230 11030 1 "$OUT/server-rescan-tree.log"
    client rescan-list it-rescan 21231 300 1 "$OUT/server-rescan-list.log"
    client rescan-mlsd it-rescan 21232 300 1 "$OUT/server-rescan-mlsd.log"
    client resume-list it-resume 21240 300 "$OUT/server-resume-list.log" list
    client resume-tree it-resume 21242 4000 "$OUT/server-resume-tree.log" tree
    collect
    return $FAILED
}

package() {
    [ -n "${1:-}" ] || { echo "Usage: tools/dev.sh package NAME"; return 1; }
    [ -f cyberfoil.nro ] || { echo "Build first."; return 1; }
    [ ! -e "../$1" ] || { echo "../$1 exists already, choose another name."; return 1; }
    mkdir -p "../$1/switch/CyberFoil" && cp cyberfoil.nro "../$1/switch/CyberFoil/" && echo "Copy the folder switch in $(cd "../$1" && pwd) to the SD card."
}

case "${1:-}" in
    build) build ;;
    switch)
        shift
        case "${1:-}" in
            build) build DEV_REMOTE=1 ;;
            *) exec perl tools/switch.pl "$@" ;;
        esac ;;
    test) unit_tests ;;
    ftp-test) ftp_tests ;;
    package) package "${2:-}" ;;
    *) sed -n '2,8p' "$SELF"; exit 2 ;;
esac
