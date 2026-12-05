---
name: reverse-engineering
description: "Use existing reverse engineering knowledge and authorized IDA MCP for native game compatibility or new capabilities."
---

# RE workflow
Read targeted existing catalog entries, build/hash and verified evidence first. Work on temporary copies of original dirttown.exe.i64 (never modify original). Close IDA before heavy builds or manual game tests when required by existing protocol; do not launch game. Compare changed functions/contracts instead of reanalyzing whole binary. Confirm callers, arguments/return, lifecycle, thread affinity and data layouts; never guess pointers or fuzz live engine state. Require exact verified hash or unique .text signature and validated resolution per AGENTS.md in both native and launcher scanners. Document confidence, build/hash, source/evidence, rejected approaches and limits in existing local RE_FUNCTION_CATALOG.md. Keep research/private assets outside public repo/packages. No security bypass, no unsafe hooks. Escalate complex contracts to engineer/expert. Static findings alone not runtime evidence; prepare manual steps.
