> [!IMPORTANT]
> **TODO BEFORE PUBLIC RELEASE: OBTAIN ROYAL ROAD'S EXPRESS PERMISSION FOR AUTOMATED ACCESS.**
>
> Royal Road's Terms of Service restrict automated access.
> Contact Royal Road to discuss authorization for search,
> metadata retrieval, update monitoring, and content acquisition.
>
> https://www.royalroad.com/tos

# Scriptorium

Scriptorium is a self-hosted, multi-user literature management, acquisition and reading server inspired by the *Arr ecosystem. It focuses on serialized and independently published fiction, including works that are still being written, while leaving room for traditional ebooks.

## Goals

- Catalogue works, authors, chapters, revisions, series, universes and artwork.
- Monitor publications and discover new, revised or missing chapters.
- Support structured sources such as AO3 and Royal Road and authorized access to less structured sources such as Reddit.
- Represent relationships between works: alternate universes, canon divergence at a chapter or passage, side stories, sequels, crossovers and continuations.
- Use deterministic extraction when possible and optional LLM-assisted classification when needed. Preserve the original text and require review for ambiguous results.
- Suggest artwork and relationships with attribution and provenance.
- Support manual imports and optional external download clients and indexers for standard ebook acquisition.
- Provide a built-in reader, per-user progress, bookmarks and annotations.
- Expose an authenticated REST API for catalog browsing, chapter access, ebook retrieval, incremental updates and reading synchronization. OPDS can be added later.
- Preserve author attribution, source URLs and author-provided support links. Respect source access rules, artwork permissions and content distribution rights.

## Deployment model

A single modular application should work for a personal self-hosted instance, a shared home server and a managed multi-tenant hosting service. A first-run setup will eventually provision local accounts and a default workspace. Libraries, access permissions, credentials, acquisition settings and reading state must support isolation between workspaces and users.

The catalog and acquisition subsystems belong to the same application, but have independent interfaces. Acquisition is optional; works can exist only as catalog references, without downloaded content. Store chapters and revisions as canonical content and treat EPUB as an export format rather than the primary record.

Avoid mandatory external services. Future installations may use a local database and filesystem or managed PostgreSQL and object storage. Design for those options without implementing them prematurely. Inference is optional and, when enabled, uses an external shared inference service by default.

## Technology stack

- Backend: C++20, Drogon, CMake, vcpkg manifest mode, spdlog logging.
- Configuration and persistence: TOML (tomlplusplus), Drogon SQLite, filesystem binary content, OpenSSL SHA-256.
- Inference: optional external inference server accessed by the C++ backend over HTTP. Ollama provides the first local discovery mode. OpenAI-compatible execution is planned; llama-server is an example of a compatible external deployment. No mandatory llama.cpp, model weights or Python dependency in the application.
- Frontend: React, TypeScript, Vite and Mantine.
- Development: VS Code, CMake Tools, GDB and Vite development server.
- Distribution: Linux Docker image with the compiled backend and production frontend served from the same origin.

## Backend logs

Debug builds emit first-party spdlog messages at trace level. Release builds
emit info and higher. The startup message reports the active level and logs
flush at that level. Drogon and Trantor use the same spdlog sink at info level
to keep raw framework HTTP tracing out of the logs.

AO3 import logs distinguish the robots policy and work-page retrievals. Each
stage reports its outcome and any upstream HTTP status. Debug adds policy
cache and cooldown details, transfer sizes, cURL attempts, and API request and response events. Outbound HTTP logs show the request method, origin and path, including actual redirect hops. Queries are redacted, and credentials, preview handles and publication text stay private. Chromium main-document requests log at info and subresources at trace. Isolated helper diagnostics go to stderr so their stdout response protocol remains intact.

## Inference deployment

Scriptorium is an inference client, not an inference engine by default. Users may connect to a server running on the same host, in another Docker container, or remotely. This allows multiple applications and hosted workspaces to reuse the same models and CPU/GPU resources rather than loading duplicate models in each application container.

- External providers are configured by endpoint, model and optional credentials. Inference remains disabled until explicitly configured; all deterministic features work without it.
- Search analysis uses application-managed tools and one local Ollama model. General inference profiles and task assignments remain future work.
- Validate schema-constrained results, preserve original story content, apply request timeouts and resource limits, and isolate workspace credentials. External services must not be assumed to be trustworthy or available.
- Deploy inference independently: no inference container, GPU, model download or inference service is required to start Scriptorium. Optional Compose examples may show separate service deployment later.
- Embedded llama.cpp could be offered as a future opt-in build feature if useful, but it is not required and is not part of the first milestone.

## Initial scope

The first milestone is strictly a runnable application foundation: a minimal Drogon executable, a mostly empty Mantine sidebar with routed tabs, a health endpoint and a frontend-to-backend connectivity check. CMake coordinates builds, vcpkg installs native dependencies, and a compound VS Code launch starts both processes. A Docker image serves the production frontend directly through Drogon.

TASK-002 established typed configuration, SQLite migrations and a filesystem content store. TASK-012 adds a persistent metadata catalog and the default local library. Inference remains optional. Account management and a reader are future milestones.

### Settings and Add to Library

Expand **Settings** in the sidebar to open **Providers**, **Discovery Sources**
or **Inference**. Use **Save** to apply changes. Navigation warns before
discarding edits.

**Settings → Providers** manages one connection per publishing platform,
including credentials, a retriever, and retrieval limits. When legacy
connections disagree, **Resolve configuration** lets you choose which saved
connection to use. Saved choices remain archived.

**Settings → Discovery Sources** manages search locations and their candidate
limits. A shared Reddit provider can serve multiple subreddits, each with its
own enabled state and optional flair filter. Devvit locations can also set
their preferred match strategy. Reddit discovery sources can also point to the authorized Searching inference provider. Select a result's publication to open the
same URL import preview used for pasted links. Disabling a provider pauses
its locations. Remove or reassign those locations before deleting the provider.

