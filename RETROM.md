# Retrom browser maintenance

`master` mirrors upstream (`https://github.com/nunuhara/xsystem4`). Browser
changes are maintained on `retrom/g4caecfd7a524`, based on upstream commit
`4caecfd7a524e3edc6412b962b4c28ebdaabf929` (with `subprojects/libsys4` at
`e2bf438d0156a2ca70fc6018fddf7c870794a2ca`). Work branches use `feat/`, `fix/`,
or `build/` and merge into `retrom/g4caecfd7a524`, never into `master`.
`retrom-fork.json` defines the ABI (`xsystem4-host-v1`) and immutable release
names. Native upstream workflows are retained as reference and disabled in the
Retrom fork; the `Retrom browser` workflow tests and releases the supported
browser integration.

## Architecture

- Emscripten builds run `xsystem4` on a dedicated pthread with WebGL2 offscreen
  framebuffer, AudioWorklet output, and WASMFS.
- `/game` mounts a case-insensitive read-only WASMFS backend with a bounded
  256 KiB block LRU backed by Retrom's `SharedArrayBuffer` `SYNC_WORKER`
  Content I/O bridge. Large `.ald`/`.afa`/`.alk`/`.aar` archives are never
  copied into `MEMFS`.
- `/save` mounts a writable tracking WASMFS backend for Retrom `GAME_SAVE`
  capture and restoration.
- Browser native `window.alert`/`confirm`/`prompt` and SDL message box dialogs
  are forbidden; dialogs route to custom in-page `<dialog>` modals.
- AIN v14+ (post-Rance X / Dohna Dohna / Evenicle 2) is explicitly rejected
  with a clear diagnostic.

## Build and test

Use Emscripten SDK `6.0.9`, Node `24.15.0`, Python 3.11+, CMake, Ninja, Flex,
and Bison. `platform/retrom/package-lock.json` pins `esbuild` (`0.27.0`).

```sh
python3 -m unittest discover -s tools -p 'test_retrom_*.py'
npm ci --prefix platform/retrom
npm test --prefix platform/retrom
.github/rpg-runtime/build-candidate.sh /absolute/empty/output
```

The default fallback font is pinned OFL-1.1 Noto Sans SC (`NotoSansSC.ttf`)
fetched and SHA-256 verified during build.

## Release and corresponding source

After a reviewed PR passes `Retrom browser`, squash-merge into
`retrom/g4caecfd7a524` and create an annotated `retrom-core-g4caecfd7a524-rN`
tag on that branch. Never move an existing tag or replace its assets.

```sh
python3 tools/build_retrom_release.py /absolute/empty/output retrom-core-g4caecfd7a524-r1 --check
python3 tools/build_retrom_release.py /absolute/output --verify
```

`xsystem4-source.tar.gz` provides the complete deterministic GPL-2.0-or-later
corresponding source archive (including `subprojects/libsys4`, build scripts,
and `.retrom-source.json`, excluding proprietary assets, fonts, and `.git`).
Extract it and run `.github/rpg-runtime/build-candidate.sh /absolute/empty/out`
to rebuild and relink `xsystem4.js`, `xsystem4.wasm`, and `xsystem4-bridge.mjs`.
