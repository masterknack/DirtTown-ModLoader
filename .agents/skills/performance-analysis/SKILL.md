---
name: performance-analysis
description: "Assess runtime overhead and regressions for hot paths, Lua, hooks, UI, I/O and memory."
---

# Performance
Use actual measurements/baseline where possible; no invented numeric budgets. Focus on changed hot paths: per-frame/tick allocations, locks, bounded caches, Lua limits, log volume, render overhead, startup and blocking I/O. Avoid unnecessary polling, duplicate work and unbounded memory. Compare like-for-like production configurations; instrumentation is isolated and must not enter manual-deployed artifacts. No auto game launch or Computer Use suggestions. Ask owner to run ordinary manual performance scenario when needed, with expected observation and log capture. Record methodology, inputs and limitations; do not claim measured improvements without data.
