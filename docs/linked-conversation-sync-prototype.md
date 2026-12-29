# Linked conversation synchronization prototype

The full account-wide conversation requirement is **not shipped**. The first-stage
prototype is disabled by default (development setting
`experimental/linkedTextHistory`, both endpoints). It uses the existing
mutually verified LocalPairing TLS route, checks membership on every frame,
and negotiates a separate `hello-chat` capability instead of changing older
task-sync frames. No message is sent to a third party by synchronization.

Supported experimental case: two paired compatible devices each have ordinary
third-party Nearby text histories (not their self/linked-device chat). The
transport exchanges bounded pages of settled, original, up-to-8-KiB text rows
including stable peer and message IDs, direction, timestamp, delivery/read
state and mutation revision. Imported rows persist through restart and are
merged by peer UUID + message ID + direction, not display name. No local
attachment or existing row is evicted to import a replica; a full chat aborts
the exchange. Imported rows never transmit receipt, edit, delete or reaction
operations under a different device identity. One pair's imported rows are not
forwarded to another paired device. Local clear/delete records a timestamp
cutoff and old replica rows cannot reappear in that chat after that cutoff was
recorded. This does not reconstruct deletion events before installation.

The digest handshake skips unchanged snapshots during one process lifetime.
After new data appears or the process restarts, bounded snapshots replay
idempotently, not a durable per-operation incremental log. This is intentionally
not a complete solution and is not exposed as a release-ready option.

## Remaining work before enabling publicly

- Introduce stable account-person and original-device IDs mutually verified by
  paired account membership; route new third-party conversations without
  conflating same-name users. Negotiate compatible recipient identity/receipts
  for cross-device continuation (particularly replies, edits, pins, read
  receipts and reactions), not just duplicated local read-only records.
- Add a durable operation log with per-device sequence/checkpoint and receipt,
  idempotent application within a bounded transaction, tombstones for delete
  and clear, conflict resolution for concurrent operations, and a visible
  per-device sync health/error state. Design migration of retained prior
  history explicitly (including deleted history, pending messages and local
  backups), expand the retention policy without evicting user data, and
  avoid repeatedly scanning/replaying the whole snapshot. Do not equate the
  existing retained history with complete historical archives.
- Integrate Room and service-account conversations; paginated long text, voice
  and attachments must use bounded streamed content and hashes, local paths
  must not be copied as-is, interrupted transfers need resume and verification.
- Add user-visible choice, revocation behavior, detailed sync status/errors,
  and UI support distinguishing immutable imported rows until original-device
  operations can be routed. Ensure ordinary tasks and background audio remain
  unaffected, including offline/resume and network changes.
- Test real pairings on Windows/Android, old-version compatibility, 3+ devices,
  disabled/unpaired device rejection, duplicate IDs, same-name peers, offline
  edits/delete/reactions/read-state conflicts, data capacity and disk errors,
  and actual cross-device continuation. No physical platform validation is
  implied by a Linux two-process test.

## Phase 2: durable incremental journal (experimental)

The separate v2 protocol replaces the first prototype's snapshot-on-reconnect
transport. It remains **off by default**, using the same developer-only
setting on both devices; old v1 or public applications do not negotiate v2.

- Persisted monotonic sequence positions identify source operations. A source
  snapshot is reconciled against the journal to append only changed settled
  Nearby text records, including edits and read-state changes; source changes
  are captured while offline on message/delivery signals. A restart also
  reconciles still-retained local rows. Initial import is limited to the
  device's existing retained history, not every message ever sent.
- A receiver checkpoint is tied to the verified peer TLS certificate, peer
  ID and reciprocal pairing scope. The handshake exchanges local head and
  durable received position. Push and pull pages contain only consecutive
  operations beyond that checkpoint, at most three operations in a 64 KiB
  bounded frame. New operations beyond the handshake head wait for the next
  session. An unchanged session transfers no operation bodies.
- Each operation materializes idempotently into the existing chat history by
  stable conversation/message ID and original direction. Only after history
  persistence succeeds is the receiver checkpoint atomically committed with
  QSaveFile. A crash or disk error between these two file commits may replay
  one materialized operation; duplicate detection prevents duplicate rows.
  A lost ACK after checkpoint persistence resumes from the larger committed
  checkpoint. This is a recoverable per-operation transaction, not a single
  database transaction spanning both files or an atomic multi-row page.
- Explicit local clear/delete/hide scrubs matching old journal bodies,
  preserving their sequence numbers as no-op markers. Local clear does not
  automatically delete another device's local history; a local cutoff
  prevents reimport of older messages into the cleared conversation.
  Delete-for-everyone scrubs old source text and journals the supported
  confirmed mutation revision as a tombstone. An already transmitted frame
  cannot be retroactively withdrawn. The timestamp-based local cutoff
  assumes reasonably consistent device clocks and does not reconstruct
  deletions performed before this prototype.
- The journal has a hard bound of 16,384 operations and 32 MiB plus 256 scope
  checkpoints. It never evicts operations to fit new ones. A failed source
  capture blocks synchronization and writes a recovery marker when possible;
  corrupt journal content fails closed. Receiver capacity or disk errors
  prevent checkpoint advance and result in retry on reconnect. An advertised
  checkpoint ahead of source head aborts rather than silently resetting
  history. No automatic compaction, reset, retention migration or recovery
  UI exists yet, so a failed-marker state needs developer recovery. Never
  delete the user's chat-history files to clear this error.
