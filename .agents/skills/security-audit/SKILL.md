---
name: security-audit
description: "Review changes affecting sandbox, native hooks, updater, archives, telemetry, secrets or production release trust."
---

# Security and resilience
Risk-based review: fail-closed hooks and scanner agreement, memory/thread safety, Lua sandbox/caps/instruction limits/circuit breaker, mod input and archive path validation, rollback/integrity, updater digest and trust, telemetry opt-in/privacy, logging redaction, dependency/package contents. Never bypass checks for test success; isolate test harnesses. Ensure release packages/outgoing Git history contain no secrets, private research or game assets. Check real evidence; stop unsafe deploy/publish. Preserve existing project invariants, not invent new security guarantees. Expert only when complexity warrants. Report findings, severity, evidence, remediation and required verification.
