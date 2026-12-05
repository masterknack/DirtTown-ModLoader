---
name: sdk-development
description: "Implement or change public Lua API, capability registration, SDK stubs, docs, examples and tests together."
---

# SDK contract workflow
Trace actual implementation and caller lifecycle. Design simple consistent public APIs, sensible defaults, clear failure behavior and capability checks. Separate internal game API from public Lua API. Preserve backward compatibility where possible; label Experimental/Stable/Deprecated/Removed accurately. Stable API breaks require owner approval and migration guidance; planned API freeze v0.9.0 is roadmap, not proof of current status.
Update real native registration, dt.has, sdk/lua/dt.lua LuaLS types, sdk/DESIGN.md, relevant sdk/docs, sdk/README.md, examples/templates, tests and REQUIRED_ENTRIES_BY_PROFILE in scripts/verify_release.py where applicable. Maintain sandbox, permissions, lifetimes, threading and capability gates; no private test APIs. Document parameters/types/defaults/returns/errors, limitations and build support. Add a complete ordinary public SDK example; apply sdk-developer-experience and documentation-sync. Validate source/doc/stub/example agreement and regression; manual tests with production build and normal mod permissions only. Do not declare untested behavior verified.