- No cross-account routing, automatic peer trust transfer, third-party
  resend, acknowledgement impersonation, or relay to indirectly paired
  devices. Long text (>8 KiB), Rooms, attachment streaming and cached media,
  multi-device conflict resolution, account identity and complete user-facing
  sync controls/errors remain separate work. Replica read/edit/delete support
  is source-authoritative; local-only changes are not global operations.
  A previously eligible message edited to unsupported size will not be
  synchronized by this prototype. Historical data evicted before journaling
  was enabled cannot be recovered.

Local validation available in `nearline-linked-text-journal` (restart, exact
delta pages, duplicate/lost-ACK replay, gaps, non-eviction, interrupted
materialization/checkpoint simulation, durable capture-failed marker,
redaction, corrupt-state refusal) and the existing two-process pairing fixture
(with exact operation count checks before/after restart, unchanged handshake,
default-off and disabled-device denial). The fixture provides explicit
loopback routes and generated TLS identities; it is not a physical
Windows/Android discovery or audio test.

## Phase 3: account identity and authoritative origin (experimental)

The v3 development protocol derives a 256-bit owner principal from a stable
installation UUID and verified TLS certificate fingerprint. A PC owns its
own principal; a phone belongs to the single mutually verified paired PC
(or an explicitly selected verified PC when multiple are paired). The PC
admits its verified phone members. Duplicate UUIDs with conflicting pins or
scopes, duplicate pins, disabled peers, and unsupported roles do not become
members. Independent phones are not implicitly authorized to each other.
An account-principal equality check is required during both directions of
the v3 handshake. The active pair certificate and scope are checked before
and during every linked history session.

Source journals and receive checkpoints now have distinct owner-account
sequence spaces. A prior v2 prototype journal is not overwritten or reset:
v3 creates a separate journal directory keyed by owner principal and
reconciles eligible currently retained original records. An owner switch
does not transfer records already assigned to another owner principal.
Unpairing immediately removes live authority while preserving the original
chat history and historical sidecar record references. Re-pairing refreshes
remote source authority only after a new authenticated replay of that exact
record, using the new reciprocal pairing scope.

A separate bounded atomically persisted index stores only identifiers and
certificate provenance, not chat text or attachments. A record key uses
origin transport UUID, original peer transport UUID, message UUID and
direction. A conversation key uses the stable local account principal and
remote principal. A historical device-specific record can be promoted to
the verified owner grouping while retaining prior conversation aliases. The
original device-specific chat rows, files, message IDs and transport routes
are never moved or renamed by this migration.

A remote group is determined by the existing fresh reciprocal authenticated
owner/member profile proofs. The same-account authenticated source can
report its archived original peer certificate and previously verified owner
anchor to another paired copy; this is **archive metadata only**, never
installs a Nearby TLS pin or grants a direct route. If a local independently
pinned certificate conflicts with source provenance, import fails rather
than overwrites the identity. Unknown historic peer identity is isolated by
origin and peer UUID until original certificate evidence is available.
Matching names play no role. Old v2 imports lacking verified source
provenance stay in their original local history until freshly reasserted.

The development view groups visible local and replicated text rows by the
index without editing the original chat storage. It returns original
source-record references and the exact device route decision. Original
local operations require the original peer's current verified certificate;
replicated rows require the exact verified original linked device and
current matching pairing scope. No edit/reaction/receipt command is sent by
this API. The paired-origin-required route denotes a **future** routed
intent, not success; ordinary UI remains unchanged and original imported-row
mutation guards still apply.

Tests cover distinct same-name transport identities, three-device membership
without indirect trust, ambiguous multiple-PC links, owner promotion with
preserved aliases, offline restart, exact original route, certificate
conflict, unpair/re-pair scope invalidation and reassertion, and owner-switch
non-migration. Paired loopback fixture checks the same account/conversation
IDs on both devices, unchanged/delta sync, original linked authority route,
and no copied trust pin. Three-device clipboard fixture checks that the
verified owner-PC and both paired phones derive one account principal.

### Further work
A production unified view, account-wide new-message addressability, durable
queued mutation intents and authoritative responses with conflict/tombstone
semantics, routing via the owner to reach multiple paired phones, room
identity and attachments/voice/large-text streaming, retention/compaction,
recovery/status UI, and verified physical Windows/Android are still missing.
The index and transport remain development-only; no user-facing feature
switch or release is provided. Historical source rows whose original
certificate cannot be established are not merged based on names or a guessed
device identity. Existing v2 history files are not treated as an account
authority proof; use only the v3 gated path for experiments.

## Phase 3: experimental attachment storage foundation (not wired)

The local C++ `LinkedAttachmentStore` implements a small reusable attachment
manifest and byte-stream staging layer. It does **not** export attachments
from live chats, start sessions, add a new wire command, or display replicated
attachments. It is not a user-visible feature and is disabled by default.
The existing v2 text protocol remains unchanged and cannot accept attachment
frames. Do not infer identity or trust from display names, discovery or from a
pathname embedded in history.

- The strict manifest includes the original third-party conversation UUID,
  message UUID, original direction, file/voice kind, display filename, size
  and SHA-256. No path, URL, credentials or arbitrary operation is a manifest
  field. Stable IDs are scoped by the *authenticated reciprocal pairing scope*
  received from the caller, not from untrusted JSON. Storage path derives from
  that scope and a hash of the stable message record, never the display name.
