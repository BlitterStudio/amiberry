# How to contribute to Amiberry

We'd be really happy to get more people involved in the project! If you want to help, please follow these guidelines.

If you haven't already, come find us in one of these platforms:

* [Amiberry Discord server](https://discord.gg/wWndKTGpGV)
* [Amiberry Facebook page](https://fb.me/amiberry.emulator)

## If you found a bug

Bug reporting is an important part of making Amiberry better. If you believe you have found a bug, then please follow these steps:

* **Ensure the bug has not already been reported.** Check the existing Github [Issues](https://github.com/BlitterStudio/amiberry/issues).

* If you're unable to find an open issue that addresses the problem, [open a new one](https://github.com/BlitterStudio/amiberry/issues/new). 
Be sure to include a **title and clear description**, as much relevant information as possible and **steps to recreate** the problem.

* Please use the relevant **bug report template** to create the issue. It was designed to help you fill in what we need, in order to locate
the source of the problem and find a solution in the best way possible.

## Did you write a patch that fixes a bug?

* Open a new Github Pull Request with the patch.

* Ensure the PR description clearly describes the problem and solution. Include the relevant issue number if applicable.

* Please use the **pull request template** when submitting a PR.

* Please ensure that all your commits are atomic (one feature per commit).

## Do you have a request for a new feature?

* New feature ideas are welcome, but please keep in mind they will usually take lower priority over fixing bugs. An exception to that rule 
might be that it's something quite easy to implement.

## Do you intend to add a new feature or change an existing one?

* Suggest your change in one of the Amiberry pages above and start writing your code.

* Please do not open an issue on Github until you have collected positive feedback about the change. Someone else might already be working
on something similar, or perhaps this change could create a problem you haven't predicted.

## Dependency updates

* Renovate opens pull requests for the pinned dependencies every Monday: SDL3 and SDL3_image, the libraries
`cmake/Dependencies.cmake` fetches from GitHub, FFmpeg and OpenSSL for the macOS builds from source, the Windows
llvm-mingw toolchain, the QEMU-UAE plugin release in the CI workflow and download scripts, zlib for the libretro
aarch64 cross build, the GitHub Actions, the Android Gradle dependencies and the git submodules. `renovate.json`
lists them. Major updates wait for approval on the dependency dashboard issue. Runner labels and container images
are not updated.

* A few pins carry a checksum and are updated by hand: mpg123 and libmpeg2 in `cmake/Dependencies.cmake`, the
SDL3_image tarball and libserialport source RPM in the AlmaLinux job, and the AppImage tools and QEMU-UAE plugin
archives in `packaging/appimage/dependencies.env`.

## Regression checks

`tests/run_tests.sh` runs the test suite. Pass a built binary (`tests/run_tests.sh build/amiberry`) to also run
the tests that start the emulator.

These checks need no Kickstart ROMs or disk images:

```sh
bash tests/test_amitorture_regressions.sh  # CPU flags and exception frames, CIA timers, events, 68030 ATC,
                                           # sprites, AGA collisions, RTC (the x86 JIT flag check runs on x86-64 only)
bash tests/test_frame_pacing.sh            # frame pacing, scheduler overshoot margins, PAL/NTSC deadlines
python3 tests/fpu_exception_regressions_test.py
python3 tests/fpu_frame_regressions_test.py
python3 tests/fpu_jit_compiler_regressions_test.py
```

These run a built emulator on a synthetic ROM and compare the interpreter with the JIT: FPU condition
predicates and integer CCR preservation, FMOVECR and FMOVE/FMOVEM loads in every rounding mode, and the
FSAVE frame after a compiled loop.

```sh
python3 tests/fpu_predicates_live_test.py build/amiberry
python3 tests/fpu_jit_loads_live_test.py build/amiberry
python3 tests/fpu_jit_self_loop_live_test.py build/amiberry
```

The emulated RTC counts emulated (chipset) time, so it stays in step with the CIAs and the beam when emulation
runs slower or faster than real time. It starts at the host clock, re-anchors to it on reset, state restore,
pause and warp, and slews towards it by at most 1 % while running (`src/rtc.cpp`). The RTC tests in
`tests/amitorture_regressions_test.py` check this behaviour; update them with any change to it.

The interpreter handlers and the x86-64 JIT translators are generated and checked in. After changing
`src/gencpu.cpp` or `src/jit/x86_64/gencomp.cpp`, regenerate their outputs and commit them: CMake does not run
these generators.

The opcode compilers of the ARM64 JIT (`compemu_arm.cpp`, `compstbl_arm.cpp` and `comptbl_arm.h` in `src/jit/arm`)
are generated too. Do not edit them: change `src/jit/arm/gencomp_arm.cpp`, run
`tests/test_arm64_jit_generator.sh --update` and commit the result. The test suite runs the same script without
`--update`, which fails if the generator and these files do not match.

## Did you write something that adds new features/functionality to Amiberry?

* Open a new Github Pull Request with your changes.

* Ensure the PR description clearly describes what your changes are designed to improve. Include the relevant issue number if applicable.

* Please use the **pull request template** when submitting a PR.

* Please ensure that all your commits are atomic (one feature per commit).


