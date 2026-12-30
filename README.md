<p align="center">
  <img src="docs/meridien-logo.png" alt="Meridien" width="160">
</p>

<h1 align="center">Meridien Web Browser</h1>

<p align="center">
  The web browser of <b>SanpOS</b> (AROS x86_64), drawn by <b>WebKit 2.54.6</b>.<br>
  Made by <b>NAZMERTSdev</b> together with <b>Claude (Anthropic)</b>.
</p>

---

**Meridien Web Browser** is a web browser for **AROS** (x86_64). Pages are drawn by a port of **WebKit 2.54.6** (the WebKitGTK release) running on AROS, with Meridien's own native interface on top.

*Made for SanpOS (AROS Distro).*

## Requirements

- AROS x86_64 with ABI v11 (made for and tested on SanpOS, an AROS distro)
- A network connection and a few hundred MB of free RAM (the program is about 210 MB)

## Features

- WebKit rendering: HTML5, CSS and JavaScript
- Tabs and new windows
- Downloads panel
- Favicons and favourites
- Dark and light mode following the Zune colours
- Page inspector
- Google as the default start page and search
- Opens a start page or a local `.html` file given as an argument (used by Directory Surfer)

**Known gaps:** YouTube video playback, saved passwords, persistent cookies, find in page. Opening local `.html` files from Directory Surfer is not fully tested yet.

## Download for AROS

1. Download `Meridien_SanpOS.zip` from the Releases page and unpack it on AROS.
2. In the unpacked drawer run `Execute Install_Meridien`.
3. Meridien is installed in `SYS:Utilities/Meridien`.

## What is in this repository

| Drawer | What |
|---|---|
| `src/` | Meridien's interface (`meridien_ui.c`), the engine glue (`engine_tail.cpp`, `meridien_engine.h`, `ui_entry.cpp`, `sanp_*.cpp`), artwork headers and `build_engine.sh` |
| `webkit-patches/` | The changes to WebKit 2.54.6 (`57bd049a46a`, tag `webkitgtk-2.54.6`) that make it build and run on AROS, as `git format-patch` files, plus one patch with the latest uncommitted changes |
| `docs/` | Pictures for this page |
| `LICENSE` | GNU LGPL 2.1 |
| `THIRD_PARTY.md` | The libraries inside the program and their licences |
| `licenses/` | The full licence texts of those libraries |
| `BUILDING.md` | How to build Meridien |

## Building

You need the AROS x86_64 cross toolchain and the WebKit tree with `webkit-patches/` applied (`git am`). `src/build_engine.sh` is the script used for the releases. It contains the paths of the author's build machine (`~/webkit-port`, `~/meridian`) and has to be adapted.

## Licence

Meridien's own code is under the GNU Lesser General Public License 2.1 (see `LICENSE`). WebKit is copyright Apple Inc. and the WebKit contributors and stays under the licences of its source files. The patches here are under the same terms as the files they change.

Meridien is an independent project and is not part of AROS itself.

Copyright (C) 2026 Nazmi Mert Ertas (Matt Ertas), NAZMERTSdev.
