# A2 host-mediated Pi conversation contract

`paleo.pi-conversation.v1` is distinct from the A1 handshake protocol. A1
`hello`/`close` retains its original meaning and deadlines. This contract is for
the fixed reviewed Agent entry, with `Agent.toolExecution=sequential`, a
custom `streamFn`, and host-proxy tools. It enables no coding-agent tools,
generated JavaScript, extensions, Shell, filesystem APIs or network providers.
The bundled Node process runs trusted orchestration code.

## Runtime and host responsibilities

Every Agent turn uses the bundled Pi engine. The application locates its runtime
relative to the executable and verifies it against the platform manifest SHA
pinned in the repository. User configuration supplies the model endpoint and
credentials to the C++ LlmClient. A missing or incompatible runtime stops the
turn before a model request and the host reports the failure.

Host session JSON may contain `host_turn_id` and bounded `host_tool_bindings`.
The latter commits session/turn/call identity, document and canonical admitted
arguments to a stable host-derived client request ID before dispatch. Neither
field is sent to the model or accepted from Node as authority. Old sessions
without these optional fields remain readable. OperationLog and Catalog remain
the only execution/commit facts; the chat binding is not a second operation log.
Host call IDs derive from session, turn, model round and admitted call ordinal.
Provider-generated call IDs are used only to deduplicate one response. A retry
therefore retains its original durable identity even when the provider assigns
fresh IDs; changed content at an existing ordinal conflicts before dispatch.
On a retry the host reuses the persisted binding. The client request key
depends only on the host tuple/document; the separately
stored canonical-call digest detects changed content, and OperationLog's request
hash remains authoritative even when a chat binding is unavailable.

Legacy chats remain readable. A legacy last turn containing unknown or writable
business calls without its host turn/bindings cannot safely manufacture a new
identity on retry: `chat_legacy_retry_requires_operation_recovery` keeps that
transcript intact. Original operation facts can still be read/resumed through
the existing scoped operation tools. Text-only and read-only legacy turns may be
retried. The explicit operation tools remain available for a new recovery request
addressing the original operation ID; legacy retry does not guess that record.

## Frames and lifecycle

Each canonical UTF-8 JSON frame uses the A1 uint32LE length codec (1..65536
bytes). Its exact keys are `protocol`, `type`, `sessionId`, `generation`,
`turnId`, `nonce`, `sequence`, `payload`. Session and turn are host-created ASCII
safe IDs, generation and sequence are canonical uint64 decimal strings, and
nonce is 32 lowercase hexadecimal digits. All identities are fixed by the first
host frame and echoed unchanged. Sequence increases separately in each direction
from `1`; unexpected identities, sequence, fields or state reject the exchange.
Payload is an object with exact per-type keys. JSON schemas and tool arguments
are encoded as JSON *strings*, preserving the host's exact bytes rather than
depending on cross-runtime floating-point JSON formatting.

| Direction | Type | Payload | State |
|---|---|---|---|
| host | `open` | `{}` | First frame only |
| peer | `opened` | `upstreamCommit,coreVersion,nodeVersion,toolExecution,modelTransport,sandboxed` | Exact supply identity; sequential, host-only, false |
| host | `tool_definition` | `name,description,parametersJson` | Up to 128 unique host tools; one definition awaiting acknowledgement |
| peer | `configured` | `name` | Echo exactly the outstanding definition |
| host | `start` | `{}` | Configuration finished; one Agent run |
| peer | `model_request` | `round` | Canonical round string, starts at 1; no model credentials, history or tool authority |
| host | `model_delta` | `round,text` | At most 16KiB UTF-8 text per frame |
| host | `model_call` | `round,callId,name,argumentsJson` | Host-normalized admitted call identity; args at most 16KiB |
| host | `model_end` | `round,reason` | Complete validated assistant message; model calls become executable only here |
| host | `model_error` | `round,code` | No raw HTTP error, endpoint or key; terminates the stream with error |
| peer | `tool_request` | `round,callId` | Exact next call from the host-admitted response; no peer-supplied arguments |
| host | `tool_result` | `round,callId,ok,content` | Existing bounded ToolResultProtocol JSON, including references |
| peer | `idle` | `code` | After `prompt()` and `waitForIdle()` including awaited listeners; `ok`, `error`, `cancelled`, or `interrupted` |
| host | `abort` | `reason` | `cancelled` or `interrupted`; settle pending streams/tools, then await idle |
| host | `close` | `{}` | After idle |
| peer | `closed` | `{}` | Final frame, then normal exit zero |