- The API requires a locally resolved original retained attachment
  filename when building a manifest and opening a send source. Only an
  eventual paired handler that resolves the exact locally authorized original
  can provide that path. Never expose `openSource` or
  `describeLocalArchive` to an arbitrary wire pathname. The authorization
  callback must bind the full expected manifest, original row, source device,
  certificate, reciprocal pairing, enabled account sync permission and
  current revocation status. It is invoked per send/read/write and commit;
  disabled or revoked sessions stop exposing bytes. No credentials in the
  store itself. Existing committed content is retained but inaccessible to
  the revoked sync scope through this API.
- SHA-256 verification streams 32-KiB chunks; signed TLS is still required
  for origin authentication. The source checks size and hash before opening,
  and checks stream hash again at the end. Receiver requires strict sequential
  offsets, bounded chunks, exact length and SHA-256. QSaveFile (direct write
  fallback disabled) stages privately and commits only after verification.
  Duplicate completion returns Ready without rewriting. Conflicting or
  corrupt existing content fails closed and is not deleted or overwritten.
- Interruptions or dropped permission cancel staging. Retry from offset zero
  on the next authorized session; byte-level durable resume is deliberately
  **not** implemented yet. A committed copy is found and reverified after
  restart. Missing/Unauthorized/Disabled/Unsupported/Failed/Receiving/Ready
  distinguish local states independently of whether a message row has been
  received. Current experimental resource bounds are configurable (defaults
  8 GiB per attachment, 16 GiB total, bounded inventory traversal); failures
  never evict existing records or silently skip input.
- Keep the private root dedicated to this cache, with a single store owner.
  Hashing/verification must run in a bounded worker, not the GUI thread.
  The next transport stage needs authenticated manifest negotiation, bounded
  request/ACK/retry framing over the existing verified route, per-device
  scope integration with the journal and durable attachment-request tracking;
  revalidate authorization on socket frames before calling this store.
  Only after the verified copy is committed should history materialize its
  local reference. Preserve originals and do not send anything to a third
  party or another indirectly linked device. No account-wide attachment
  sync, physical-device behavior, user-facing status, or resume is claimed.

## Experimental paired attachment lane (separate local candidate)

The attachment store now has a fixture-driven, distinct `hello-attachment-1`
session on the existing authenticated LocalTaskSync TLS server. No production
caller enables it. A receiving caller supplies an expected manifest plus the
exact paired peer; a sending caller must authorize that same manifest and
resolve its original archive path locally. A request is bound to the peer's
verified certificate and saved pairing scope, cannot silently resume after
re-pairing, and carries no local filesystem path. Each requested offset is
validated, with one 32 KiB chunk in flight, strictly canonical base64 framing,
and a verified atomic commit. Unchanged completed payloads are not rewritten.
The normal task and text protocols remain separate.

This still is not attachment chat synchronization: no public chat-manifest
offer/import is wired, no source path is inferred from remote content, only the
lower-pin dialing endpoint can pull in this experimental fixture, retries
begin at byte zero, and the short control-session timeout is not suitable for
large files. A production design needs a fair independent bidirectional lane,
explicit per-pair permissions and status, durable delivery/retry state,
nonblocking I/O and resumable integrity verification.

## Experimental chat archive discovery and materialization

The by-record attachment request resolves the precise original retained
ChatHistory row, its canonical private archive path, and manifest on the
authenticated origin. A file path is never provided by the receiving device
or sent over the wire. Hidden/deleted/imported/queued/unavailable originals are
ineligible. The source supplies the original filename, direction, timestamp,
read flag, and peer display name; the receiver independently verifies the
payload SHA-256, copies into its private ChatHistory archive, and commits
a linked-origin-tagged history row before acknowledging completion. Existing
originals or conflicting replicas are never replaced, and this code path
never prunes other archives. If index commit fails, verified bytes are
preserved for retry. A duplicate with the same digest and identity is
idempotent. Local fixture checks include actual archived file discovery over
TLS, arrival/restart in recipient's ChatHistory, no retransferred bytes on
duplicate, and denied/disabled/default-off/hidden/imported/missing originals.

This is still a development-only lane. It requires a caller with a known record
ID and explicit policies; it is not wired to public main, does not discover
every attachment automatically from the journal, does not index attachment
replicas into the read-only unified account view live, and does not provide
bidirectional large-file transfer, byte-resume, background hash workers or UI
recovery. Existing history retention remains finite; imports refuse a full
history instead of silently evicting records. A separate compatible manifest
operation stream, durable pending state and original attachment provenance
are required before release.

## Phase 4: experimental routed read intent

The same default-off history flag gates a deliberately limited action protocol.
Version 4 exchanges at most one read intent per direction during the verified
paired greeting. The promise is **origin-queued**, not delivery to the third
party. The original source device alone persists its read operation and uses
the existing Nearby interaction transport with the original third-party UUID
and pinned certificate. If that third party is offline, the intent is still
durably queued at the source. It must not be sent over an alias, an unverified
route or a changed certificate. No edits, reactions, outgoing messages, or
room actions are routed in this phase.

