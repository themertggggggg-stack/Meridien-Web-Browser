# Building Meridien

Meridien is cross-built from a Linux machine (the author uses Ubuntu under WSL) for AROS x86_64.

## You need

- An AROS x86_64 cross toolchain (GCC 13, `x86_64-aros-g++`) and the AROS SDK headers.
- The WebKit source at tag `webkitgtk-2.54.6`, with this repository's patches applied:
  ```
  git clone https://github.com/WebKit/WebKit.git webkit-new
  cd webkit-new
  git checkout 57bd049a46a
  git am /path/to/webkit-patches/00*.patch
  git apply /path/to/webkit-patches/9999-uncommitted-changes.patch
  ```
- The static libraries listed in `THIRD_PARTY.md`, cross-built for AROS into a sysroot (Cairo, Pixman, Fontconfig, FreeType, HarfBuzz, ICU, libxml2, libxslt, Expat, SQLite, libcurl, OpenSSL, libpsl, zlib, libpng, libjpeg, libwebp, Zstandard, liblzma, libiconv).
- WebCore, JavaScriptCore, PAL, WTF and bmalloc built as static libraries from the patched WebKit tree with CMake and an AROS toolchain file.

## Build

`src/build_engine.sh` compiles Meridien's own files and links everything into the `Meridien` program. It reads the WebKit build flags from the CMake build directory and uses these paths, which you must change for your machine:

| In the script | Meaning |
|---|---|
| `~/webkit-port/sanp-build` | the WebKit CMake build directory |
| `~/webkit-port/sysroot` | the sysroot with the static libraries and headers |
| `~/webkit-port/embed` | the work drawer for the generated files |
| `~/meridian/bin13/x86_64-aros-g++` | the cross compiler |
| `/mnt/c/Source Codes/mrd` | where the Meridien sources live (this repository's `src/`) |

The result is a single static executable of about 200 MB. Put it in a drawer with `cacert.pem`, `Meridien.info` and the `fonts/` drawer (Open Sans) and run `Install_Meridien` from the release.
