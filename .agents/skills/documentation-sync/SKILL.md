---
name: documentation-sync
description: "Synchronize README, aggregate changelog, SDK/API and technical documentation when behavior, version or compatibility changes."
---

# Documentation synchronization
Use actual diff, sources, tests and runtime evidence; do not copy planned features into supported lists. Update docs alongside code, before version commit. After tests, correct claims if needed; commit and revalidate affected output.
- Root README: current capabilities, installation, compatibility, limitations, links, screenshots when relevant; distinguish latest published release from local target. Do not advertise missing download links as live.
- CHANGELOG: one Unreleased aggregate since last stable tag, technical Added/Changed/Fixed/Security/Removed as useful. No chat transcripts, intermediate experiments reverted before release, or public DEV entries. Consolidate only pending-version DEV entries into one stable entry; preserve previously published history unless separately authorized. Compare actual stable-tag diff. Record support removal and last compatible ModLoader version. Use verified publication date; if date changes after preparation, commit doc correction and revalidate affected output. Fresh Unreleased for next cycle.
- SDK: reconcile actual registration, dt.has, sdk/lua/dt.lua, sdk/DESIGN.md, sdk/README.md, sdk/docs, examples/templates and scripts/verify_release.py REQUIRED_ENTRIES_BY_PROFILE. Apply sdk-development and sdk-developer-experience. No undocumented API or examples using private functions.
- Update affected native/loader README, SECURITY.md, RELEASING.md, compatibility records, test plans and private RE catalog. No private research/secrets in public docs. Use English. Keep roadmap and verified behavior distinct.
- Check cross-links, version references, signatures, defaults, errors, lifecycle, build gates, examples, compatibility and install instructions. Report actual updated paths and unresolved inconsistencies. Material inconsistencies block stable release.