A requesting device can queue only a visible imported incoming text with
current verified source authority and an original peer fingerprint. An immutable
operation UUID and exact sender/receiver pin and pairing scope are persisted in
an account-scoped outbox. A source durably reserves the request UUID and body
before changing its original chat row, with a separate source-owned random
wire operation ID; after the row is saved it persists an
explicit receipt. A retry of the same request is monotonic and does not create
another Nearby receipt. Reusing the same UUID with a different body returns
conflict. A disk failure returns retry without claiming acceptance; different
account scopes, malformed requests and revoked direct pairing are not accepted.
The outbox stores pending, origin-queued or conflict, and reports a stale pairing
scope as revoked while that account is active. The original read interaction
may remain queued until its recipient is online and the existing interaction
protocol and exact certificate are verified. Pending source read rows are
retained beyond the usual settled-history window; explicit source clear/delete
can still remove messages and their queued actions. No fallback to a different
transport identity exists. Already accepted source operations are not erased
on subsequent unpairing.

Storage is bounded at 4096 per outbox and 4096 receipt files per account;
a full store refuses a new operation rather than evicting records. There
is no production UI, cleanup/compaction or per-receipt delivery confirmation
yet. A separate account's archived outbox is retained but inaccessible unless
that account is selected again. Corrupt storage needs explicit repair. Re-pair
with a new scope cannot silently send old pending intents. The protocol is
experimental; mixed-version compatibility and physical phone/Windows testing
are unverified. A source read-state update can form a later journal delta;
the greeting's advertised journal heads remain independent of the action
round. The source and request receipt commits are individually atomic, not
a shared multi-device transaction. This is not complete account continuity.

## Phase 5: experimental source-authoritative ordinary text send

The v5 paired greeting carries one ordinary `send-text` intent per direction
alongside the v4 read action. The requester chooses an exact visible imported
source record (incoming or outgoing), not a name or account alias. It must
belong to the current verified pairing scope and have authenticated original
third-party pin evidence. Only plain text up to 3072 UTF-8 bytes is supported
in this prototype; replies, attachments and mutations are not accepted.
The source checks that its own original reference and peer pin match, reserves
a source-owned outgoing message UUID atomically with the immutable request,
then places exactly one text in its existing durable Nearby outbox. The
requester receives an **origin-queued** receipt with the source message UUID.
This is not a third-party delivery acknowledgment.

Before the ordinary Nearby sender may transmit a routed queued row, the
durable matching acceptance receipt must exist; current account membership,
requester certificate/scope, exact pinned destination and authenticated route
must still match. No source identity substitution or unpinned route is allowed.
A revoked requester stops transmission of still-pending routed sends. A
crash after outbox persistence but before receipt persistence can recover
the existing exact marked row; a repeated request does not recreate a message
already acknowledged in the durable receipt store. Explicit local cancellation
or deletion is not silently overridden. Queue/receipt files are bounded and
privately store the initially requested text; secure deletion, compaction,
backup/migration and user-facing cancellation/sync status are future work.
The separate source-only queue means the requesting device does not yet show
a newly queued message in the unified chat until the original message settles
and is journaled. No actual third-party wire-delivery test or production
Windows/Android paired verification is claimed. Older pre-v5 builds would not
enforce the extra routed-outbox checks, therefore downgrade with pending
experimental sends is unsupported and must not be used. This is not a
production-ready account continuity feature.

## Archive integration: authenticated source identity and live materialization

This remains development-only and requires the paired account text-history
flag plus an explicitly configured attachment lane. The by-record archive
greeting now uses a separate version 2 metadata shape. The verified source
must provide its own exact UUID/certificate, current owner-account principal,
known independently pinned third-party certificate and optional currently
verified remote owner evidence. The receiving endpoint validates those fields
against authenticated TLS identity, current reciprocal membership and its
existing local pin (if any) before receiving bytes. Metadata is archive evidence
only: it never installs a third-party trust pin or merges by display name.
Unknown original peer pins, malformed evidence, conflicted local pins and
missing/hidden/imported source archives are rejected.

The PeerHub path reserves the matching source record identity, validates the
original archive and current scope, commits verified bytes and a durable chat
row without eviction, then inserts only that row into the live history and
emits normal history changes. The grouped account API sees the same stable
conversation principal and original source record key immediately and after
restart. A duplicate with exact provenance and bytes is idempotent; a conflicting
row or previous account is not overwritten. Filename, byte content, original
timestamp/direction/read state and locally accessible archive path are retained.
The old local Nearby history and independently trusted certificates remain
untouched. Index/bytes/history commits are separate recoverable local writes;
a failed materialization leaves no live row and requires retry. Local clear
cutoff and existing discarded IDs prevent resurrection.

No app-level automatic attachment enumeration/discovery, bidirectional
reconciliation, production UI, room sync or attachment deletion propagation is
claimed. The source must have a retained original archive and known original
third-party pin. This fixture requests a known record explicitly from the one
dialing endpoint. The actual app can configure the same tested callbacks only when both development
settings `experimental/linkedTextHistory` and `experimental/linkedAttachmentHistory`
are explicitly enabled; both default off. No automatic route advertisement or
record request is added. Experimental text/read/send behavior is unchanged. Current source archive
hashing and materialization are synchronous and need worker integration,
performance testing and crash/recovery UX before a public feature.

## Automatic scoped attachment catch-up (developer v6)