**My Library → Add to Library → From URL** detects the provider from a story URL
and previews metadata before confirmation. Direct imports work without a
discovery source. AO3 accepts public work and chapter URLs. A chapter URL is
retrieved directly and normalized to its parent work for catalog identity.
Reddit URL imports require authorized API Access and can resolve public posts
outside configured discovery subreddits. An optional local Ollama Story
analysis model verifies narrative evidence from the selected post before the
metadata preview. Discovery uses its separate Searching permission. A connection
can use Devvit for discovery and authorized Reddit API credentials for direct
imports. Royal Road fiction
URLs are recognized, with direct retrieval unavailable.

Review the recovered metadata and choose **Yes and import to library** to save
it. Choose **No** to edit the link again. Previews expire after five minutes
and closing the dialog discards the preview.

The catalog records a logical story and its external publications separately
using backend-generated Boost.UUID v7 identifiers. Repeating an import of the
same AO3 work reuses its IDs and ensures membership in the default local library.
The server persists metadata and links readers to the original publication.
AO3 import obtains the robots policy through the shared HTTP-only
`RobotsPolicyService`. It uses standard cURL independently of the full-page
retriever, and caches successful policies by origin for 30 minutes. The
policy and metadata requests identify Scriptorium consistently. Specific
case-insensitive product-token rules take precedence over wildcard groups.
Multiple matching groups combine, and longest matching paths take precedence.
Policy retrieval failures are conservative denials, including HTTP 403,
and are never used to justify switching transports. The page uses bounded HTTPS
retrieval. Chromium's metadata mode restricts navigation to the approved
document, disables JavaScript and blocks subresources. Isolated executors
return proposed redirects to the parent for provider approval. Import follows
approved queryless same-work redirects within the request and redirect limits
and stops at access gates. Use personal indexing within AO3's applicable terms. See the [AO3 Terms of Service FAQ](https://secure.ao3.org/tos_faq?hide_banner=true).

**Search** searches saved titles and author names locally. Add an indexed result
directly or choose **Import story** to analyze its URL. In **My Library**,
select a story to open the docked inspector. Expand it for Overview,
Publications, Relationships and Gallery. AO3 series links represent
membership and connect catalog stories with the same documented series.

The versioned catalog API exposes these endpoints.

- `POST /api/v1/imports/analyze` with `url` and `operationId`
- `DELETE /api/v1/imports/analysis/{operationId}` to cancel an analysis
- `POST /api/v1/imports/previews/{previewId}` to confirm and `DELETE` to discard
- `GET /api/v1/library` and `GET /api/v1/catalog` with `q`, `status`,
  `sort` and `page` parameters
- `PUT /api/v1/library/{storyId}` to add a catalog entry to the local library
- `GET /api/v1/catalog/{storyId}/relationships` for connections through documented series memberships

Import operations use the existing `X-Scriptorium-Interaction-Owner`
session header. Accounts and explicit library selection are future work.

**Source discovery** is the explicit remote search tab. The discovery contract
remains `POST /api/v1/search` with title `query` and/or Reddit `author`,
optional `sourceInstanceIds`, relevance order, a `limit` of 1–40 and a
`page` of 1–25. Responses carry transient result groups, per-source statuses
and `nextPage` when available. Royal Road title discovery uses one bounded
HTTPS request per search page for the selected instances. Enable the instance
and **Enable Search**, then use **Source discovery**. Live Royal Road automated
verification requires express permission.

Run `ctest --test-dir build/debug -R '^Search$' --output-on-failure` for the
fixture-backed discovery API and `node --test Web/tests/publicationDisplay.test.mjs`
for candidate selection defaults and page-count labels.

The configuration API exposes provider descriptors at
`GET /api/v1/providers/sources` and instance list and create operations at
`/api/v1/sources`. Use `GET`, `PUT` and `DELETE` at `/api/v1/sources/{id}`
for an individual instance. Create and update accept `providerType`, `name`,
`enabled`, `searchable` and `configuration`. Instance IDs are decimal strings.
Readiness and future search eligibility are returned separately from the saved
preferences. Settings are installation-wide until workspace ownership is added.

**Settings → Inference** saves external Ollama, llama.cpp and OpenAI-compatible
server configurations in SQLite. Each provider has a name, endpoint, timeout,
concurrency limit and enabled preference. The settings API uses
`GET` and `PUT /api/v1/settings/inference` and requires the current revision on
save. **Tasks → Searching** grants explicit search permission per provider.
Existing providers migrate with no task permissions. Reddit discovery requires
exactly one enabled, tool-capable Ollama provider on loopback with a configured
**Search model** tag. A missing, unsupported, or ambiguous provider blocks Reddit
discovery. Royal Road remains independent of inference.

### Reddit discovery and optional Ollama debug launch

Install Ollama separately and install the model once:

```sh
ollama pull qwen3:4b-instruct
```

Choose **Full Stack + Ollama Qwen3 4B Instruct** in VS Code. It uses the existing
build-before-launch preparation and starts the usual GDB and Vite sessions.
The optional helper checks `http://127.0.0.1:11434/api/tags`, reuses a healthy
existing server or starts `ollama serve`, and stops only its own child. Missing
Ollama or weights leave the application available. The helper never pulls weights.
For a readiness-only check use `bash Development/ollama-dev.sh --check`.

In **Settings → Inference**, save an enabled Ollama provider at
`http://127.0.0.1:11434`, with **Searching** enabled and **Search model** set to
`qwen3:4b-instruct`. Recommended settings are a 120-second timeout and one
concurrent request. Discovery uses context 8192, temperature 0.1, up to 10
model requests and 20 application tool executions per analysis.

### Retrieval backends and Reddit access methods

**Settings → Retrievers** lists built-in backends and availability. Each source
has a **Retriever** setting, defaulting to cURL. Standard retrieval uses pinned
libcurl 8.22.0#1 (OpenSSL and c-ares), TLS verification, bounded sizes and
deadlines, same-origin GET redirects and per-domain request throttling.
cURL Impersonate is enabled by default on Linux and built from lexiforest
commit `a30b3d8f82ba4f113563713dc6615b9cc3e0a61a` using CMake
`ExternalProject_Add`. Its dependencies are pinned with upstream SHA-256 hashes.
Standard libcurl continues to use the vcpkg manifest.

