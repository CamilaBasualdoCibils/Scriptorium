# Scriptorium project context

Source discovery uses the retrieval result contract in
[Retriever.h](Source/Retrieval/Retriever.h). Standard cURL and cURL Impersonate
are separate backends. Verification detected by the Reddit parser is surfaced
as a typed per-source failure.

TASK-007 adds a Chromium retriever using the official pinned Linux x86-64 CEF
binary. CEF retrieves the main document and same-origin GET resources through its
Chromium network stack using a bounded TCP relay. Native TLS is preserved.
The browser renders the page at its original origin and returns the DOM
separately from the original HTTP response. A private profile and user, PID and network namespaces isolate each
render. Cross-origin resources and persistent sessions are outside this scope.

TASK-008 adds access method capability checks and provider-owned readiness
conditions. Chromium tracks the document generation and waits for load,
stability, and required markup under one deadline. Providers supply generic
readiness conditions and a separate document classification callback; no
retriever contains source-specific logic. HTTP responses and Chromium snapshots
use the same provider classifier. Reddit Public Web story
verification retrieves one discovered post, verifies its identity, and limits
the model to citing observed body blocks. Fixtures verify this pipeline.
The authorized live r/HFY search stopped at Reddit verification before
returning a publication.

TASK-009 introduces an in-memory HumanInteractionManager, a local-session search
operation API, and a private CEF frame/input viewer in Activity and Add to
Library. Provider classification triggers the generic interactive wait, and
provider readiness determines when the retained browser can resume. The
controlled browser fixture verifies real input and resumed retrieval. The
metadata retrieval worker waits independently of inference workers.
The authorized live HFY search reached a human-verification interaction in the
web UI. Reddit displayed a loading screen in the retained renderer. The original
same-origin GET restrictions remain in force, so external verification resources
and form submissions are outside its supported scope. Live verification,
publication retrieval and model identification remain unresolved.

Both native configurations passed nine CTest entries, the frontend build and
four frontend tests passed, and the development GDB/Vite/Ollama checks passed.
The production Docker image built and passed startup, frontend, health,
non-root execution and bundled library checks. Chromium remains unavailable
under the default Docker namespace policy.

TASK-010 integrates an independent Devvit SDK companion under
`Integrations/Reddit/Devvit/scriptoriumbot`. Source migration 6 preserves
authorized API choices and converts legacy Reddit Public Web selections to
Offline. Devvit Bot uses the standard cURL retriever and backend-only managed
token; the companion returns bounded metadata and explicitly authorized
publication bodies to Scriptorium. Devvit's global approved source and body
permissions constrain managed clients. Playtest upload and the moderator-only
HFY action executed from r/scriptoriumbot_dev. The plain title query returned
zero SDK results (`count=0 scanned=0 partial=false`), and a prefix query
also returned zero. A one-post public HFY listing returned one real post
from the other community, confirming cross-community listing access. Ordinary signed-in Reddit search confirmed the canonical title, and the
corrected SDK query still returned zero. A separate developer-only form using
an observed HFY permalink successfully retrieved installment 198 by Jcb112
(ID `1yk1w93`, 34,193 UTF-8 body bytes) via the SDK. This did not use the external
endpoint or run inference. Automatic SDK search and Scriptorium story
classification remain unresolved. External Endpoints requires
Reddit approval and a configured managed token before end-to-end use. The
Devvit build is independent of native and Docker builds.

TASK-010 native Debug and Release builds passed nine CTest entries each;
companion unit tests, typecheck, lint and build passed, as did frontend tests
and build, source settings restart/redaction checks, development GDB/Vite
and Ollama checks. The production `scriptorium:task010` image passed startup,
health, source access descriptors and packaged dependency checks; Chromium
is unavailable under the default Docker namespace policy.
