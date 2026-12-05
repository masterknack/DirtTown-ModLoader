---
name: code-review
description: "Review scoped diffs for correctness, integration, technical debt and documentation; avoid redundant full repository reviews."
---

# Focused review
Start with intended diff, relevant tests and contracts. Check correctness, failure modes, ownership/lifecycle, concurrency, error handling, API/SDK/docs agreement, backwards compatibility, performance and scope. Prefer existing mechanisms and smallest maintainable solution. Remove dead code only after verifying no use. No speculative architecture rewrites, excessive abstractions or needless dependencies. Prioritize concrete findings with path/symbol, impact and fix/test. Use independent review only when risk warrants; no routine duplicate review by all agents. Primary owns integration and final diff, no worker commits. Escalate security/memory issues to expert when justified.