The fork runs in a private native helper, `scriptorium_curl_impersonate`, which
links only the fork's libcurl. The main server links vcpkg libcurl. The helper
uses the native `curl_easy_impersonate` API with the `chrome124` profile,
preserves TLS verification, and runs the same request validation, redirect,
size and deadline logic. The server shares domain throttling across both
backends. Cancellation terminates and reaps only the request's helper.
Anonymous private files carry binary-safe requests and responses; credentials
are absent from command arguments. No background service is required.

Both CMake presets and the Docker build include the helper and private shared
library. Install with `cmake --install` to keep them alongside the server.
To build with only standard cURL, configure
`-DSCRIPTORIUM_CURL_IMPERSONATE=OFF`. The registry reports actual availability
and unavailable selection returns an error without a fallback.
Native fork build requirements are Git, C/C++ compilers, CMake, Ninja, make,
patch, and access to the pinned dependency downloads. The Docker builder
installs these tools.

**Chromium** is listed under the Browser category on Linux x86-64. It uses
the official CEF 156.0.35 binary distribution with a pinned SHA-256. Both build
presets package the private CEF executable and resources. Set
`-DSCRIPTORIUM_CHROMIUM=OFF` to build without CEF, or use
`-DSCRIPTORIUM_CEF_ARCHIVE=/path/to/archive.tar.xz` to configure from a local
copy of the pinned archive. No system browser is required.

Chromium retrieves the main HTML document and same-origin GET resources using
CEF's native HTTP and TLS networking. An application-owned TCP relay forwards
the browser's connections to a DNS-resolved, validated IPv4 destination in
the selected origin. The relay does not terminate browser TLS or fetch HTML
through cURL. This supports external script files and
JavaScript fetches on the document's origin. The main document and browser
resources share the caller's request, byte and deadline limits. The three
retrievers share the per-domain concurrency and cooldown policy. A page that
depends on resources from another origin or exceeds its budget may render
partially. Browser network access stays isolated from the host. Each render
gets a private profile and uses Chromium's renderer sandbox. The response
preserves the original HTTP body and exposes rendered HTML separately. Reddit
Official API requires an HTTP retriever. Reddit verification is classified
before rendering and can request a local human interaction for eligible browser searches.

Source settings show the available retrievers whose capabilities satisfy the
selected access method. The server checks compatibility again when saving
or running a search. Existing saved selections remain in the database and
are reported as blocked when unavailable or incompatible.

Before capturing the DOM, Chromium waits for main-frame load, a short stable
window, and relevant browser requests to settle. The original deadline covers
same-origin navigations and subresources. Providers can also require groups of
conditions that check lifecycle events, quiet windows, delays, and the presence
or absence of simple CSS selectors. Reddit search accepts result markup or a
recognized empty state, while publication retrieval waits for a post body.
These rules are part of the provider and cannot be changed through settings.
Providers declare successful readiness conditions and supply document
classification through a separate generic request callback. For HTTP
retrievers the provider sees the completed response. Chromium also invokes
the same callback on rendered snapshots while waiting for readiness. A typed
classification error takes priority over successful readiness, while an
incomplete document can continue to render. All retrievers remain
platform-independent.

Chromium needs a non-root runtime that permits creating these namespaces.
The packaged Docker runtime includes CEF dependencies. Docker hosts that
block unprivileged namespace creation show Chromium as unavailable in Settings.
The controlled CEF test is `ctest --test-dir build/debug -R RetrievalChromium
--output-on-failure`. An optional external HTTPS smoke test is
`build/debug/Tests/scriptorium_test_Retrieval chromium-public-smoke`.

Reddit parser failures report the HTTP status/content type, bounded page title,
response size and number of recognized result elements. Known access,
verification and login pages receive a specific diagnostic. The response body,
request credentials and cookies are excluded from diagnostics.
Verification interstitials detected by the Reddit document parser carry the
`verification_required` error code in per-source search status. A failed source
does not hide successful results from other sources. The retriever error contract
also reserves `javascript_required` for content that needs rendered JavaScript;
HTTP 200 HTML remains a valid transport response until a source classifies it.

### Per-source retrieval options

**Settings → Providers** stores common retrieval overrides separately from
each transport's settings. Standard cURL and cURL Impersonate each have
their own connection timeout. Clearing an input restores the default.
Switching retrievers retains the other transport's saved settings.
Partial transport updates preserve omitted retriever configurations. A failed
save keeps the draft and focuses the backend validation message.

The HTTP defaults are one attempt, up to three redirects, four HTTP requests,
a 15-second timeout, a two-second platform interval, and a 4 MiB transfer
limit. The connection timeout defaults to five seconds. Both timeout settings
accept up to 300,000 milliseconds (five minutes). Provider requirements
and existing operation limits can lower these ceilings. HTTP attempts and
redirects share the wall-clock deadline and request cap. Safe GET retries
are limited to transient transport failures and eligible gateway responses.
Redirects are checked before sending a request and cannot expand origin scope.
Response bytes are bounded across the logical transfer.

Chromium inherits provider and browser readiness limits. For full-page
navigation its request cap includes main-frame and subresource requests. The request interval spaces
browser retrieval operations at the origin and the native browser retains its
existing subresource controls. HTTP attempts and redirect overrides are
inactive for Chromium.

AO3 has a shared Analyze deadline of up to five minutes (15 seconds by
default) and a five-request budget. Source overrides
are saved independently of these provider ceilings. Chromium's single-document
executor admits one HTTP request per isolated navigation; the coordinator
preserves the logical cap, retries, approved redirect hops, response bytes and
shared deadline across navigations. Effective settings and the remaining
deadline are logged before the logical retrieval and each actual navigation. An uncached robots
lookup uses the lightweight standard HTTP client and can send one HTTP request. Work metadata can send up to four, subject
to the source settings and remaining budget. AO3 checks the cached robots
policy on each approved same-work hop. Typed failure responses carry the
upstream HTTP status when available, separately from the application status.
AO3 HTTP 429 responses use the upstream Retry-After duration when supplied,
with a 60-second fallback. The import dialog reports the remaining cooldown
in hours, minutes and seconds on each analysis attempt.