With both already-default-off development flags enabled, the authenticated
paired chat greeting now negotiates v6 and advertises a sorted bounded catalog
of exact source-owned archive record IDs (peer UUID, original message UUID,
direction). Sources enumerate only retained original eligible local Nearby
file/voice rows with current account authority and a known independent original
peer pin. No archive path, filename, content, live trust pin, imported replica
or arbitrary disk file is advertised. The existing authenticated by-record
metadata protocol is used for each missing file.

The receiver atomically persists the fresh catalog and per-record retry
timestamps in the current peer/certificate/pairing/account scope. It only
requests records after a fresh authenticated catalog in that process. Existing
durably materialized rows and source identity, original byte count and local
archive presence determine deduplication; a missing file can be requested again,
but a local deletion, conflicting record or another source is not overwritten.
Catalogs are bounded to 512 records and 256 stored scopes, without eviction:
an oversized source or exhausted storage reports an error, never silently
advertises a truncated set. The catalog is full metadata reconciliation, not
yet a delta journal; only the missing content is transferred. A failed
automatic request backs off for 60 seconds. Previously verified bytes are
checked at materialization; routine catalog scanning does not rehash every
local archive. Integrity checks on externally corrupted local files, crash
recovery UI and persistent deletion/tombstone propagation remain incomplete.

The ordinary lower-fingerprint dial rule still governs normal tasks and text.
When the lower endpoint has no currently eligible missing archive, its
authenticated v6 action ACK may yield a short one-transfer reverse turn.
Only the higher endpoint with a freshly advertised missing record and exact
current scope/turn may dial in reverse, and only the by-record attachment
greeting is accepted there. The lower endpoint temporarily pauses its own
dial to that peer. The turn is ephemeral: pairing revocation, expired scope,
restart or a lost session cannot carry a reverse authorization forward.
Lower-side missing files are drained first, so sustained new low-side
arrivals can delay the reverse turn. Concurrent multi-peer fairness, resume
within a partially transferred file, background/worker hashing and performance
testing remain future work. The existing bounded attachment store and 25-second
per-session timeout still constrain large or slow transfers; retries restart the
file rather than continuing at a saved byte offset.

This is developer-only default-off work. The app advertises the v6 capability
only when the existing text and attachment flags are both enabled; no new
production settings, room/voice-call sync, production UI or physical platform
verification is claimed. Catalog storage and complete attachment reconciliation
are not a replacement for full account-wide history, and old local archives
are not erased merely because a peer stops advertising them.

## Experimental unified Nearby conversation surface

The additional developer setting `experimental/unifiedChatUi` (default
false, effective only with linked text history enabled) selects the existing
Nearby chat pane for an unambiguous current-account group with verified
replicas or multiple transport identities. Grouping never uses display names;
ambiguous or historical account scopes stay in their ordinary physical
history. Device Tools and direct linked-device chats continue to use original
device IDs. Group drafts are keyed by the stable conversation ID. The
grouped pane retains unindexed local originals rather than silently dropping
them and displays pending routed text intents until the source journal
materializes the original row. A receipt is only an origin-queue indication,
not third-party delivery. Ordinary text send uses an exact original local
route or a verified paired-origin anchor; visible read uses source-record
identity, not a bare message ID. On settled compatible text, double tap queues a like;
click your own reaction to remove it. Pending reaction actions show their explicit pending state
and prevent duplicate actions until the original journal has advanced. The grouped pinned list shows account pins and routes set/unset to the original account source;
selecting a pin jumps to its exact source record and highlights it for two seconds.
Unsupported reply/edit/delete/
attachment-send and bulk mutation controls are not exposed in the grouped
pane. Attachment playback/open uses the existing local viewer. The separate
grouped surface is not ready for public use: all operations, full local/offline
routing, deduplication/migration and hardware acceptance remain open.

## Settled Nearby text reaction parity (developer v7/v8)

Only the existing experimental linked-history setting enables this backend.
v7 negotiates the reaction-aware text/action protocol; v8 adds the existing
automatic archive catalog capability when both attachment developer flags
are enabled. Earlier v3–v6 peers retain the old 13-field text journal and
its existing account-scoped checkpoint namespace. A separate bounded
reaction-aware journal stores 17-field rows, including the original source's
own and third-party reaction values and their independent monotonic revisions.
It is captured incrementally along with text changes, and cleared/redacted
with the same source history rules. Higher revisions replace replica state;
older revisions cannot undo a removal, equal-revision conflicting values
reject the operation. Capture failure prevents advertising a complete
reaction-aware journal, rather than silently presenting stale state.

A linked replica can queue set/remove of its own reaction by immutable
sourceRecordKey, including the original direction, exact original peer
certificate evidence and expected source revision. Current reciprocal paired
account scope and source authority are checked before accepting. A durable
request UUID/body reservation binds a separate source-owned reaction
operation UUID. The original source alone increases its revision and stores
the pending ordinary Nearby interaction. A replay after a crash between row
save and receipt save recognizes the exact marked operation; duplicate requests
do not create another reaction revision or operation. A changed UUID body,
stale revision, wrong original direction/peer/pin/scope, or revoked requester
is refused. If the desired emoji already matches at the exact expected
revision, no new ordinary interaction is needed. The receipt is
**origin-queued** (or accepted no-op), not external peer acknowledgment.

A routed reaction may traverse Nearby only after its durable matching receipt,
current same-account requester scope, exact original known peer certificate
and live verified route still match. Source-owned pending routed operations
survive normal settled-history retention. Local source reaction changes can
supersede an earlier queued reaction with a new revision. Direct external
interaction frames never modify an imported replica; that state comes only
from its verified source journal. The peer reaction is separately supplied by
the original device's existing authenticated Nearby interaction handler.

