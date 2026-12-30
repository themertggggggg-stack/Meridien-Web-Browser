# Third-party software in Meridien

The Meridien program is one static executable. It contains the following software, each under its own licence. The full licence texts are in the [`licenses/`](licenses) drawer, and the release zip carries the same drawer. Meridien's own code (`src/`) is under the LGPL-2.1 (see `LICENSE`).

| Component | Version | Licence | Text in `licenses/` |
|---|---|---|---|
| WebKit (WebCore, JavaScriptCore, PAL, WTF, bmalloc), ported to AROS | 2.54.6 (WebKitGTK) | LGPL-2.0+ and BSD-2-Clause, per source file. The AROS patches are in `webkit-patches/`. | `WebKit-WebCore-LGPL-2.1.txt`, `WebKit-WebCore-LGPL-2.txt`, `WebKit-Apple-BSD.txt` |
| Cairo | 1.16.0 | LGPL-2.1 or MPL-1.1 | `Cairo-LGPL-2.1.txt`, `Cairo-MPL-1.1.txt` |
| Pixman | 0.42.2 | MIT | `Pixman-MIT.txt` |
| Fontconfig | | MIT-style | `Fontconfig.txt` |
| FreeType | 2.14.1 | FreeType Licence (BSD-style) or GPL-2.0 | `FreeType-FTL.txt` |
| HarfBuzz | 15.2.0 | MIT | `HarfBuzz-MIT.txt` |
| ICU | 74.2 | Unicode License | `ICU-Unicode.txt` |
| libxml2 | 2.9.9 | MIT | `libxml2-MIT.txt` |
| libxslt / libexslt | | MIT | `libxslt-MIT.txt` |
| Expat | | MIT | `Expat-MIT.txt` |
| SQLite | 3.48.0 | Public domain (no licence text) | |
| libcurl | 7.76.0 | curl licence (MIT-style) | `libcurl.txt` |
| OpenSSL | 1.1.0h | OpenSSL licence and SSLeay licence | `OpenSSL-1.1.0h-LICENSE.txt` |
| libpsl | 0.23.3 | MIT | `libpsl-MIT.txt` |
| zlib (Chromium's copy) | 1.3.1 | zlib licence | `zlib-chromium.txt` |
| libpng | 1.6.48 | libpng licence | `libpng.txt` |
| libjpeg (IJG) | 9f | IJG licence | `libjpeg-IJG-README.txt` |
| libwebp (with demux) | | BSD-3-Clause | `libwebp-BSD-3-Clause.txt` |
| Zstandard | 1.5.7 | BSD-3-Clause or GPL-2.0 | `Zstandard-BSD-3-Clause.txt` |
| liblzma (XZ Utils) | 5.8.1 | 0BSD / public domain | `XZ-0BSD.txt` |
| GNU libiconv | | LGPL-2.1 | `GNU-libiconv-LGPL-2.1.txt` |
| Open Sans (fonts, in `fonts/`) | 1.10 | Apache-2.0 | `OpenSans-Apache-2.0.txt` |
| CA certificate bundle (`cacert.pem`) | | MPL-2.0 (Mozilla) | `cacert-MPL-2.0.txt` |
| AROS headers and libraries | | AROS Public License 1.1 | `AROS-Public-License.txt` |

Credits the licences ask for:

- FreeType: *Portions of this software are copyright (C) The FreeType Project (www.freetype.org). All rights reserved.*
- libjpeg: *This software is based in part on the work of the Independent JPEG Group.*
- OpenSSL 1.1.0h: *This product includes software developed by the OpenSSL Project for use in the OpenSSL Toolkit (https://www.openssl.org/), and cryptographic software written by Eric Young (eay@cryptsoft.com).*

Where a component is LGPL and is linked statically (WebCore, JavaScriptCore, Cairo, GNU libiconv), you can relink Meridien with a modified version of it. The Meridien sources, the WebKit patches and `src/build_engine.sh` are published in this repository for that purpose; see `BUILDING.md`.

The GPL alternatives of the dual-licensed components (FreeType, Zstandard) are not used: the permissive licence applies. The versions of Fontconfig, libxslt, Expat, libwebp and GNU libiconv are not recorded here because they were not read from the build.

Known issue (not a licence matter): OpenSSL 1.1.0h, libcurl 7.76.0 and libxml2 2.9.9 are old releases without current security fixes. Updating them is planned.
