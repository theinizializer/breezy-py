# Breezy Py for Raspberry Pi 5

A head-tracked KDE desktop for **Raspberry Pi 5, Debian 13 ARM64 and RayNeo glasses**. The Python service reads the sensor through a small C++ libusb library. The Breezy KWin effect uses those readings to move the virtual desktop as you turn your head.

This is the **RayNeo Pi 2** software revision for the Pi 5. The [x86-64 desktop edition](https://github.com/theinizializer/breezy-desktop) uses a separate vendor SDK. This ARM64 build reads USB packets directly.

| Ready to enable XR | Motion and calibration |
| --- | --- |
| ![Pi control panel recognizing RayNeo Glass with XR off](docs/general.png) | ![RayNeo sensor settings with the response control and calibration actions](docs/sensor.png) |

These images show the actual settings panel with simulated sensor data. The displayed rate illustrates the interface. Performance on a physical Raspberry Pi depends on the connected hardware and software.

## Before you build

Use a **64-bit** Debian 13 system with KDE Plasma 6 and a Wayland session. The reference Raspberry Pi configuration uses KWin 6.3.6. Build against your installed KWin version. The sensor reader expects USB ID `1bbb:af50` and needs a data connection in addition to video.

```sh
uname -m
echo "$XDG_SESSION_TYPE"
lsusb -d 1bbb:af50
```

Look for `aarch64`, `wayland` and the glasses, respectively. If `lsusb` is missing, install `usbutils`.

## Build and install

On a Plasma installation, install the development packages and helper applications with

```sh
sudo apt update
sudo apt install git build-essential cmake ninja-build extra-cmake-modules pkg-config \
  python3 libusb-1.0-0-dev libepoxy-dev libxcb1-dev kwin-dev \
  qt6-base-dev qt6-declarative-dev qt6-tools-dev-tools qt6-wayland-dev \
  qml6-module-qtquick3d qml6-module-qtquick3d-helpers \
  libkf6config-dev libkf6configwidgets-dev libkf6coreaddons-dev \
  libkf6globalaccel-dev libkf6i18n-dev libkf6kcmutils-dev libkf6kcmutils-bin \
  libkf6windowsystem-dev libkf6xmlgui-dev kdialog qdbus-qt6 usbutils
git clone https://github.com/theinizializer/breezy-py.git
cd breezy-py
./install.sh
```

Run the script as your regular Plasma user. It runs the Python tracking tests, checks the C++ packet reader, compiles both KDE plugins and stages the files before copying them into your own profile. One build job is used by default to limit memory use. To check compilation without installing, run `./install.sh --check`.

### Give the active desktop user access to the sensor

If the user already has read and write access to the USB device, skip this step. Otherwise review the [device rule](desktop/70-breezy-rayneo.rules) and install it, then disconnect and reconnect the glasses.

```sh
sudo install -Dm644 desktop/70-breezy-rayneo.rules /etc/udev/rules.d/70-breezy-rayneo.rules
sudo udevadm control --reload-rules
```

### Start the local service

If you previously used `xr-driver.service`, turn off XR and run `systemctl --user disable --now xr-driver.service` first. The two drivers compete for the same sensor.

```sh
systemctl --user daemon-reload
systemctl --user enable --now rayneo-desktop.socket rayneo-desktop.service
```

Sign out of Plasma and back in. This loads the user plugin directory and makes the launcher available. In **System Settings → Desktop Effects**, check that **Breezy Desktop** is enabled.

## First use

1. Open **Breezy Desktop** from the application menu. Keep the glasses still for the first second.
2. Wait for **RayNeo Glass · pronto**. Look straight ahead and select **Generale → Effetto XR attivo**.
3. Press **Ctrl + Meta + Space** to recenter. Use **Ctrl + Meta + Enter** to switch Follow mode and **Ctrl + Meta + Backslash** to turn XR off.
4. Open **RayNeo controls** (*Controlla RayNeo*) for quick access to activation, recentering and shutdown. The panel and diagnostics use Italian labels.

For a responsive setup, try a **2°** follow threshold and a **150 ms** response time. Higher thresholds let you look around more before the display starts following. Recenter after each calibration. Tracking measures yaw, pitch and roll, so the view responds to rotation and does not track translation.

## If tracking does not start

```sh
~/.local/bin/breezy-rayneo --test
systemctl --user status rayneo-desktop.socket rayneo-desktop.service
journalctl --user -b -u rayneo-desktop.service -n 40
```

The test command checks the local service and may start or restart it. For the interactive check, use `~/.local/bin/breezy-rayneo --diagnosi`.

| Symptom | What to check |
| --- | --- |
| The display works but no rate appears | Check the USB data cable, power, device permissions and whether the glasses are awake. |
| The sensor is ready but XR is disabled | Check that Plasma loaded the effect. After a KWin upgrade, rerun `./install.sh` and sign in again. |
| The panel cannot reach the service | Inspect `~/.local/state/breezy-rayneo/pannello.txt` and `ultimo-controllo.txt`. Remove personal details before sharing logs. |
| You want to stop the service | Switch XR off, then run `systemctl --user disable --now rayneo-desktop.service rayneo-desktop.socket` and disable the effect in Plasma. |

## How the Pi edition works

The service publishes a short-lived status file at `$XDG_RUNTIME_DIR/rayneo-desktop/panel-v2.json`. The panel checks its age and owner, then uses the local socket if the file is stale or missing. All control requests use the socket. KWin reads motion frames separately from `/dev/shm/breezy_desktop_imu`. Preferences live in `~/.config/rayneo-desktop/breezy-local.json`.

## Testing and license

Run `python3 -B rayneo/test_tracking.py` for the hardware-independent tests. The host build and panel checks used x86-64 with simulated input, including both the status file and socket paths. A complete test on physical Pi 5 hardware remains outstanding.

The KWin integration is distributed under [GPLv3](LICENSE). The independent RayNeo code is available under [MIT](rayneo/LICENSE). The USB reader also carries the [original MIT notice](rayneo/sensor/LICENSE-verncat). See [source credits and changes](NOTICE.md).
