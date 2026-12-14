# GitHub Security Audit Report

Project: `D:\Answered`
Remote: `https://github.com/Anish-chandra/Answered.git`
Date: 2026-12-14

## Scope

- Working tree (all files, excluding `.git` and build directories).
- Staged index (155 entries at baseline).
- Untracked files (300 at baseline).
- Git object database (402 loose objects, no commits or refs).
- Remote history: `git ls-remote origin` returned no refs - the remote repository is empty, so there is no remote history to inspect.

## Method

- File-name classification for environment files, keys, certificates, databases, dumps, logs, credential stores and personal configuration.
- Content scanning of 1,680 text files for known credential formats (OpenAI/Anthropic/Google/Groq/GitHub keys, JWTs, bearer tokens, private-key blocks, assigned secrets, connection strings, AWS keys).
- Dedicated scan of all 402 Git blobs in the object database.
- Manual review of every content hit (values masked in all output).

## Findings

| # | Category | File | Classification | State | Action |
|---|---|---|---|---|---|
| 1 | `sk-`-shaped string | `tests/AiEngineTests.cpp:526` | **False positive** - fabricated test credential (`p5test` context) | Untracked source | Keep; it is a test fixture, not a real key |
| 2 | `sk-`-shaped string | `tests/AiEngineTests.cpp:543` | **False positive** - fabricated replacement value in a test | Untracked source | Keep |
| 3 | `TOKEN` assignment | `third_party/nlohmann_json/.github/workflows/labeler.yml:20` | **False positive** - GitHub Actions expression `${{ secrets.GITHUB_TOKEN }}` | Vendored dependency | Keep |
| 4 | `token=` | `third_party/nlohmann_json/docs/examples/sax_parse.cpp:90` | **False positive** - variable named `last_token` | Vendored dependency | Keep |
| 5 | `token=` | `third_party/nlohmann_json/docs/examples/sax_parse__binary.cpp:90` | **False positive** - variable named `last_token` | Vendored dependency | Keep |
| 6 | `Token` | `third_party/WebView2/tools/wv2winrt/wv2winrt.exe.config:9` | **False positive** - assembly `publicKeyToken` metadata | Vendored dependency | Keep |
| 7 | Assigned-secret pattern | `tests/AiEngineTests.cpp:526` | Same as #1 | - | - |

### File-level checks

| Check | Result |
|---|---|
| `.env`, `.env.*`, `.envrc` in tree | PASS - none |
| Private keys / certificates (`.pem`, `.p12`, `.pfx`, `.key`, `.crt`, `.der`) | PASS - none |
| Local databases (`.db`, `.sqlite*`) | PASS - none |
| Crash or memory dumps | PASS - none inside the repository |
| `settings.json`, credential JSON, OAuth tokens, browser profiles | PASS - none inside the repository (they live in `%APPDATA%`/`%LOCALAPPDATA%`) |
| Supabase / OAuth client secrets in source | PASS - only variable names (`anonKey`), no values |
| Git object database (402 blobs) | PASS - 0 secret findings; no commits exist, so nothing is reachable |
| Remote history | PASS - remote is empty (no refs) |

## Notes and warnings

- **WARNING (dependency size, not a secret):** the vendored WebView2 SDK under `third_party/WebView2` contains Microsoft binaries (DLL/EXE) required as build dependencies. They are third-party SDK artifacts, not user data. They are documented as vendored dependencies.
- **WARNING (hygiene):** local build output, `.bak` files, installer ZIPs and ad-hoc scripts exist in the working tree. They are excluded from the publication commit and covered by `.gitignore`.
- **WARNING (licensing):** no `LICENSE` file exists and no license is selected yet. This is not a security issue, but no reuse rights may be assumed.
- No `.env.example` is provided because the application does not read credentials from environment variables; credential setup is documented in `docs/CONFIGURATION.md`.

## `.gitignore` changes

The existing `build/` rule was root-anchored (`/build/`) because it was hiding the required vendored SDK folder `third_party/WebView2/build/native`. Entries were added for generated Visual Studio/CMake files, logs, dumps, backups, ZIPs, IDE state, `.env*`, keys, local databases and local application data. Source, documentation, tests and required dependencies are not ignored.

## Credential rotation

No confirmed secret was found, so **no credential rotation is required**. If a key is ever committed by mistake, revoke/rotate it first, then request history cleanup - never just delete the file.

## Verdict

**PASS with warnings. No BLOCKER.** No private environment file, API key, token, password, private certificate, personal file or local database is part of the publication set.
