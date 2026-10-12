# Native broker version 1

The desktop owns exactly one `Core` and a `Broker(Core&,QObject*)`. The broker never opens a second store. The service-only mode shares this implementation and default database path (`operations.sqlite`) but attaches no native review consumer. A current-user endpoint permits one listener, and the Core's exclusive store lease rejects overlapping ownership before recovery.

`attachReviewConsumer(std::function<void()>)` is a trusted C++ API, not an IPC method. It enables `reviewTransport: available` only after the desktop attaches its real queue refresh callback. A listener's `ready` state does not prove a browser is connected. Callback notifications are queued/coalesced; a throwing consumer is detached instead of allowing its unavailable UI to retain an available claim.

`pendingRequests()` returns flattened immutable binding fields plus `pendingId`, `digest`, `state` and numeric `expiresAt` (Unix seconds). It omits text. `pendingRequest(projectId,requestId)` returns only the original 13 request fields, or throws after rechecking grant and expiry. The native UI compares its immutable selection, calls `Core::review`, then `accept` and `execute`. `decline` and `resolve` are native-only APIs. There is no wire approval, review, registration or script method.

The queue retains at most 128 requests with at most 64 KiB UTF-8 text each. Pending lifetime is 120 seconds and retries never extend it. The same project/request identity and digest returns the original pending ID. A changed digest is rejected. Expiry, native decline, browser cancellation and grant invalidation clear text; bounded in-memory status tombstones remain until 300 seconds after the original expiry. Declined/expired requests are never described as accepted jobs.

Before pending insertion, `Core::inspectRequest` validates the whole request, current enabled scope/generation and durable deduplication record. An already accepted request returns its original job/status. Query prioritizes durable jobs even after pending content is cleared. After lost acknowledgment, clients query the original project/request ID. A pending-only request lost on process restart is `unknown` with no durable acceptance/current pending record; an accepted job lost during restart retains its durable interrupted state. Unknown does not authorize automatic resubmission under another ID or prove nonexecution.

The 250 ms timer rechecks pending scope/generation and clears invalidated content. Getters perform the same check immediately. Browser navigation identities are supplied by the trusted extension APIs and remain an extension-side responsibility; the native host cannot independently observe navigation. IPC retains bounded canonical framing, current-user DACL and owner verification. This transport does not claim isolation from hostile code already running as the same user.

## Read-only grant discovery

The existing `hello` response remains a lightweight readiness response. A canonical envelope
`{"method":"grants","request":{"limit":32,"offset":0},"version":1}` returns
`state: "grants"`, `grants`, `limit`, `offset`, and `hasMore`. Limits are integral values from
1 through 32; offsets are integral values from 0 through 1,000,000. Each row contains only
`projectId`, `scope`, `generation`, `enabled`, and `capabilities` (`["text.sha256"]`).
The extension filters these records against its enabled trusted origin and path before use,
and displays them only in its own interface. Submission still revalidates the current native
grant generation. No grant mutation or native approval method is available over this wire.

Revoked browser queries remain unauthorized. Native `listJobs` retains native history after
revocation; an unauthorized browser response must never be described as proof of a missing job.

## Native registration inspection

`Registration::inspect()` is native-only and reads without mutating files or registry keys.
It returns `state` (`unregistered`, `registered`, or `conflict`), `hostName`, `configPath`,
`manifestPath`, and `registryKeys`. Validated registered state additionally contains
`extensionId` and `hostPath`; conflict contains sanitized `reason`. Native presentation may
show these exact reviewed targets. None of these paths are included in browser responses.
`lastMutationResult()` returns `mutationStarted` and `rollbackState` (`not-needed`, `restored`,
or `incomplete`) for the last attempted mutation. An exception with `restored` means rollback
readback succeeded, not that registration succeeded. `companion-test-core` exposes fixture
hooks solely to dedicated test executables; production targets link `companion-core`.
