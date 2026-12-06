---
name: regression-testing
description: "Select focused automated checks by diff, require full stable verification, track evidence and manual testing without game automation."
---

# Regression tests
Inspect diff and affected behavior. Docs-only: link/claim checks; Python CLI: relevant Python tests; native: build + C++ checks; SDK: Lua contracts/stubs/examples/capabilities; archive/updater: recovery/integrity; sandbox/hook: safety checks; game build: compatibility checks. For stable run full existing Python/native suite and all applicable SDK/package/recovery/security checks, required manual regression plan. Use actual scripts. No in-game Computer Use suggestion or launch. Isolate mocks/test-only binaries from production install.
For build-artifact retention changes, verify missing/corrupt artifacts, manifests, or checksums block promotion; an existing verified canonical bundle remains untouched; staging and historical recovery builds cannot install; and any install reads canonical files whose hashes match the manifest. Record command, exit code, pass/fail/not run, source commit/diff fingerprint, toolchain/config, relevant game hash, artifact hash and evidence location. Keep manual test records separate and keyed to the exact artifact hash and game build. Reuse only results for matching inputs and coverage; changes invalidate affected evidence. Do not suppress failures or call compile success runtime success. On failure diagnose focused cause, fix and commit before rebuilding; avoid repeatedly running unrelated checks. Owner manual checks via manual-test-preparation; missing required tests keep Testing and block stable publication. Provide concise summary.

Follow [the local build contract](../../workflow/BUILD-CONTRACT.md) for executable build and deployment commands.
