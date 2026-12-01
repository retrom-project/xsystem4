# xsystem4 Retrom Fork Guide

This repository is the Retrom WebAssembly fork of `nunuhara/xsystem4` (GPL-2.0-or-later) for AliceSoft System 4 (AIN v0-v13).

## Branching & Provenance

- `master` mirrors `https://github.com/nunuhara/xsystem4` (do not commit Retrom patches onto `master`).
- `retrom/g4caecfd7a524` is the Retrom maintenance branch for upstream commit `4caecfd7a524e3edc6412b962b4c28ebdaabf929`.
- Feature and fix work runs on short-lived `feat/*` or `fix/*` branches off `retrom/g4caecfd7a524`.

## Architecture Boundaries

- Emscripten builds run `xsystem4` on a dedicated pthread (`-sPROXY_TO_PTHREAD=1 -sOFFSCREEN_FRAMEBUFFER=1 -sMIN_WEBGL_VERSION=2 -sWASM_WORKERS=1 -sAUDIO_WORKLET=1 -sWASMFS=1`).
- `/game` uses a custom case-insensitive read-only WASMFS backend (`src/retrom_wasmfs.cpp`) with a bounded 256 KiB block LRU backed by Retrom's `SharedArrayBuffer` `SYNC_WORKER` Content I/O bridge (`IndexedProjectContent`). Large `.ald`/`.afa`/`.alk`/`.aar` archives are never copied into `MEMFS` or `mmap`ped.
- `/save` uses a custom writable tracking WASMFS backend (`src/retrom_wasmfs.cpp`) capturing all `savedir_path` writes, truncations, renames, and deletions for Retrom `GAME_SAVE`.
- Browser native `window.alert`, `window.confirm`, `window.prompt`, `SDL_ShowSimpleMessageBox`, and `SDL_ShowMessageBox` are strictly forbidden; all engine dialogs route through `retrom_show_dialog()` to the custom in-page `<dialog>` modal in `platform/retrom/dialogs.mjs`.
- AIN v14+ (post-Rance X / Dohna Dohna / Evenicle 2) is explicitly rejected with a clear diagnostic.

## Candidate Build Interface

- Entrypoint: `.github/rpg-runtime/build-candidate.sh <absolute-empty-output-dir>`
- Invokes `tools/build_retrom_candidate.py` using pinned Emscripten 6.0.9, verifies zero native browser dialog calls in built JS, runs JS unit tests (`platform/retrom`), packages GPL-2.0 corresponding source (`xsystem4-source.tar.gz`, deterministic mtime=0/uid=0/gid=0) and licenses, and writes `retrom-core-candidate.json`.
