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

TASK-012 adds the first persistent metadata catalog. Migration 7 stores separate
StoryID and PublicationID UUIDv7 identifiers, provider-scoped publication
identities and default local library membership. AO3 work and chapter URLs
resolve to the same work identity. Standard cURL checks the public robots
policy and retrieves bounded work metadata from eligible AO3 sources. The
provider verifies document identity and parses attribution, summary, tags,
statistics and series membership with libxml2. Expiring previews are
session-scoped. Explicit confirmation rechecks source eligibility and adds
the story, publication and library membership in a SQLite transaction.

The Add to Library Search tab queries SQLite. Source discovery remains an
explicit tab using the earlier provider and inference pipeline. My Library
has a bottom inspector with compact and expanded views. Series assignments
come from AO3 metadata. The inspector links indexed stories through shared,
documented series membership and shows empty states when no links or artwork are available. Characters and pairings remain tags. Chapter
content, reading progress and binary artwork remain outside the catalog.

TASK-012 passed eight Debug tests with standard cURL and ten Release tests
with both cURL backends and Chromium enabled. The Vite build and desktop and
mobile fixture browser workflows passed, including a native server restart.
The live AO3 chapter URL returned HTTP 429 before a metadata preview and the
temporary library stayed empty. Docker daemon permissions blocked the
container smoke test.

TASK-013 migration 8 stores common retrieval overrides and separate standard
cURL and cURL Impersonate connection timeouts per source. The source editor
renders the selected transport's fields and retains dormant overrides.
Provider requirements and operation deadlines still constrain requests.
The shared cURL implementation checks redirect destinations before sending,
separates redirect hops from retries and the HTTP request budget, and applies
origin pacing. Chromium retains its existing native navigation and readiness
policies. AO3 approves only queryless navigation within the same work and its
cached robots policy.

The TASK-013 live frontend test saved standard cURL options and submitted the
original AO3 chapter URL in a disposable database. Robots retrieval returned
HTTP 200 and the canonical work request timed out before receiving an upstream
HTTP status. Live metadata and the earlier redirect destination remain
unverified. Controlled browser and HTTP fixtures verified the typed local
budget failure and the permitted redirect path through confirmation.

Source selection now uses capability subset matching for every access method.
AO3 and Royal Road advertise compatibility with cURL, cURL Impersonate and
Chromium. AO3 uses restricted document retrieval, with provider-approved
redirects and no Chromium subresource requests or JavaScript execution.
Unavailable matching retrievers remain visible as disabled choices. Devvit's
authorized standard HTTP identity requirement remains in its descriptor.

Robots policy retrieval is now shared by origin through RobotsPolicyService
using standard cURL, independent of the selected page renderer. It matches
the Scriptorium product token and retains conservative denial behavior.
HTTP error conversion preserves request counts. Chromium publishes counts
before early origin responses and excludes rejected resource requests from
the count; the relay no longer generates an artificial HTTP 403. The controlled
server verified HTTP 403 with one admitted request, zero-budget failure
without upstream status, and the one-request redirect budget without
contacting the redirect target. All eight Debug and ten Release tests passed,
and the catalog browser fixture passed. A single subsequent live Chromium
analysis retrieved robots.txt using standard cURL (HTTP 200, one request),
then the AO3 work page returned HTTP 403. No metadata was imported.

Source updates now retain per-retriever settings when a different transport
is selected or partially updated. Legacy response-only Devvit token status
fields and an empty Chromium transport configuration are accepted without
granting credentials. The editor displays and focuses backend HTTP validation
details and retains failed drafts. AO3 keeps the canonical work URL and a
distinct queryless retrieval URL, requesting a submitted chapter directly.
Scoped Chromium import applies configured attempts and redirects at the
coordinator level; each isolated navigation has one request while the
overall operation retains its provider/source cap and deadline. Effective
configuration and deadline are logged before native retrieval.

The saved AO3 preferences were inspected read-only. Test coverage reproduced
the valid seven-request, 30-second, five-second-interval, and 15-second
connect-timeout settings in a disposable source, verified successful PUT and
transport switching, and verified explicit backend validation errors in the
browser. The provider retains its 15-second analysis and four-request work
fetch ceilings. The original rejected request payload was unavailable.
Local HTTP fixtures verify direct chapter retrieval and no parent request
with each native transport. Live AO3 testing remains paused at the user's request.

The configurable retrieval and cURL connection timeout ceilings are now
300,000 ms. AO3 uses the configured analysis deadline up to that ceiling,
with the existing 15-second default and shared request budget.

## TASK-014

Provider instances own platform access and retrieval configuration. Discovery
sources reference a provider UUID and own the discovery location and enabled
state. Migration 9 retains the existing provider configuration rows, assigns
provider UUIDs and migrates previous search scopes. Publications preserve their
platform identity and canonical links independently of the provider association.

Direct URL import uses provider-owned, network-free URL matchers. It resolves
an enabled direct-import instance, uses that instance's configured retriever
and retains the preview and confirmation flow. AO3 chapter links resolve to
work identity. Reddit API Access can resolve public post metadata without an
existing discovery scope. Royal Road URLs are recognized and currently have
no direct import handler.


The TASK-014 correction uses migration 10 to keep one configured provider
per platform. Search locations retain separate scope, enabled state and
candidate settings. Conflicting connections remain archived and block the
shared platform until the user selects a configuration. Search adapters
produce candidates. The generic import service passes the selected URL to
the provider for analysis, then sends confirmed metadata to the catalog.
