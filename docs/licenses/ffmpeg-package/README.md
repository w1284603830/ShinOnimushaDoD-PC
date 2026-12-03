# Licenses of the FFmpeg package

The game plays its movies with FFmpeg's prebuilt LGPL package
`ffmpeg-n7.1-241205-lgpl-amd64-shared.zip` from
[System233/ffmpeg-msvc-prebuilt](https://github.com/System233/ffmpeg-msvc-prebuilt) (pinned in
`third_party/sources.lock.json`, SHA256-checked). Its DLLs are copied next to `dod.exe` unmodified. The package
ships the libraries below, as DLLs or built into the FFmpeg DLLs; versions are from the package's pkg-config files,
the license texts from each project's release tag.

| Component | Version | In the game folder | License | Files here |
|---|---|---|---|---|
| [FFmpeg](https://ffmpeg.org) | n7.1 (libavcodec 61.19.100) | `avcodec-61.dll`, `avdevice-61.dll`, `avfilter-10.dll`, `avformat-61.dll`, `avutil-59.dll`, `swresample-5.dll`, `swscale-8.dll` | LGPL-2.1-or-later | `FFmpeg-LICENSE.md`, `FFmpeg-COPYING.LGPLv2.1.txt` |
| [Brotli](https://github.com/google/brotli) | 1.0.9 | `brotlicommon.dll`, `brotlidec.dll`, `brotlienc.dll` | MIT | `brotli-LICENSE.txt` |
| [FreeType](https://freetype.org) | 2.13.3 | `freetype.dll` | FreeType License (FTL) | `freetype-LICENSE.TXT`, `freetype-FTL.TXT` |
| [HarfBuzz](https://github.com/harfbuzz/harfbuzz) | 10.1.0 | `harfbuzz.dll` | Old MIT | `harfbuzz-COPYING.txt` |
| [libjxl](https://github.com/libjxl/libjxl) | 0.12.0 | `jxl.dll`, `jxl_cms.dll`, `jxl_threads.dll` | BSD-3-Clause (+ patent grant) | `libjxl-LICENSE.txt`, `libjxl-PATENTS.txt` |
| [Highway](https://github.com/google/highway) | 1.2.0 | (in libjxl) | Apache-2.0 or BSD-3-Clause | `highway-LICENSE.txt`, `highway-LICENSE-BSD3.txt` |
| [libwebp](https://chromium.googlesource.com/webm/libwebp) (incl. sharpyuv) | 1.4.0 | `libwebp*.dll`, `libsharpyuv.dll` | BSD-3-Clause (+ patent grant) | `libwebp-COPYING.txt`, `libwebp-PATENTS.txt` |
| [OpenEXR](https://github.com/AcademySoftwareFoundation/openexr) | 3.3.2 | `OpenEXR-3_3.dll`, `OpenEXRCore-3_3.dll`, `OpenEXRUtil-3_3.dll`, `Iex-3_3.dll`, `IlmThread-3_3.dll` | BSD-3-Clause | `OpenEXR-LICENSE.md` |
| [Imath](https://github.com/AcademySoftwareFoundation/Imath) | 3.1.12 | `Imath-3_1.dll` | BSD-3-Clause | `Imath-LICENSE.md` |
| [zlib](https://zlib.net) | 1.3.1 | `zlib1.dll` | Zlib | `zlib-LICENSE.txt` |
| [libvpx](https://chromium.googlesource.com/webm/libvpx) | 1.15.0 | (in FFmpeg) | BSD-3-Clause (+ patent grant) | `libvpx-LICENSE.txt`, `libvpx-PATENTS.txt` |
| [libass](https://github.com/libass/libass) | 0.17.3 | (in FFmpeg) | ISC | `libass-COPYING.txt` |
| [FriBidi](https://github.com/fribidi/fribidi) | 1.0.16 | (in FFmpeg) | LGPL-2.1-or-later | `fribidi-COPYING.txt` |
| [nv-codec-headers](https://github.com/FFmpeg/nv-codec-headers) | 12.2.72.0 | (in FFmpeg) | MIT | `nv-codec-headers-LICENSE.txt` |
| [SDL2](https://libsdl.org) | 2.30.9 | `SDL2.dll` | Zlib | in the package (`licenses/SDL2/LICENSE.txt`) and in `third_party/src/SDL2-2.30.9` |

The source code of FFmpeg n7.1 is at <https://github.com/FFmpeg/FFmpeg/tree/n7.1>; the package's build recipe at
<https://github.com/System233/ffmpeg-msvc-prebuilt>.
