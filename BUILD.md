# Building GΔGE 0.0.10 beta

This archive is the source of GAGE_0.0.10_beta.sis (sha256 a095496208ecad9bf93308e2251b757ce3f1fcd2fbdc212c07ecc212b658c830).
Some comment lines were reworded compared with the tree that built it (no code change).
tools/gen_ui_sounds.py makes the eight interface sounds; tools/skins/ makes the Classic and QD skins (run gen_skin_photo3.py from a folder
next to which photo_v3/ will be written; needs Python, numpy, Pillow, Playwright with a local Chrome or Edge).

## What you need (not included)
- A Symbian^3 / Belle build environment: Symbian GCCE (CodeSourcery arm-2012.03), Qt 4.7.4 SDK for Symbian, `qmake`, `makesis`, `signsis`.
  We run it in a container image called `an1-symbian:1`; the image is not part of this archive.
- A signing certificate and key of your own. The key we signed with is private and is not included. Any self-signed certificate works
  for the capabilities used (LocalServices ReadUserData WriteUserData UserEnvironment).

## Steps
1. Put the archive at `<ROOT>/` so that `<ROOT>/src/app/build_ngage.sh` exists.
2. Set `ROOT`, and in `src/app/build_ngage.sh` point `APP` (toolchain), `SIGN` (certificate and key) and `GOS` (folder holding `build/build_inner.sh` from this archive) to your own locations.
3. `ROOT=<ROOT> VER=0,0,10 bash src/app/build_ngage.sh`  ->  `<ROOT>/out/NGage.sis`.

The build date and time are compiled into the binary and the SIS is signed at build time, so a rebuild is not byte-identical to the released file.
