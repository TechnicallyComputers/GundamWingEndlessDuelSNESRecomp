# recomp/

Analysis input for Gundam Wing Endless Duel. `python snesrecomp/tools/regen_project.py --project-root . --rom <original-ROM> --out-dir build/generated` reads this directory and
writes `build/generated/`.

| File | Owner | Notes |
|---|---|---|
| `bank00.cfg` | you, plus a generated block | Seed config for bank $00 |
| `symbols.toml` | you | Progressive name map; the source of truth |
| `build/generated/funcs.h` | generated | Re-synced by `python snesrecomp/tools/regen_project.py --project-root . --rom <original-ROM> --out-dir build/generated` — do not hand-edit |

The block between `>>> BEGIN symbols.toml` and `<<< END symbols.toml` in
`bank00.cfg` is rewritten from `symbols.toml` on every regen. Edit
`symbols.toml`, not the block.

Add a bank by creating `bankNN.cfg` alongside this file; the generator picks
up every `bank*.cfg` in the directory.
