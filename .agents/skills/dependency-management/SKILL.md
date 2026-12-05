---
name: dependency-management
description: "Review dependency changes, pinned versions, licensing, runtime imports and update compatibility."
---

# Dependencies
Use existing dependencies first. Inspect actual manifests/vendored versions, licenses, security and build reproducibility; no broad upgrades without reason. Small scoped updates require compatible tests; major new dependency or architecture change requires owner approval. Preserve statically linked native runtime and verify Windows system imports per existing builder. Check packaging/SDK and documentation; record reason, version and tests. Do not fetch arbitrary executables or scripts from untrusted sources. No secrets in configuration. Revert via a new local commit if necessary, never destructive reset of user work.