This is developer-only backend work: only settled Nearby text and the
existing supported emoji set/removal are included. No new UI, pin/edit/delete,
file/room reaction routing, multi-origin transitive account sync or external
peer wire acknowledgment test is provided. If two offline linked devices
queue different desired values against the same source revision, only the
first accepted change wins; stale intents require fresh reaction state before
the user retries. Old pre-v7 builds do not enforce the new routed-reaction
gate, so downgrade with pending experimental reactions is unsupported. The
additional journal and existing bounded action stores need production
compaction, recovery UI, performance and physical-device verification before
a public feature.

## Per-account settled Nearby text pins (developer v9/v10)

This backend uses the existing experimental linked-history setting, with no
public switch. It negotiates v9, or v10 when the already experimental archive
catalog is active, and uses a separate 19-field journal and checkpoint
namespace. v7/v8 reaction-aware 17-field rows and earlier 13-field rows remain
unchanged. Account pin state is independent of reactions and read/delivery
state. An original local pin is adopted as the baseline at revision zero
without deleting legacy data. The original authority maintains a monotonic
account pin revision; an explicit local source pin change in the current
account updates its normal local pin and the account revision. Replica rows
store account-pin fields separately from legacy per-device `pinnedLocal`.
Grouped callers can read `accountPinKnown`, `accountPinned` and
`accountPinRevision`. An account unpin does not erase an independently
chosen local pin on another device; a future unified UI must distinguish
these semantics.

A linked replica queues set/unset by immutable sourceRecordKey, exact original
direction/third-party certificate and expected source account-pin revision.
Current reciprocal membership, account and origin are verified before the
source is changed. Its immutable request UUID and separate source-owned
operation UUID are reserved before the durable source row commit. A matching
replay after interruption returns the same **origin-applied** receipt and
does not increment revision twice; a same-value request is a no-op. Stale or
changed replay, incorrect original direction/pin/scope, missing/deleted/hidden
or unsettled source rows reject. The source pin applies only to the owner's
local account; no third-party Nearby message edit, reaction, receipt or
network mutation is generated. Revision deltas replicate independently of
the source receipt. Older snapshots cannot undo an account unpin; conflicting
equal-revision values are rejected.

This is developer-only settled Nearby text pin state, not a public pinned
message view, file/room pin parity, transitive account sync or a release.
Older builds and legacy local changes while the experimental setting is off
do not author account-pin revisions; source local legacy choices remain
local until explicitly promoted through the experimental authority path.
Do not downgrade or merge experimental profiles without a migration/recovery
design. The separate bounded journals and durable action receipts require
production compaction, conflict/recovery UX and platform testing.

### Long Nearby text (v11/v12)

Full ordinary Nearby text up to 256 KiB UTF-8 is eligible in the separate `linked-long-text-journal-v1` and checkpoint domain. v11 adds this text capability on top of v9 pins/reactions; v12 also supports the v10 attachment catalog. The beacon retains the legacy `tc9/10` field and separately advertises `tl11/12` when it fits. Older versions can still negotiate the v3–v10 protocols but cannot synchronize the long messages through those protocols.

The initial TLS-paired hello remains limited to 64 KiB with empty action placeholders. Only after both reciprocal pairing scope/account and greeting checkpoints are verified can the session accept 2 MiB bounded JSON frames. Long actions are exchanged in distinct request/reply/ack phases. Dynamic history pages fit up to three complete operations within the bound; no truncation or partial row ACK. The original source-authoritative send operation and receipt rules also apply to long sends. A legacy peer never receives a long action body; the action remains pending for a compatible peer. The ordinary Nearby outbox still requires current verified recipient route and recipient text capability before transmission. Origin-queued is not third-party delivery.

Long journal still has the explicit 16,384 operation/32 MiB/storage capacity and bounded checkpoint count. Durable action outbox and receipts each have a 32 MiB aggregate budget and 4,096-file count, with a 2 MiB per-record bound; capacity failure is a refusal/retry, not eviction. Existing v3–v10 wire formats and namespaces are unchanged. This is developer-only and default off; full-history storage paging, mixed-version content convergence for oversized text, third-party recipient acknowledgement, and physical-device performance remain unverified.

### Source-authoritative edit and delete-for-everyone (v13/v14)

These capabilities reuse the identical v11/v12 long-text journal and checkpoints; only the authenticated long-action negotiation changes. Legacy tc9/10 and tl11/12 advertisements remain, with a separate tm13/14 capability, and the authenticated Nearby probe request/proof now carries both extensions. A challenge-verified route uses the authenticated capability rather than a subsequent UDP hint. Earlier experimental v11/v12 builds omitted the authenticated long capability and may therefore negotiate legacy v9/v10 automatically; compatible new builds exchange the full capability. No larger greeting is permitted.

Only an existing outgoing settled text replica with exact source record identity may request edit or delete. The origin must own the source row, verify current reciprocal pair scope/account and immutable requester and recipient pins, and compare the expected original mutation revision. The original authority retains normal Nearby mutation semantics and reserves the operation UUID/immutable receipt before saving source state. The original recipient must have advertised authenticated mutation capability under its pinned certificate; unknown/older capability or excessive edit size is a retry, not an unauthorized local edit. A current verified route and current requester/recipient authorization are required before actual transmission. Old paired peers never receive this action. Local hide is unchanged and does not create an external mutation.