Chromium counts admitted native resource requests and rejects requests before
incrementing the budget. An admitted request may fail before transmission.
Early HTTP responses and errors preserve the count. Local budget failures
have their own typed error, and the isolated relay closes forbidden requests
without manufacturing an upstream HTTP response.

### Human verification in browser searches

In TASK-009’s legacy Public Web integration, eligible local searches with Chromium can pause for up to five
minutes when their provider classifies a verification page. Open the browser
from Add to Library or Activity to view the retained CEF page and interact with
its controls. Closing the viewer releases control; Cancel ends the interaction.
The provider must recognize usable content before the search can resume.
HTTP retrievers continue to report the typed verification error. Other sources
can finish independently, and inference starts after metadata retrieval.

Interactions are in-memory and scoped to the initiating local browser session.
Only one viewer can control a session at a time. Frames and input are ephemeral;
restarting the server invalidates outstanding interactions. The viewer supports
mouse clicks, scrolling and basic keyboard input. Chromium retains its original
same-origin GET network restrictions and sandbox. Pages that depend on external
verification services or form submission may remain incomplete. No challenge
solving or token replay is performed.

The controlled CEF fixture verifies that a user input changes the actual retained
page and resumes retrieval. The authorized live r/HFY search for Wearing Power
Armor to Magic School produced a verification interaction, and the Scriptorium
viewer displayed Reddit's loading screen. The external verification controls
were unavailable inside the restricted browser session. No live publication
or narrative was retrieved, and no LLM story identification was possible.

TASK-009 validation used both native Debug and Release builds with all nine
CTest entries passing, including the real interactive CEF fixture and both
independent HTTP retrievers. The frontend build, four publication-display
tests, source progress fixture, local API ownership checks, GDB entry
breakpoint, Vite proxy and Ollama readiness checks passed. The
`scriptorium:task009` production image built and served its frontend and health
API with both cURL helpers available. Its non-root user and CEF runtime files
and shared-library dependencies were verified. The default Docker namespace
policy continues to make Chromium unavailable within that container.

### Reddit access modes (TASK-010)

Reddit sources offer exactly three access modes in Settings → Providers:

- **Offline** is the default for new Reddit sources. It permits reference workflows and issues no live search requests. Legacy Public Web sources migrate to Offline and need reconfiguration.
- **API Access** retains the existing authorized official Reddit API mode. Set `SCRIPTORIUM_REDDIT_ACCESS_TOKEN` and `SCRIPTORIUM_REDDIT_USER_AGENT` in the backend environment. Existing API selections are preserved.
- **Devvit Bot** uses standard cURL with a configured HTTPS Devvit external installation base and a managed bearer token. Enter the token in the masked source editor; the backend persists it in the local SQLite settings and returns only its configured status. Changing the endpoint requires a replacement token.

