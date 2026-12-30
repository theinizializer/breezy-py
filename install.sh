#!/usr/bin/env bash
# Build from source. Only an explicit install writes to the Plasma user profile.
set -euo pipefail
cd "$(dirname "$0")"
case "${1:-}" in
    --check) check=1 ;;
    "") check=0 ;;
    *) echo "Usage: ./install.sh [--check]" >&2; exit 2 ;;
esac
if ((!check)) && { ((EUID == 0)) || [[ $(uname -m) != aarch64 ]]; }; then
    echo "Install from a regular user's ARM64 Plasma session. Use --check for a host build." >&2
    exit 1
fi
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
stage="$tmp/stage"
dest="$stage/.local/share/breezy-rayneo"
mkdir -p "$dest/core"
python3 -B rayneo/test_tracking.py
g++ -std=c++17 -O2 rayneo/sensor/test.cpp -lusb-1.0 -o "$tmp/check-imu"
"$tmp/check-imu"
g++ -std=c++17 -O2 -fPIC -shared -pthread -Wl,-z,defs rayneo/sensor/sensor.cpp \
    -lusb-1.0 -o "$dest/libRayNeoArm.so"
cmake -S kwin -B "$tmp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG" -DCMAKE_AUTOGEN_PARALLEL=1 \
    -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DCMAKE_INSTALL_LIBDIR=lib/aarch64-linux-gnu \
    -DBUILD_TESTING=OFF
cmake --build "$tmp/build" --parallel "${JOBS:-1}"
plugins="$stage/.local/lib/aarch64-linux-gnu/qt6/plugins"
for plugin in kwin/effects/plugins/breezy_desktop.so plasma/kcms/breezy_desktop_config.so; do
    file="$tmp/build/bin/$plugin"
    ldd -r "$file" > "$tmp/deps"
    if grep -E 'not found|undefined symbol' "$tmp/deps"; then exit 1; fi
    install -Dm755 "$file" "$plugins/$plugin"
done
effect="$stage/.local/share/kwin/effects/breezy_desktop"
mkdir -p "$effect"
cp -R kwin/src/qml "$effect/"
install -m644 kwin/src/xrdriveripc/*.py "$effect/"
install -m644 rayneo/{client,daemon}.py "$dest/"
install -m644 rayneo/core/*.py "$dest/core/"
install -Dm755 desktop/breezy-rayneo "$stage/.local/bin/breezy-rayneo"
install -Dm644 desktop/breezy-rayneo-env.sh "$stage/.config/plasma-workspace/env/breezy-rayneo.sh"
install -Dm644 -t "$stage/.config/systemd/user" rayneo/rayneo-desktop.{service,socket}
install -Dm644 -t "$stage/.local/share/applications" desktop/*.desktop
install -Dm644 -t "$stage/.local/share/icons/hicolor/scalable/apps" kwin/src/kcm/*.svg
notices="$stage/.local/share/licenses/breezy-py"
install -Dm644 -t "$notices" LICENSE NOTICE.md
install -Dm644 -t "$notices/rayneo" rayneo/LICENSE
install -Dm644 -t "$notices/rayneo/sensor" rayneo/sensor/LICENSE-verncat
python3 -B - "$dest" <<'PY'
import ctypes, sys
from pathlib import Path
directory = Path(sys.argv[1])
sys.path.insert(0, str(directory))
import client, daemon
sensor = ctypes.CDLL(str(directory / 'libRayNeoArm.so'))
for name in ['rn_open', 'rn_read', 'rn_close']:
    getattr(sensor, name)
PY
if ((check)); then
    echo "Host build and staging checks passed on $(uname -m). No files installed."
    exit 0
fi
# Rename each file into place. A running process may still have the old plugin mapped.
while IFS= read -r -d '' src; do
    target="$HOME/${src#"$stage"/}"
    mkdir -p "$(dirname "$target")"
    new=$(mktemp "$target.XXXXXX")
    install -m "$(stat -c %a "$src")" "$src" "$new"
    mv -fT "$new" "$target"
done < <(find "$stage" -type f -print0)
echo 'Installed for the current user. Follow the service and sign-in steps in README.md.'
