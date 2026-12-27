# Building for release and for ARM

Everything is built with one set of compilers: Debian 11's GCC 10, whose glibc (2.31) is old enough
for the handhelds. `package/appimage/Dockerfile` is the recipe for them, with 64-bit and 32-bit ARM
cross compilers, a static SDL2, the AppImage tools and ccache. Nothing depends on another system's
build tree. All of these are run from an emulator's folder.

| To make | Run |
| --- | --- |
| Release cores (x86-64 and 64-bit ARM) | `arqulators/package/toolchain/run.sh arqulators/package/cores/build.sh 1.0 arq_nes` |
| The 32-bit ARM core | the same, with `ARCHES=armv7` in front |
| The AppImages | `arqulators/package/appimage/build.sh`, then `package.sh` beside it |
| The APK | `arqulators/package/android/build.sh` |

The nightly builds install the same packages with `package/cores/deps.sh`.

## ARM compilers without Docker

For everyday builds, copy the container's compilers to a folder once (about 2 GB):

    arqulators/package/toolchain/local.sh ~/arq-toolchain
    cmake -B build-a64 -DCMAKE_TOOLCHAIN_FILE=~/arq-toolchain/aarch64.cmake -DCMAKE_BUILD_TYPE=Release
    cmake -B build-a32 -DCMAKE_TOOLCHAIN_FILE=~/arq-toolchain/armv7.cmake -DCMAKE_BUILD_TYPE=Release

## ccache

The container and the local ARM compilers use ccache by themselves (the local ones when it's
installed). For a build for this computer, add `-DCMAKE_C_COMPILER_LAUNCHER=ccache
-DCMAKE_CXX_COMPILER_LAUNCHER=ccache`, or set those two names in the environment. To share results
between checkouts in different folders, set `base_dir` to the folder above them and `hash_dir = false`
in ccache's configuration.

Compare speed only between builds from the same compiler.