The custom stream function requests a host model round, then produces real
AssistantMessageEventStream text/call/done/error events from the host frames.
Its context is an in-memory orchestration projection. C++ alone builds the
authoritative messages/history window and host tool schemas through the
existing LlmClient. Node never receives endpoints, API keys, caller scope,
project paths, write claims or commit credentials. A fixed internal user-turn
marker is sufficient for the core loop; it is never forwarded to the model.
The declared tool set is fixed for each model request; when `paleo.select_tools` changes declarations during a tool group, the new snapshot takes effect only on the next turn boundary via `paleo.pi-conversation.v2` (`prepareNextTurnWithContext`). Current permissions/readiness are checked by the same C++ Runner at dispatch, so a declared or cached tool is never made executable without live authorization.

## `paleo.pi-conversation.v2` (M3 On-Demand Tool Snapshot & Turn Boundary)

`paleo.pi-conversation.v1` remains supported for static-declaration callers and compatibility tests. Active workbench turns use `paleo.pi-conversation.v2`:

- **Canonical snapshot digest (`paleo.pi-tool-snapshot.v1`)**:
  SHA-256 (lowercase 64-char hex) over exact preimage:
  `"paleo.pi-tool-snapshot.v1\0"` (26 bytes) `+ uint64LE(revision) + uint32LE(count)`
  followed for each ordered tool by
  `uint32LE(|nameUtf8|) + nameUtf8 + uint32LE(|descriptionUtf8|) + descriptionUtf8 + uint32LE(|parametersJson|) + parametersJson`.
- **Snapshot handshake** (both initial `revision="1"` before `start`, and at `turn_boundary` for `revision + 1`):
  1. Host sends `snapshot_begin { revision, count, digest }` -> Peer replies `snapshot_ready { revision }`.
  2. Host sends `count` sequential `tool_definition { revision, index, name, description, parametersJson }` frames -> Peer verifies `<= 16 KiB` single schema and cumulative `<= 512 KiB` configuration budget across the turn, then replies `configured { revision, index, name }`.
  3. Host sends `snapshot_commit { revision, count, digest }` -> Peer computes SHA-256 using pure synchronous JS, verifies cumulative retained history delta (`<= 512 KiB`) on boundary switches, and replies `snapshot_ack { revision, digest }` (or `snapshot_reject { revision, code }`).
- **Turn boundary**: Between rounds (after all tool calls finish and host persistence completes), Pi's `prepareNextTurnWithContext` emits `turn_boundary { round, activeRevision, activeDigest }`. The host responds with either `snapshot_reuse { revision, digest }` (keeping declarations unchanged) or a full `snapshot_begin`..`snapshot_commit` transition returning updated `{ tools }` for the next turn.
- Every v2 `model_request` includes `{ round, revision, digest }`, and `streamFn` refuses to emit `model_request` if abort or snapshot rejection occurred.

The host admits the complete model response within its existing limits:
5 tool rounds, 8 calls per response, 16 calls per host turn, existing argument
and character-estimated history budgets. Before forwarding calls as executable,
it atomically saves the host session/turn/call binding and canonical admitted
call. Save failure prevents dispatch. Stable host-derived clientRequestId values
route through the existing Runner/Host/OperationLog/Catalog chain. Duplicate
logical requests return a cached terminal result or reject; they never invoke
Runner twice. Node exit cannot undo or repeat a committed operation.

Transport queues are bounded (256KiB per direction, at most 32 pending frames),
stderr is independently bounded to 64KiB, and partial frames never become
partial messages. Host text is coalesced before framing: owner pending text and
the outgoing ring each reserve at most 128KiB and 16 frames, sharing the stated
256KiB/32-frame ceiling. The text reservation includes conservative JSON framing
overhead; it is a message budget, not a process RSS claim. A temporarily full ring
retains the unsent prefix and retries; model calls/end follow all text in order.
An actual total pending-text overflow fails closed instead of truncating JSON.
The QProcess write buffer is separately bounded to 256KiB, plus one <=64KiB
transport frame; neither is an unbounded Qt event queue.
Configuration is bounded to 512KiB in aggregate. Only one conversation process
is admitted per application at a time; a second request fails busy instead of
occupying a TaskService worker waiting for a permit. The host requires at least
two workers so the sidecar cannot occupy the only worker needed by its tools.
Normal completion requires
validated idle, close, closed and normal exit zero. The host turn wall bound is
30 minutes.
On cancellation/context invalidation the host cancels existing LLM/tools, pads
unanswered tool calls, sends abort and allows at most 2 seconds for shutdown
before bounded kill/reap. Late generation frames cannot dispatch tools or mutate
the host transcript. A failed turn stops without automatically replaying tool calls.

Acceptance includes wrong nonce/session/epoch/turn/sequence; malformed/duplicate
JSON, encoding, partial/oversized/flood frames; duplicate or unadmitted tool
requests; model request while tools are pending; tool/result ID or order mismatch;
configuration overflow; stream errors/cancel; withheld awaited idle; abnormal
exit; source/save failure before dispatch; user cancel versus host interruption;
and real Pi + C++ LlmClient HTTP/SSE + Host operation replay/restart publication.
