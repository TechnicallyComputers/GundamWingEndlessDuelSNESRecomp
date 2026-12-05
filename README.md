# Gundam Wing Endless Duel

A SNES recompile with localization, widescreen, flash reduction and netplay.
The launcher asks for the original Japanese game ROM and validates it. Mods
are managed on the shared Mods page; the ROM file stays unchanged.

Clone recursively, then use the engine build entry:

```sh
python snesrecomp/tools/build_game.py --title . --rom /path/to/original.sfc \
  --build-dir /work/build/gwed --cache /work/cache/snesrecomp
```

Release packaging uses the same engine:

```sh
python snesrecomp/tools/package_game.py --title . --rom /path/to/original.sfc \
  --build-dir /work/build/gwed-release --cache /work/cache/snesrecomp \
  --stage /work/stage/gwed --output /work/releases/gwed.zip
```

The engine owns compilation, the launcher, input, audio output, saves, rewind,
run-ahead and packaging. The title supplies gameplay hooks, localization data,
widescreen policy and match rules. Generated C stays in the build directory.

Localization tables are kept once, inside
`mods/preloaded/packages/gwed.localization/1.0.0/`, so the same table is included
in a shipped or transferred mod. Maintainer generation tools remain in
`scripts/`. See [the translation guide](docs/LOCALIZATION_PLAYBOOK.md) and
[the shared build documentation](snesrecomp/docs/TITLE_BUILD.md).

English translation reference data is credited to Aeon Genesis; Spanish
translation reference data is credited to Max1323. These credits accompany
the runtime localization tables and the packaged documentation.
