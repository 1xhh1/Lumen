# Contributing to Lumen

Thanks for your interest in contributing! This document covers how to get the project running locally and what to check before opening a pull request.

## Getting started

Prerequisites:

- Rust stable (MSVC toolchain on Windows)
- Node.js 18+
- WebView2 runtime (preinstalled on Windows 10/11)

```bash
npm install
npm run tauri dev      # run the app with hot reload
```

## Making changes

- Front end: `src/` (Vue 3 + TypeScript). Entry components live in `src/components/`, shared logic in `src/lib/`.
- Back end: `src-tauri/src/` (Rust). Tauri commands are registered in `lib.rs`; feature modules follow the pattern of `bookmarks.rs` / `notes.rs` (blocking work via `spawn_blocking`, cached snapshots, file-revision polling).

## Local verification

Run all of these before submitting — CI checks the same:

```bash
npm run build          # vue-tsc type check + production build (also needed by cargo test)
cd src-tauri && cargo test
node scripts/detect_check.mjs          # smart-input classifier checks (needs dist-independent, Node only)
```

Headless UI check (uses real Edge in headless mode with a stubbed IPC layer):

```bash
./src-tauri/target/release/lumen.exe --dump-bookmarks > index.json   # build release first
node scripts/ui_check.mjs index.json
```

All three must pass. If you changed the IPC surface (new/renamed Tauri commands), update the stub layer in `scripts/ui_check.mjs` so the front end renders the same way it does under Tauri.

## Code style

- Rust: `cargo fmt` formatting, no new heavy dependencies — prefer the standard library and the crates already in `Cargo.toml`.
- TypeScript: strict mode is on (`tsconfig.json`); keep it that way.
- UI copy (labels, toasts, empty states) is user-facing Chinese, consistent with the rest of the app; keep terminology consistent with existing strings.
- Comments explain *why*, not *what*.

## Commit messages

Keep commits atomic: one logical change per commit, with a short summary line and a body explaining the change when it is not obvious.

## Pull requests

- Describe what changed and why; link related issues.
- Include verification results (the commands above) in the description.
- Do not include machine-specific paths, hostnames, usernames, or internal identifiers — the repository is public.

## Reporting issues

Use the issue templates (bug report / feature request). For bugs, include the app version, Windows version, and steps to reproduce.
