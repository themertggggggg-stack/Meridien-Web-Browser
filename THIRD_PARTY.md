# Third-party software in Meridien

The Meridien program is one static executable. It contains the following software, each under its own licence. Meridien's own code (`src/`) is under the LGPL-2.1 (see `LICENSE`).

| Component | Version | Licence |
|---|---|---|
| WebKit (WebCore, JavaScriptCore, PAL, WTF, bmalloc), ported to AROS | 2.54.6 (WebKitGTK) | LGPL-2.0+ and BSD-2-Clause, per source file. The AROS patches are in `webkit-patches/`. |
| Cairo | | LGPL-2.1 or MPL-1.1 |
| Pixman | | MIT |
| Fontconfig | | MIT-style (Fontconfig licence) |
| FreeType | | FreeType Licence (BSD-style, requires credit) or GPL-2.0. *Portions of this software are copyright (C) The FreeType Project (www.freetype.org). All rights reserved.* |
| HarfBuzz | 15.2.0 | MIT (Old MIT) |
| ICU | 74.2 | Unicode License |
| libxml2 / libxslt / libexslt | libxml2 2.9.9 | MIT |
| Expat | | MIT |
| SQLite | 3.48.0 | Public domain |
| libcurl | 7.76.0 | curl licence (MIT-style) |
| OpenSSL | see note below | OpenSSL licence and SSLeay licence (before 3.0), Apache-2.0 (3.0 and later) |
| libpsl | 0.23.3 | MIT |
| zlib | 1.3.1 | zlib licence |
| libpng | 1.6.48 | libpng licence |
| libjpeg | | IJG licence. *This software is based in part on the work of the Independent JPEG Group.* |
| libwebp (with demux) | | BSD-3-Clause |
| Zstandard | | BSD-3-Clause or GPL-2.0 |
| liblzma (XZ Utils) | | 0BSD / public domain |
| GNU libiconv | | LGPL-2.1 |
| Open Sans (fonts, in `fonts/`) | | SIL Open Font License 1.1 |
| CA certificate bundle (`cacert.pem`) | | MPL-2.0 (Mozilla) |
| AROS headers and libraries | | AROS Public License 1.1 |

OpenSSL (before 3.0): this product includes software developed by the OpenSSL Project for use in the OpenSSL Toolkit (https://www.openssl.org/), and cryptographic software written by Eric Young (eay@cryptsoft.com).

Where a component is LGPL and is linked statically (WebCore, JavaScriptCore, Cairo, GNU libiconv), you can relink Meridien with a modified version of it. The Meridien sources, the WebKit patches and `src/build_engine.sh` are published in this repository for that purpose.

Versions are given only where they were read from the headers used for the build. Copy the licence texts of the components above into your distribution when you redistribute Meridien.
