<div align="center">
<img src="data/icons/hicolor/scalable/apps/io.github.vani_tty1.bitrate.svg" alt="bitrate logo" width="128"/>
</div>

[![GitHub Release](https://img.shields.io/github/v/release/vani-tty1/bitrate)](https://github.com/vani-tty1/bitrate/releases)
[![Build Bundle](https://github.com/vani-tty1/bitrate/actions/workflows/build-ci.yaml/badge.svg)](https://github.com/vani-tty1/bitrate/actions/workflows/build-ci.yaml)
[![Copr build status](https://copr.fedorainfracloud.org/coprs/vaniiiiii/bitrate/package/bitrate/status_image/last_build.png)](https://copr.fedorainfracloud.org/coprs/vaniiiiii/bitrate/package/bitrate/)

# bitrate

A speedtest app using [LibreSpeed](https://librespeed.org/) servers.

Bitrate tries to follow the [GNOME Human Interface Guidelines](https://developer.gnome.org/hig/),
particularly the principle that the best apps do one thing and do it well.

## Install

>NOTE: To try the latest build, download the Flatpak bundle from the artifacts of the most recent 
successful run on the [Github Actions](https://github.com/vani-tty1/bitrate/actions) page.
Snapshot builds are expected to be buggy, unpolished, and sometimes even crash unexpectedly.
The current status of the latest build is a work-in-progress and does not reflect the stability,
features, or final state of the official release build.

### Other packaging formats

[![Packaging status](https://repology.org/badge/vertical-allrepos/bitrate.svg)](https://repology.org/project/bitrate/versions)

## Building from source

```bash
meson setup build -Dprofile=development
meson compile -C build
glib-compile-schemas --targetdir=build data
GSETTINGS_SCHEMA_DIR=$PWD/build ./build/src/bitrate
```

To test without a network connection, run the local stand-in
`build-aux/mock-librespeed.py` and enter its URL (http://127.0.0.1:8000) under
**Server → Custom server URL**. The same field works for any
LibreSpeed server you want to test against.

## License

[![Large GPLv3 logo with “Free as in Freedom”](https://www.gnu.org/graphics/gplv3-with-text-136x68.png)](http://www.gnu.org/licenses/gpl-3.0.en.html)

```bash
Copyright 2026 Giovanni Rafanan

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.
 
SPDX-License-Identifier: GPL-3.0-or-later
```
## Code of Conduct

All contributors are expected to uphold the [Code of Conduct](CODE_OF_CONDUCT.md).
Before submitting your first dispatch, please also consult the [Contributor Field Manual](CONTRIBUTING.md).
