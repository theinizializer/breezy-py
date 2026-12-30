# Source and license notices

This is an independent RayNeo adaptation of [Breezy Desktop 2.13.1](https://github.com/wheaney/breezy-desktop/tree/5775d63cdedb696171970cec7d69aacb479ce3d9) by Wayne Heaney. The original KWin metadata credits Wayne Heaney <wayne@xronlinux.com>. The KWin effect and settings module are distributed under the [GNU General Public License, version 3](LICENSE). The two QML images `calibrating.png` and `custom_banner.png` come from [Sombrero](https://github.com/wheaney/sombrero/tree/6d90aa8621bebae07c870940c1a728559bf19141) under the same license.

Changes through 30 December 2026 include a local socket transport, a RayNeo control panel, head tracking, follow controls, drift calibration, and revised package metadata. The complete integration is distributed under GPLv3. The separate RayNeo driver, client and tests under `rayneo/` are also available under the [MIT license](rayneo/LICENSE). Keep the applicable notices when redistributing these components.

This edition adds an ARM64 USB reader, a recent-state cache with a socket fallback and desktop diagnostics for the Raspberry Pi 5. The reader uses the USB protocol from [RayNeo Air 3S Pro OpenVR](https://github.com/verncat/RayNeo-Air-3S-Pro-OpenVR/tree/c580918). Its [original MIT notice](rayneo/sensor/LICENSE-verncat) applies alongside the local MIT notice.