Source receipt is `origin-queued`, not third-party delivery. The original settled history exports a mutation revision only after the actual Nearby ACK clears the normal pending flag. Delete redacts older journal bodies immediately; a current visible replica converges when the settled tombstone arrives. Revocation blocks pending external wire transmission rather than silently reverting source state. A newer source-local mutation can intentionally supersede an earlier routed one.

`queueAccountEdit(sourceRecordKey,text)` and `queueAccountDelete(sourceRecordKey)` return durable operation UUIDs. `routedMutationStatus(sourceRecordKey)` and grouped row fields (`routedMutationPending`, `routedMutationStatus`, `routedMutationOperation`, `routedMutationReceiptStatus`) derive requester state from the durable outbox. Identical in-flight intent returns its existing operation, a different edit/delete while pending is refused, and `canRouteMutation` is false while pending. A settled matching replica revision/content is `source-updated`, not an operation-attributed external ACK; conflicting later revision is `superseded`. Revoked pending requests remain identifiable in archived account records once revocation is known locally; an offline requester cannot infer a remote-only revocation before learning it. `accountMutationPending` is source-local normal mutation state only.

No public UI enablement or release is included. Physical devices, offline multidevice transitive sync, older external recipients without authenticated capability, attachment mutation, Rooms, pending local-only hide replication, and full journal paging/compaction remain separate.

### Reply context and routed text replies (v15/v16)

The existing Nearby protocol stores only a bare `replyTo` UUID and renders the latest visible quoted message; it does not carry an immutable copied preview. Preserve that raw UUID and a separately verified exact source-record key in the new `linked-reply-text-journal-v1` and checkpoint domain. v15/v16 retain all prior journal generations, add an authenticated reply capability and still use bounded long-action frames. Source target resolution requires exactly one original (not imported) target in the same original peer conversation, same historical account and peer certificate; missing or ambiguous UUIDs stay unresolved. A known target direction cannot silently be reassigned to a different source record. No quoted body is copied separately. Edits update the live target preview; hidden or deleted targets are not visible; a deleted reply tombstone has no quote metadata.

Grouped text rows expose `accountReplyKnown`, `accountReplyTo` (raw UUID, display only), `replyTargetSourceRecordKey` (exact key or empty), `replyAvailable`, and `canReplyFromAccount`. UI must use the exact key in the same grouped conversation, never search by bare UUID across sources. Imported raw quotes are private fields rather than legacy direct-chat replyTo, so an old direct view cannot misattribute a quote. File/voice preview appears only when the exact original archive row is available; no copied file body.

`queueAccountReply(targetRecordKey,text)` queues a routed reply to an exact imported, visible, settled original **text** record (sent or received). The original authority validates the current paired scope/account and original destination pin, requires a unique original target UUID within its source conversation, reserves the outgoing UUID/receipt and preserves the native replyTo on wire. Existing older peers never receive this new intent; an identical pending routed reply returns its existing operation UUID. `sendAccountReply(targetRecordKey,text)` is the peer-specific native helper for a local original text target, without changing selected conversation, with persisted source target validation before ordinary outbox transmission. Pending source routes will not transmit a now ambiguous target.

