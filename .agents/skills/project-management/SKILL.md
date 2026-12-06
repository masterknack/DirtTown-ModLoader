---
name: project-management
description: "Maintain the existing private and public DirtTown Trello boards during development, testing and release."
---

# Both Trello boards
Discover existing boards using configured authorized MCP/API. Verify identity and visibility; map existing list IDs to Backlog/Planned/In Progress/Testing/Done/Released (or equivalents). Cache IDs locally without secrets, revalidate on errors. Never create replacement boards/lists or change visibility without approval. Reuse matching cards, search before creating, preserve unrelated cards and user edits. Primary owns external writes, economy may draft. Read back changes; deduplicate comments.
- Real active work -> In Progress; implemented awaiting acceptance -> Testing; failed test -> In Progress/Blocked; all required checks/documentation -> Done locally; verified publication -> Released (destination-specific when partial). Update meaningful DEV milestones and stable release, not every command. Don't mark locally done as published. If no separate Released list, use existing labels/comments.
- Private: technical tasks, build IDs, blockers, RE status where appropriate; no secrets. Public: English player-facing progress, trainer and SDK features where relevant, user-visible limitations; no private paths, unpublished RE, credentials, personal data or unverified claims. Do not copy private descriptions wholesale.
- Record board/card links, before/after status and failures. If unavailable, queue pending updates locally, report both independently and retry idempotently; local work can proceed, sync remains pending. Never invent access or updates.

The established public board has Next releases, In progress, Testing and Released lists. On the private board, use Planned, To Do and Done; record active versus Testing explicitly on the existing card while it is in To Do. Record Published by destination only when checked. A quarantined main Nexus file remains blocked there even if GitHub is released.
