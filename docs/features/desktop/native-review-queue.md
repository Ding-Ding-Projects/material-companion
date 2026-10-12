# Native browser-request review queue

Status: implementation candidate. Combined build, focused broker tests and actual browser/native round trip remain unverified until their receipts are recorded. This article does not claim completion of the broader required feature inventory.

## Ownership and authority

The desktop owns one Core operation store and one Broker attached to that same Core. The broker's current-user endpoint receives only `hello`, `submit`, `query` and `cancel`. Browser transport has no review, approval or execution method. The live desktop registers its pending-queue consumer; a service without that consumer cannot advertise an available review UI.

A ready endpoint is distinct from browser contact. The shell reports endpoint readiness and unknown browser contact without treating a listener as proof of a connected browser.

## Review workflow

Submitted requests appear under Operations as pending native records with immutable project, request, action, exact scope, target URL and state. A non-blocking notification and pending count make new work discoverable without taking focus. Opening a record retrieves its original immutable request from the broker and asks Core to prepare a native review.

The review shows the exact project, request, action, scope, URL, adapter version, target identity/revision, document, tab, frame, input byte count and effects. The body scrolls within the bounded overlay while authorization/cancellation controls remain reachable. Hashing has no file or page side effects and input text is not persisted. The review validity is bounded by both Core's 120-second limit and pending-request expiry.

Only the native authorization control accepts and executes that same request. It revalidates the broker record against the displayed immutable snapshot immediately before acceptance. Grant changes, expiry, withdrawal or mismatched content cannot be silently promoted into authority. Closing or cancelling a pending browser review declines it; closing an already finished review only restores focus and preserves the factual outcome notice.

Execution records come from the same durable SQLite store as local operations. Query/reconnect reads the actual job outcome after in-memory pending content has been cleared. Replay must return the original job identity rather than enqueue or execute a second operation. Revoked-project history stays visible to the trusted native workspace.

## Bounded handling and acceptance gaps

The broker owns size, count, lifetime, digest, replay and current-user transport checks. The desktop catches broker/Core exceptions at Qt-facing boundaries, publishes only sanitized known codes, clears busy state on exceptional outcomes and retains accepted identity when execution outcome is uncertain.

Focused candidate tests exercise real current-user local-socket submission with no pre-execution job, native authorization and digest outcome, reconnect/replay identity, decline and revocation. Actual browser-native integration, UI notification ordering, expiry interaction, accessibility/focus behavior and complete layout/language/scale acceptance remain pending.
