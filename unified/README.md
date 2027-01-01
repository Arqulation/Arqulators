# Arqulators

One app for every emulator. It has no emulator in it: it downloads each one's libretro core from that
emulator's GitHub releases, the newest release or the nightly build, and opens each game with the one
for it.

**Load Game** lists every system's games together. The game's folder says which emulator it's for
(`gb`, `nes`, `snes` and so on), or else its file's extension, or what is inside an archive. When
several emulators open such a file (a disc's `.cue`, a `.bin`) and no folder says whose it is, the app
asks once and keeps the answer. If the emulator isn't on the device yet, its page opens to download it,
and then the game starts.

**Emulators**, on the General tab, downloads, updates and removes them. A download is checked against
the SHA-256 GitHub lists for it before it's used, and an emulator that's replaced or removed keeps its
saves and settings.

## Download

The [nightly build](https://github.com/Arqulation/Arqulators/releases/tag/nightly) has the AppImages:
`Arqulators-x86_64.AppImage` for PCs and `Arqulators-aarch64.AppImage` for 64-bit ARM. Make it executable
and start it.

`Arqulators-x86_64.tar` and `Arqulators-aarch64.tar` have the same app with every emulator, each one's newest
release or, while it has none, its nightly build. Unpack it and start the AppImage in it: it installs them
from the `emulators` folder beside it, without going online. **Download All**, on the Emulators page, gets
the same file.

`Arqulators-arm64.apk` is the app for 64-bit ARM Android 7 and later. It downloads its emulators in the same
way. Where an emulator's release has no build for Android yet, its page offers the nightly.

## Where things are

| | |
| --- | --- |
| `~/.local/share/arqulators/cores` | The emulators |
| `~/.config/arqulators` | The app's settings, and each emulator's options and controls |
| `~/.local/share/<emulator>` | Each emulator's saves, states, screenshots and cheats: the same folders its own app uses, so a game's save is there in both |

On Android the emulators and the RetroAchievements login are in the app's own storage, and the rest is in
`arqulators` and each emulator's folder at the top of the shared storage.

## Building

```
cmake -S unified -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
package/appimage/build.sh . && package/appimage/package.sh .
```

`package/android/build.sh unified` makes the APK, in `unified/build-android`.

`pack.sh build-appimage` makes the tars from those AppImages and the emulators' published builds.

`cores/` has a copy of each emulator's `app.cmake`; `update.sh` fetches them again, and
`update.sh arqPCE` adds one. arqCADE has no app of its own, so its file is written here.

## Not in it yet

- Netplay, and what an emulator's own app adds to its core: arqGBA's LCD effects, arqSNES's NTSC and
  PAL filter on the GPU, arqNDS's second display and input movies.