The independent [Devvit companion](Integrations/Reddit/Devvit/scriptoriumbot/README.md) provides a read-only official SDK search and specific-publication endpoint. External Endpoints requires Reddit approval via the [official feature documentation](https://developers.reddit.com/docs/capabilities/server/external-endpoints). Configure the companion's approved subreddit and body-transfer permission, and create the managed token in Developer Settings. The SDK playtest uses the development community overflow menu action **Test HFY story retrieval**. The development upload and moderator action succeeded. The full HFY query returned zero SDK results (`count=0 scanned=0 partial=false`), as did a shorter title-prefix query. A separate one-post public HFY listing returned one post, confirming cross-community listing access. Ordinary signed-in Reddit search found the canonical title with an additional article (`to a Magic School`), but the corrected SDK query still returned zero. The separate moderator-only **Test observed HFY publication** diagnostic retrieved an actual manually observed installment through the SDK: [Wearing Power Armor to a Magic School (198/?)](https://www.reddit.com/r/HFY/comments/1yk1w93/wearing_power_armor_to_a_magic_school_198/), by Jcb112, ID `1yk1w93`, body 34,193 bytes. This verifies actual SDK post-body retrieval; automatic Devvit search and Scriptorium LLM classification remain unresolved. The external path has not been verified with approval and a managed token.

Keep tokens outside repository files. Settings responses never return them. All live modes require approved source and inference use, and the existing Searching-enabled local Ollama model. Legacy Public Web parsing, Chromium and human interaction code remain available for independent testing and other source implementations. Royal Road live requests require `SCRIPTORIUM_ROYALROAD_APPROVED=1` once permission has been obtained.

Cross-provider groups with matching normalized titles and authors are marked
**Provisional match**. The offline CTest case
`GroupingCollisionExpectedFailure` asserts that **The Last Horizon!** and
**The Last Horizon** by the same author remain separate. The synthetic works
are independent and normalization currently groups them. The case is registered
with `WILL_FAIL` until identity verification can distinguish them. The main
fixture tests exercise both provider completion orders, partial results, task
settings persistence, and analysis guardrails.

```sh
ctest --test-dir build/debug -R 'RedditDiscovery|GroupingCollisionExpectedFailure' --output-on-failure
```

To exercise the actual C++ Ollama adapter using synthetic metadata only, run
the explicit smoke test after starting the model server. It is excluded from
the normal offline CTest suite:

```sh
./build/debug/Tests/scriptorium_test_RedditDiscovery ollama-smoke
```

TASK-005 validation used Debug and Release preset configurations in existing
build directories (`build/task004-debug` and `build/task003-release`) with the
pinned vcpkg dependencies. Both builds and all six CTest entries passed,
including the expected grouping failure. The frontend publication tests,
GDB/Vite health checks, settings browser persistence, and blocked Reddit API
checks also passed. The opt-in native Ollama tool round trip passed on
`qwen3:4b-instruct` using local synthetic data. Live Reddit work discovery was
not attempted because approved API credentials were unavailable. The VS Code
compound launch itself was not exercised, and Docker socket permissions
prevented a container build.


See AGENTS.md for engineering conventions.

## Development setup

Requirements (Linux): C++20 compiler, CMake 3.21+, Ninja, Git, GDB, Node.js 22.12+
(with npm; Node 20.19+ also works), and vcpkg. To install the pinned vcpkg revision
if you do not already have it:

```sh
# Run these commands in a directory outside the Scriptorium repository.
git clone https://github.com/microsoft/vcpkg.git
git -C vcpkg checkout e456309491fd875487bf02b8a0dca76c1b1b00cc
./vcpkg/bootstrap-vcpkg.sh -disableMetrics
export VCPKG_ROOT="$(realpath vcpkg)"
```

Keep the vcpkg checkout outside this repository. The baseline in `vcpkg.json`
is also the revision used in Docker. Native packages are installed automatically
by CMake in the corresponding build directory.

The frontend uses the checked-in `Web/package-lock.json` and `npm ci` for
reproducible installations.

### Reddit story verification

The development verification selects one observed publication and passes actual bounded post body blocks to the configured local Searching-enabled Ollama model. A confident story result requires a match to the observed publication and requested work, plus valid evidence IDs. The diagnostic reports publication identity, classification and verified text length. It never logs the post prose or writes chapters to the database.

The offline retrieval tests exercise synthetic search and publication fixtures using fake inference through both legacy Web and the Devvit companion contract. Once external access and publication transfer are approved, configure an enabled HFY Devvit Bot source and the Ollama model. From the repository root, replace `s.id=1` below with that source's ID. The pipe passes the saved endpoint and token directly to the opt-in test executable without printing the secret or adding it to its command line.

```sh
sqlite3 -readonly Data/Config/scriptorium.db "SELECT json_object('providers',json(i.providers),'endpoint',s.devvit_endpoint,'token',s.devvit_token) FROM source_instances s JOIN inference_settings i ON i.id=1 WHERE s.id=1 AND s.provider_type='reddit' AND s.access_method='devvit' AND s.enabled=1 AND s.searchable=1 AND lower(s.subreddit)='hfy'" |
  build/debug/Tests/scriptorium_test_RedditDiscovery devvit-story-live HFY 'Wearing Power Armor to Magic School'
```

The legacy Public Web opt-in test encountered `verification_required`. The TASK-010 real Devvit SDK playtest returned zero search results, while the separate observed-post diagnostic retrieved an actual installment body. External Devvit story retrieval remains unverified pending approved External Endpoints access and credentials.

### Native development

From the repository root:

```sh
cmake --preset debug
cmake --build --preset debug --target scriptorium
./build/debug/bin/scriptorium --config Development/config.toml
```

Check the backend from another terminal:

```sh
curl -fsS http://127.0.0.1:8787/api/v1/health
# {"service":"scriptorium","status":"ok"}
```

The Debug build does not require the production frontend or a model. Run from the repository root with the explicit development config; it keeps all mutable storage under ignored Data/. In a separate
terminal, run the frontend development server:

```sh
cmake -P Web/EnsureLock.cmake
cd Web
npm ci
npm run dev
```

Open <http://localhost:5173>. Vite proxies relative API requests to the native
backend at port 8787 and uses port 5173 strictly. Stop either process with Ctrl+C.
The dashboard checks the real health endpoint on load and every five seconds
after each check completes; it reports disconnection when health checks fail.

### VS Code

Install Microsoft's C/C++ extension (`ms-vscode.cpptools`); CMake Tools
(`ms-vscode.cmake-tools`) is optional. VS Code's built-in JavaScript Debugger runs
the frontend terminal. Ensure GDB, CMake, Ninja, Node/npm and `VCPKG_ROOT` are
available in the environment from which VS Code is launched.

Open the repository, press Ctrl+Shift+D, and select **Scriptorium: Full Stack**.
The compound first configures and builds the Debug executable, then installs web
dependencies using npm ci (generating the lockfile first if missing). Only after
both tasks succeed does it launch the backend under GDB and Vite in separate
debug sessions. The standalone Backend and Frontend configurations retain their
own preparation tasks; the compound uses prepared variants to avoid duplicate work. GDB passes --config Development/config.toml and uses the repository root as its cwd.
Open <http://localhost:5173> manually. The Debug backend may report that its
production frontend is missing; this is normal when Vite serves the frontend. Set a breakpoint in the health handler in
`Source/Main.cpp` and refresh or wait for a health poll to hit it. Editing a React
component should hot reload the page. Stopping the compound stops both sessions.
Do not start the standalone Vite task while the compound is running.

### Release build and installation

```sh
cmake --preset release &&
cmake --build --preset release &&
cmake --install build/release --prefix "$PWD/build/install" &&
./build/install/bin/scriptorium
```

The default Release build compiles the executable and builds the web target using
npm ci (bootstrapping the lockfile if necessary) in an isolated build-tree copy of Web/. The production assets are staged
at `build/release/share/scriptorium/web/`. Install copies them beside the
executable's installation tree under `share/scriptorium/web/`. For Debug, the
production frontend build is optional: `cmake --build --preset debug --target web`.

Open <http://localhost:8787> for production. Registered frontend routes support
direct navigation and browser history. Unknown API paths return JSON errors;
missing static assets and unknown frontend routes return 404.

### Runtime configuration and local persistence

Normal startup loads the bundled `share/scriptorium/config.toml` (staged next
to the build-tree application too). To select a different file:

```sh
./build/debug/bin/scriptorium --config Development/config.toml
./build/install/bin/scriptorium --config /path/to/user.toml
```

The precedence is built-in defaults, values from the selected TOML file, then
the supported environment overrides below. `--config` selects the file; an
unreadable or malformed file is an error. Storage paths are resolved once
against the process working directory, not the config file's directory. There
is no automatic Debug/Release storage selection.

| TOML setting | Default deployment | Development config |
|---|---|---|
| server.host | 0.0.0.0 | 127.0.0.1 |
| server.port | 8787 | 8787 |
| database.provider | sqlite | sqlite |
| database.path | /Config/scriptorium.db | ./Data/Config/scriptorium.db |
| content_store.provider | filesystem | filesystem |
| content_store.path | /Library | ./Data/Library |
| cache.path | /Cache | ./Data/Cache |

| Environment | Overrides |
|---|---|
| SCRIPTORIUM_HOST | server.host (IPv4/IPv6 listener address) |
| SCRIPTORIUM_PORT | server.port (1–65535) |
| SCRIPTORIUM_WEB_ROOT | server.web_root (defaults to share/scriptorium/web beside the installed config) |

Only SQLite and filesystem content are supported. Required storage directories
are created when absent; insufficient permissions, invalid configuration or
migration failures stop startup rather than switching locations. SQLite uses
one asynchronous Drogon connection, foreign keys, a 5000 ms busy timeout and WAL;
startup verifies these settings and applies embedded migrations before listening.
Use a local filesystem, not a network share, for the SQLite database. Preserve
the database's WAL sidecar if copying a live database; use SQLite-aware backups.

The filesystem stores immutable binary objects at
`<content_store.path>/content/<first-two-hex>/<next-two-hex>/<sha256>`.
Objects are addressed by their SHA-256, not uploaded filenames. Cache is
disposable and separate from the persistent database and binary objects. The
database tracks applied migrations and stores source instances and inference settings. Neither storage
root is exposed through static HTTP.

Debug permits absent web assets and runs API-only for Vite. Release fails
startup if frontend assets are missing. For non-root local runs, use the
development config or a custom local path; the bundled deployment default
requires writable /Config, /Library and /Cache. Authentication is not implemented,
so restrict listener exposure appropriately.

### Native storage tests

```sh
cmake --preset debug
cmake --build --preset debug
ctest --test-dir build/debug --output-on-failure
```

CTest includes configuration, filesystem and SQLite tests using temporary
directories and no production records. Tests cover invalid configuration,
binary content, empty and duplicate content, concurrent puts, symlink rejection,
persistence, migration rollback and foreign key enforcement.

### Docker

From the repository root (requires access to a running Docker daemon):

```sh
./Docker/build.sh                  # scriptorium:latest
./Docker/build.sh scriptorium:test  # optional custom tag
# Or, after configuring a preset:
cmake --build --preset release --target docker-image

# Create host directories and give the runtime UID/GID 10001 write access.
mkdir -p config library cache
sudo chown -R 10001:10001 config library cache
docker run --rm --name scriptorium -p 127.0.0.1:8787:8787 \
  -v "$PWD/config:/Config" -v "$PWD/library:/Library" -v "$PWD/cache:/Cache" \
  scriptorium:latest
# In a separate terminal:
curl -fsS http://127.0.0.1:8787/api/v1/health
docker stop scriptorium           # --rm removes the stopped container
```

The image runs as the unprivileged user UID/GID 10001, with writable /Config,
/Library and /Cache, and uses the compiled assets. No Node/npm, development
server, compiler, external database or inference service is needed at runtime.
The bundled config is installed at /opt/scriptorium/share/scriptorium/config.toml,
outside the mounted directories. To supply your own config, place it in the
mounted config directory and append `--config /Config/custom.toml` to the
docker run command after the image name. Mounted directories must remain
writable by the runtime UID/GID. The equivalent Compose volume mappings are:

```yaml
volumes:
  - ./config:/Config
  - ./library:/Library
  - ./cache:/Cache
```
If port 8787 is busy, change the host mapping to e.g. `127.0.0.1:8788:8787`.

### TASK-001 validation record

The implementation environment was able to build both native configurations
with the pinned vcpkg manifest (Drogon 1.9.13#2). The installed export declares
`Drogon::Drogon` as a static target. Both executable link commands contain only
Drogon and its transitive dependencies; `ldd build/release/bin/scriptorium`
shows only the standard Linux C/C++ runtime libraries.

The system vcpkg checkout was read-only in the sandbox; validation used a
writable temporary copy of the same revision and its existing download cache.
The Release manifest install was seeded with the Debug manifest's package tree,
which contains both Debug and Release libraries. Commands exercised:

- `cmake --preset debug`, then `cmake --build --preset debug --target scriptorium`: passed
  (explicit toolchain path override for the temporary vcpkg checkout).
- `cmake --preset release`, then `cmake --build --preset release --target scriptorium`: passed.
- Debug startup: correctly logged that web assets were absent, then failed to
  create its socket with `Operation not permitted (errno=1)`; curl could not connect.
- Release startup without web assets: failed clearly with exit status 1.
- Invalid port values (`abc` and `65536`): rejected with exit status 1.
- `npm install --package-lock-only`: failed with `EAI_AGAIN registry.npmjs.org`;
  offline `npm ci` failed because the lockfile is absent. No synthetic lockfile
  was created. Frontend build, browser navigation, live health status and HMR
  remain untested.
- Default Release build and install: failed because the frontend lockfile and
  corresponding assets are absent.
- GDB found the `Scriptorium::Run` breakpoint, but executing the program under
  GDB failed with `ptrace: Operation not permitted`. VS Code compound startup
  and actual breakpoint execution remain untested.
- `./Docker/build.sh`: failed with permission denied connecting to
  `unix:///var/run/docker.sock`. Image and container checks remain untested.
- JSON configuration parse and `bash -n Docker/build.sh`: passed.

Follow-up: the VS Code install task and CMake web target now invoke
`Web/EnsureLock.cmake` before attempting npm ci. A fresh test configuration
confirmed that the web target attempts lockfile generation and reports the npm
registry error directly, and that installation rejects missing frontend assets
before copying the executable. The sandbox still cannot resolve the npm
registry, so generation and the complete frontend launch require a
network-enabled terminal.

### TASK-002 validation record

- Debug: `cmake --preset debug -DCMAKE_TOOLCHAIN_FILE=<writable-vcpkg>/scripts/buildsystems/vcpkg.cmake`.
  Failed during manifest installation: the pinned SQLite 3.53.4#2 source
  archive (`https://sqlite.org/2026/sqlite-autoconf-3530400.tar.gz`) could not
  be downloaded (curl error 6, DNS resolution unavailable).
- Release: the same command with `--preset release -B build/task002-release-check`
  failed on the same SQLite source download. The existing Release dependency
  tree was preserved. No alternative dependency source or native build system
  was selected.
- Native syntax check: `g++ -std=c++20 -Wall -Wextra -fsyntax-only` (with the
  existing pinned Drogon headers, cached spdlog/fmt headers and available TOML
  headers) passed for all new C++ implementation and test sources.
- Content store: compiled and ran the actual ContentStoreTests with cached
  pinned OpenSSL 3.6.5, spdlog 1.17.0 and fmt 12.2.0 libraries; passed binary,
  empty and duplicate content, restart, missing/malformed IDs, deletion,
  concurrent independent stores, corruption, symlink rejection and temporary
  cleanup tests.
- Configuration: compiled and ran ConfigurationTests as an isolated diagnostic
  with the system TOML 3.5.1 headers and cached pinned spdlog/fmt; passed default
  and development paths, overrides and malformed configuration tests. The
  application manifest continues to require pinned TOML 3.4.0; this diagnostic
  is not a substitute for validating that build.
- Frontend: `cd Web && npm run build -- --outDir /tmp/scriptorium-task2-web --emptyOutDir`
  passed with existing installed npm dependencies.
- SQLite runtime and CTest through the native presets remain untested because
  the required manifest dependencies could not be installed. Accordingly the
  migration/transaction, native server, full-stack GDB and health checks remain
  unverified for TASK-002. Docker daemon access is denied, so image and volume
  recreation tests are also unverified. No root-level application data was
  initialized during these tests.

### TASK-006 validation record

- Debug and Release builds used the pinned vcpkg dependencies in
  `build/task004-debug` and `build/task003-release`. Standard libcurl and
  the existing frontend built successfully.
- `ctest --test-dir build/task004-debug --output-on-failure` and the equivalent
  Release command passed all seven entries, including the previous expected
  grouping failure.
- `build/task004-debug/Tests/scriptorium_test_Retrieval loopback` passed against
  an isolated local HTTP fixture, covering binary bytes, repeated headers,
  POST, denial handling, same-origin redirect and size/request limits.
- Loopback API checks passed retriever listing, persisted source selection,
  access-method defaults, blocked discovery, health and frontend routing.
  GDB breakpoint, Vite proxy and `bash Development/ollama-dev.sh --check`
  passed. The VS Code compound itself was not launched.
- Docker build was blocked by daemon socket permissions. cURL Impersonate
  integration was subsequently completed using the pinned CMake source build
  and private helper described above. The official API token lifecycle still uses external
  provisioning, and the Web parser is validated only with synthetic markup.
  Live HFY and Royal Road discovery were not attempted without approval.

### Completed cURL Impersonate validation

The pinned source build and private helper passed Debug and Release builds.
Both configurations passed all eight CTest entries, including
`RetrievalBothBackends`, which runs both actual implementations concurrently
against controlled HTTP fixtures. Coverage includes binary responses, repeated
headers, POST, redirects, error status mappings, Retry-After, response and
request limits, active cancellation, deadlines, and shared domain concurrency.

The `SCRIPTORIUM_CURL_IMPERSONATE=OFF` build passed its seven tests. Installed
Release tests passed using the installed helper and its relative runtime library
path. The Docker image `scriptorium:curl-impersonate-check` built successfully;
its packaged helper performed a real controlled HTTP request. Live provider
requests were outside this verification.

### TASK-008 validation record

- Native Debug and Release builds and all nine CTest entries passed in
  each configuration, including both cURL retrievers, the CEF browser,
  synthetic search-to-publication verification and the capability/readiness
  checks. Additional real Chromium fixtures passed in both configurations
  for delayed empty results, continuing DOM mutation, long-lived background
  requests and concurrent retrieval exclusion.
- The source settings API was checked using a temporary database. The selected
  retriever persisted, incompatible Reddit API selection was rejected, and
  provider readiness settings could not be overridden by the client.
- The frontend production build and four publication display tests passed.
- The authorized live Public Web search used the saved r/HFY Chromium source
  and the Searching-enabled local Ollama model. Model readiness passed, but
  Reddit returned a verification interstitial before any publication was found.
  No live story was verified.
- The Docker image `scriptorium:task008-verified` built and passed the runtime
  health, non-root user, retriever availability, and CEF packaging checks.
  Docker's default policy blocks Chromium namespace creation; Chromium is
  reported unavailable in that environment.
- The Debug GDB entry breakpoint, native Vite proxy and the existing Ollama
  launcher with a synthetic real-model tool round trip all passed. Both VS
  Code launch definitions remain present. The IDE compound launcher itself
  was not exercised.

### Native Chromium networking validation

Chromium's CEF executable now performs its own HTTP(S) requests, navigation,
response filtering and TLS connection handling. A private TCP relay limits
outbound connections to the validated source origin. The server retains the
main document's response metadata and bytes separately from its rendered DOM.
When a provider supplies an inspection callback, the complete main document is
held before it is delivered to the renderer until that inspection succeeds.
The browser uses its native navigation headers; provider requests may specify
an Accept header.

Both native configurations passed all nine CTest entries. The Chromium
fixture verifies native navigation headers, private destination rejection,
cross-origin blocking, asynchronous same-origin scripts and data, main-frame
navigation, HTTP denial, readiness, cancellation, deadlines, and rejection
of a verification document before its script executes. An opt-in public
HTTPS request to example.com rendered successfully using the CEF native TLS
stack in both native configurations. A subsequent authorized live r/HFY search through native Chromium for
Wearing Power Armor to Magic School returned HTTP 200 with a verification
challenge (8410 bytes). The configured local Ollama model was ready, but no
publication was discovered and no story was verified.

The `scriptorium:native-chromium-final` production image built and passed
the health, non-root runtime, and bundled CEF dependency checks. Default
Docker namespace restrictions continue to make Chromium unavailable there.

### TASK-010 validation

Both native configurations passed all nine CTest entries, including migration,
real controlled Chromium and independent HTTP retrieval, mock Devvit search,
publication body retrieval and fake inference. The companion's `npm test`
(four tests), `npm run test:types`, `npm run lint` and `npm run build` passed.
Frontend build and four publication-display tests passed. A disposable native
API verified the three access modes, offline blocking, required token,
replacement, redaction and restart persistence. The GDB entry breakpoint,
Vite health/API proxy and local Ollama model readiness also passed. The
`scriptorium:task010` production image built, served the frontend, health and
access descriptors, and verified the non-root user and packaged CEF/cURL
libraries. Default Docker namespace restrictions still report Chromium as
unavailable. No companion npm installation is required by the Docker image.

### TASK-011 Devvit discovery

The companion now uses bounded text and author-listing strategies with exact
and loose title policies, publication-date filters, ranked post metadata and
strategy diagnostics. The live playtest discovered installment 198 through the
title-plus-author search and retrieved 34,193 body bytes. Author-only discovery
also succeeded. Title-only discovery for the series remains unresolved, while
an unrelated HFY title-only control and an exact installment query succeeded.
See the [live matrix and search contract](Integrations/Reddit/Devvit/scriptoriumbot/README.md).

The companion passed eight tests, typecheck, lint and build. Native Debug and
Release each passed all nine CTest entries, including the mocked Devvit pipeline.

### TASK-012 validation

- Debug used the pinned vcpkg manifest with Chromium and cURL Impersonate
  disabled. Release used both retrievers and the pinned official CEF binaries.
  `cmake --build build/task012-debug` and `cmake --build build/task012-release`
  passed. `ctest --test-dir build/task012-debug --output-on-failure` passed
  eight tests. The equivalent Release command passed ten, including
  `RetrievalBothBackends`, `RetrievalChromium` and `Catalog`.
- The production Vite build, TypeScript check and
  `node --test Web/tests/publicationDisplay.test.mjs` passed. The fixture
  browser test passed at desktop and mobile widths. It covered search-to-import
  navigation, preview cancellation and dismissal, confirmation, duplicate
  imports, adding an indexed story, the inspector and all four tabs, series
  connections, and stable IDs after restarting the fixture server.
- To reproduce the browser checks, run
  `node Web/tests/catalog.browser.mjs build/task012-debug/Tests/scriptorium_test_Catalog build/task012-release/share/scriptorium/web`.
  The test uses Node 22.13 or later and Playwright Chromium. Set
  `PLAYWRIGHT_MODULE` to Playwright's `index.mjs` if installed outside the repo.
  The fixture server binds to loopback and uses a disposable database.
- Live AO3 acceptance reached the production import endpoint from the actual
  frontend using the supplied chapter URL and an enabled standard cURL
  configuration. Retrieval returned HTTP 429 with `rate_limited` before a
  metadata preview. The temporary library stayed empty. Live metadata,
  confirmation and restart were blocked by the rate limit.
- `bash -n Docker/build.sh` passed. Docker runtime validation was blocked
  by permission to access the daemon socket.

### TASK-013 validation

- Built the Debug and Release configurations with the pinned vcpkg manifest.
  `ctest --test-dir build/task012-debug --output-on-failure` passed eight tests.
  The equivalent Release command passed ten. Also ran
  `build/task012-debug/Tests/scriptorium_test_Retrieval loopback` for the
  explicit standard cURL redirect and retry cases.
- Ran the Vite production build and
  `node --test Web/tests/publicationDisplay.test.mjs`. Playwright verified
  switching transports, preserving settings after restart and rejected settings,
  along with the AO3 fixture's insufficient-budget error and a successful
  confirmation and reimport. The source settings test is
  `node Web/tests/sourceSettings.browser.mjs build/task012-release/bin/scriptorium build/task012-release/share/scriptorium/web`.
  The browser test setup is the same as for TASK-012.
- Live acceptance used the original chapter URL through the frontend after
  saving standard cURL options in the source editor. The robots policy returned
  HTTP 200. The canonical work request timed out without an upstream HTTP
  status, and the application returned HTTP 504 with `timeout`. The earlier
  HTTP 302 destination could not be determined. The temporary library stayed empty.
- `bash -n Docker/build.sh` passed. Docker daemon access was denied.

### Shared robots policy and Chromium accounting validation

`ctest --test-dir build/task012-debug --output-on-failure` passed eight tests,
and the equivalent Release command passed ten. The controlled Chromium
fixture checks a real HTTP 403 with one admitted request, local zero-budget
failure with no upstream status, and blocked redirect targets. The
`Web/tests/catalog.browser.mjs` fixture passed at desktop and mobile widths.

After these fixtures passed, the live AO3 chapter-link analysis used Chromium
for the work page and standard cURL for robots.txt. The robots policy returned
HTTP 200 in one request. The work page returned HTTP 403, reported as
`access_denied`. The temporary library remained empty. The original historical
robots.txt 403 cannot be attributed conclusively from its old diagnostics.

### Source persistence and chapter URL validation

The source settings browser fixture covers all six common retrieval options,
both cURL-specific connection timeouts, partial transport updates, invalid
save feedback, and restart persistence. The catalog and controlled native
HTTP fixtures verify a direct chapter retrieval using one request, with the
canonical parent work retained as publication identity and no parent HTTP
request. Chromium tests check insufficient and sufficient logical budgets,
configured redirect limits, and the one-request isolated navigation cap.
All verification used disposable databases and controlled local server
fixtures. Live AO3 testing is paused.