`accountReplyOutbox(targetRecordKey={})` provides durable operation, targetRecordKey, text, origin, peer, status, receiptStatus, pending, sourceMessage and replyAvailable for the current account (or exact target's historical account). `origin-queued` is never an external ACK; `source-updated` indicates the original settled reply appeared in the replica. A settled observation of the exact source-assigned outgoing UUID is committed to its durable outbox before the reply-journal checkpoint; later deletion of the reply itself or local clear cannot regress requester status to pending. If the original target is later deleted the surviving reply is still a reply, but its preview is unavailable. Archive-only or revoked source routes remain read-only; offline requester cannot infer unseen revocation.

No public UI enablement or release is included. Routed replies to attachment/voice targets, Room replies, cross-origin quotes, full history paging/compaction, transitive member sync and physical-device validation remain separate.

## Indexed journal storage candidate

The experimental journal can now use QtSql/QSQLITE with an indexed append
log and a separate durable checkpoint table. Every previous wire generation,
operation sequence, skip and checkpoint namespace remains unchanged. Prior
version-2 JSON files are retained unchanged; migration stages a separate
database, verifies every row/skip and checkpoint, then atomically renames it
and records a migration marker. Once migrated, absence/corruption of the
database fails closed instead of reopening the stale JSON. The retained
legacy JSON may contain historic text subsequently redacted from the active
database: it is a sensitive local migration backup, not a sync source.
Do not downgrade the app against the same profile or copy the backup into
active storage. A pre-existing capture-failed marker still requires explicit
recovery; migration cannot invent data omitted before the retention fix.

New journal instances have no artificial operation or byte ceiling (still
limited by disk, SQLite and the protocol's finite cursor space). Explicit
test capacity arguments are supported. Capture updates are transactional;
redaction replaces selected source bodies with skips without changing sequence
numbers. Receiver history is persisted by its idempotent application callback
before committing its checkpoint, preserving safe replay on interrupted ACK.
Page reads are limited to three operations. No age-based deletion or offline
checkpoint pruning is performed.

This is not unbounded full-account history: the identity index, full source
snapshot generation, local timeline storage and attachment inventory retain
their separate constraints. The SQL journal accepts a streaming producer, but
PeerHub still constructs full exports. Runtime old protocol compatibility is
separate from on-disk downgrade safety. WAL plus FULL synchronization are
required; package and platform validation of the Qt SQL driver, backup/restore
of database and WAL/marker, mobile thermal/performance validation, corruption
recovery UX and identity-index migration are outstanding before production use.

### Indexed account identity storage (local candidate)

The account identity index uses a separate SQLite database and explicit migration
marker. Migration verifies legacy JSON byte provenance and every identity record
before switch, leaves the original unchanged, and rejects missing/corrupt active
DB rather than restoring a stale backup. Exact record key/account/peer/pin/scope
and alias validation is unchanged. Writes use a single-row transaction with a
compare-before-commit check; new profiles have no default 24k-record/32 MiB
identity cap. Explicit test capacities remain available. A grouped identity query
streams rows and accumulates the returned record keys; the current API still
returns all those keys, so this is not full UI/history paging.

Isolated Linux unit: 60,000 identities, 72,413,184 bytes SQLite file, exact legacy
migration/interrupted staging and after-rename recovery, changed legacy refusal,
missing/corrupt DB refusal, explicit capacity and restart route proof (31.35 s).
Production Windows/Android QSQLITE packaging, full indexed message-history load,
incremental exports, app memory and physical linked-device tests remain gates.

## Source capture coalescing candidate

The experimental history source no longer treats view-model notifications
(selection, presence, avatar, imported history) as local source edits.
Durably committed original source events schedule a fixed 250 ms coalescing
window rather than triggering five full reconciliations synchronously.
Source identity observation still occurs at the durable original event.
The startup path, owner transition, trust/profile evidence invalidation and
authenticated handshake retain reconciliation; a handshake scans only its
negotiated journal generation. Pending work for other generations stays
independent. Explicit local hide/clear/delete source redaction is synchronous.
A crash before the timer runs leaves the authoritative local chat persisted
and startup reconciles it; intermediate local pin changes can be collapsed
to their latest monotonic revision without changing message identity.

This reduces repeated whole-history scans but is not incremental source
indexing or bounded-history memory. Full source export and identity scans
still occur at authenticated sync and on a coalesced mutation/evidence burst.
The five generations may remain expensive for very large histories;
physical Android CPU/thermal profiling is required before making any
battery or temperature claims. No production feature enablement.

## Owner-off independent plain-text candidate

This remains separately default-off, not an enabled product feature. Protocol
17/18 extends the authenticated paired greeting only by negotiated membership
evidence; previous v3–v16 greetings and journal sequence namespaces remain
unchanged. The owner signs a domain-separated RSA-PSS/SHA-256 claim with its
existing local device key (only the public certificate is carried). The
claim contains exact owner and member UUIDs/certificate fingerprints, account
principal, hashed reciprocal pairing scope, issue time and a maximum 24-hour
lifetime. No private key or raw pairing secret is shared.

The phone stores the credential atomically and revalidates it against its
current owner, member fingerprint and exact reciprocal scope on every use.
A locally revoked/unpaired member or expired/corrupt credential cannot be
presented. Credentials are sent on authenticated direct probe/proof only
after the recipient advertises grouping-evidence support; not on UDP
discovery. The recipient requires its own independently pinned owner and
fresh independently authenticated phone certificate. The claim is only
grouping evidence, never TLS trust, tool authorization or original message
authority. A witnessed fresh compatible owner roster omitting a previously
proved member records a local scope revocation. No online revocation service
exists: if the owner remains offline, a previously issued credential may
remain usable until expiry. Recipient historical grouping already observed
stays historical; no newly unverified identity can acquire it. Clock and
disk-failure handling and renewal/revocation distribution require further
platform hardening before general release.

New direct plain text can be queued as the phone's own durable UUID using
the exact original conversation reference and an independently pinned
recipient that matches its historical evidence. Transmission additionally
requires fresh direct route, valid member credential, current local scope,
and authenticated recipient proof accepting the owner account grouping.
If these conditions fail (including PC being offline past expiry), the
message remains queued without source-PC fallback. A repeated operation UUID
reuses the existing exact row; ordinary Nearby ACK reflects actual recipient
delivery. The source-owned edit/read/reaction/routed-reply paths are not
changed. Bare reply UUIDs are insufficient for cross-origin quoting;
new exact cross-device reply references remain a separate protocol design.

The combined app's grouped composer is enabled for this path only with the
separate default-off `experimental/accountMemberEvidence` setting (alongside
linked text history and unified chat UI). A linked-member composer always
creates its own guarded plain-text operation for an exact settled row, even
after a previous phone-originated message. It does not silently fall back to
ordinary send. A non-member recipient selects only a currently reachable
member whose authenticated owner principal matches the historical conversation.
The integrated three-process fixture invokes this same composer API (not a
physical Android gesture): third guarded outgoing text, automatic incoming
route selection, queued invalid evidence, reconnect and exact catch-up passed.
Local messages show queued status until an actual ACK; linked-origin intent
receipts remain distinguishable. Cross-origin replies and first contacts with
no shared account history, longer owner-off periods beyond the credential
window, older clients not supporting member evidence, v18 archive negotiation,
Room parity and physical platform acceptance remain incomplete.
