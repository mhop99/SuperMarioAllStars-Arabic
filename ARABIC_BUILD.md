# Arabic Android build

This source tree is the `Darhkfox/SuperMarioAllStars` project contained in the supplied
`SuperMarioAllStars-1.2.1.zip`. It is not the same repository as the separately supplied
`mhop99/mario-tv` URL.

## What changed

- Added Arabic translations for the launcher, menus, options, confirmations, ROM prompts,
  and common notifications in `src/app/menu.cpp`.
- Added an Android whole-line text rasteriser in `SmasActivity.java`. Android's text layout
  engine performs Arabic joining and bidirectional layout before the glyphs are sent to
  the OpenGL renderer.
- Updated `video_gles.cpp` to render Arabic strings as complete shaped text runs. The
  original glyph atlas remains in use for Latin text and the retro pixel-font artwork.
- Kept the `armeabi-v7a` ABI alongside `arm64-v8a` and `x86_64`, matching the 32-bit ARM
  native libraries in the supplied APK and retaining compatibility with older Android TVs.
- Added `.github/workflows/android-arabic.yml` to build the Android APK from GitHub Actions.

## Build the APK

1. Push this source tree to the GitHub repository you want to use.
2. Open **Actions** on GitHub.
3. Select **Android Arabic APK** and press **Run workflow**.
4. When the run finishes, download the artifact named
   `SuperMarioAllStars-Arabic-Android`.

The workflow downloads the exact SDL2 2.32.10 source archive and verifies its SHA-256
checksum before building.

## Important testing note

The workflow builds the Arabic variant with a separate package ID (`com.darhkfox.allstars.arabic`)
so it can be installed beside the original app instead of requiring its private signing key.
The APK has not been compiled or tested on a TV in this environment because the local
Android SDK/NDK and the SDL2 source dependency are not installed. GitHub Actions is wired
up to perform that build, but the produced APK still needs to be installed and visually
checked on the target Android device. Arabic shaping is implemented through Android's
`StaticLayout` API (minimum app API is 23), but spacing and right-to-left alignment should
be checked in the actual launcher and menus before calling the translation final.
