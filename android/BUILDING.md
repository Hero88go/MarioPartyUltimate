# Android

Built on Windows from a tree already built there (BUILDING.md's steps 1 to 5), with the Android NDK 27, SDL 2.30.3 and
FreeType 2.13.2 built for arm64-v8a.

1. `python tools/gen_mp1_hvq.py`: Mario Party's board pictures are decoded in the app itself, as an app starts no helper program.
2. Configure `src` with the NDK's toolchain file, `-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DMP_READY=ON`,
   `-DMPU_HOST_TOOLS=<the Windows build's folder>` and `-DMPU_HOST_PYTHON=<python>`, and build `MarioParty3Recompiled`:
   `libmain.so` and `libcurl.so`.
3. The app is `android/app` with SDL's own Java classes, those two and `libSDL2.so`, and in its assets `game/` (the Windows
   release's `assets` folder and `recompcontrollerdb.txt`) and `files.txt`, a list of what is in it.

It plays online with the Windows and Linux versions of the same number.
