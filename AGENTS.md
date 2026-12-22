# Scriptorium — Agent instructions

## Project direction

Read README.md before implementing a task. Scriptorium is a modular, self-hostable, multi-user library manager and reading server for web fiction and traditional ebooks. Develop incrementally. Implement only the currently requested milestone; do not prematurely implement future features.

## Technology and dependencies

- Use C++20 for backend code and Drogon for HTTP handling and static frontend serving.
- Use CMake for native compilation, build and install orchestration. Maintain a root CMakeLists.txt and CMakePresets.json.
- Use vcpkg manifest mode for C++ dependencies, with a checked-in vcpkg.json and a real, immutable builtin-baseline. Use the vcpkg CMake toolchain from VCPKG_ROOT. Pin the vcpkg revision used for Docker and CI to the same baseline.
- Use spdlog in new and changed backend code to record meaningful operation lifecycle events. Log significant starts and outcomes at info, decision points at debug, granular steps at trace, recoverable operational failures at warning, and internal failures at error.
- Default first-party logs to trace in Debug and info in Release. Send Drogon and Trantor logs to the spdlog sink at info level to keep framework HTTP traces out of the output.
- Log fixed stage names, safe identifiers, counts, timings, and status codes. Retrieval logs include the HTTP method and actual origin and path, with queries redacted. Exclude request or response bodies, publication prose, credentials, session and preview handles, URL credentials and query values, and raw challenge or browser interaction data.
- Include Drogon with SQLite support, tomlplusplus for typed configuration, and OpenSSL for SHA-256 as native dependencies. Do not include llama.cpp or other inference runtimes by default; inference will use an optional external HTTP service. Check the package's exported CMake targets against the pinned port; use find_package and target_link_libraries rather than assuming target names.
- Keep standard native dependencies in vcpkg. The user-authorized curl-impersonate exception uses a pinned ExternalProject build and a private helper process. Do not use vendored native source trees or Python environments to replace vcpkg. If a required port is unavailable, report the blocker before choosing an alternative.
- Use React, TypeScript, Vite and Mantine on the frontend. npm is the JavaScript dependency manager; commit package-lock.json and use npm ci for reproducible builds.
- Do not introduce other UI libraries, state frameworks or backend dependencies unless a task needs them.

## Code organization

- Source/ contains C++ code; Web/ contains the frontend; Docker/ contains container build support; Tests/ contains tests when needed.
- Use the Scriptorium namespace for first-party C++ types. Use PascalCase for public types and public functions, descriptive names, and consistent formatting. Prefer RAII, value semantics, smart pointers where ownership requires them and explicit lifetimes.
- Organize functionality behind small, clear interfaces when it actually exists. Keep HTTP transport and domain logic distinct. Avoid speculative frameworks and empty interfaces.
- Use asynchronous/nonblocking HTTP handling where appropriate. Never run long inference, acquisition or file-conversion jobs on an HTTP event-loop thread.
- Keep frontend behavior in typed React components. Use Mantine AppShell for shared application navigation; keep feature pages modular. Avoid unnecessary boilerplate, fake data and nonfunctional controls.
- Use relative API paths in the browser. In development, proxy /api to Drogon through Vite; in production, serve the frontend and API from Drogon on the same origin.
- Preserve explicit error responses on API routes; never return the SPA index for unhandled API requests.
- Never commit, create branches, etc, only the developer controls the repository.

## Configuration and storage

- Load the bundled config.toml or a user-selected TOML file via --config; resolve relative storage paths against the process working directory. Preserve documented server/web-root environment overrides.
- The default deployment uses a local SQLite database at /Config/scriptorium.db, immutable filesystem objects under /Library/content, and disposable /Cache. GDB explicitly selects Development/config.toml and uses the repository root as its working directory; mutable development data stays under ignored Data/.
- Keep SQL and versioned migrations in the persistence layer. Use Drogon’s SQLite client, enable and verify foreign keys, busy timeout and WAL, and complete migrations before starting HTTP. Never replace a database after a migration failure.
- Store binary content under SHA-256 IDs, never user-supplied names or paths. Reject malformed IDs, symlinks and unexpected file types; publish completed objects atomically. Do not expose the storage root through static HTTP serving.
- Keep cache disposable and separate from persistent data. No additional storage backend until requested.

## Settings

**Retrievers retrieve. Content providers define what to retrieve, when it is ready, and how to interpret it. Retrievers must never contain platform-specific implementations.**

- Keep one configured provider per publishing platform. The provider owns URL recognition, connection and retrieval settings, and analysis of known publications. Keep declared capabilities separate from runtime readiness.
- Discovery sources own search implementations, scope, enabled state, and search-specific limits and inference choices. Each source references a configured provider. Store Reddit subreddits and flair only in discovery sources.
- Send selected discovery URLs through the same provider analysis and confirmation flow as manually submitted URLs. Persist only confirmed normalized data in the catalog. Preserve competing legacy provider settings and require a user choice when they disagree.

- Use the shared settings save and navigation warning UI on settings pages. Inference settings store external server configurations. The enabled flag is a preference and does not establish connectivity.

- Reddit discovery uses Offline, API Access or Devvit Bot. Offline and migrated legacy Public Web sources issue no live requests. API Access retains its authorized credentials; Devvit Bot uses only standard cURL and an approved HTTPS installation endpoint with a managed token. Live discovery requires one explicit Searching permission on an eligible loopback Ollama provider. Keep model tools scoped to previously observed post metadata. Do not request Reddit prose or comments for discovery. Obtain publication bodies only for explicitly scoped, permitted story verification. Cross-provider title and author matching is provisional.

- Keep access method requirements in the provider descriptor. Match the required capabilities as a subset of advertised retriever capabilities before saving or running a search. Display all matching retrievers, including unavailable matches as disabled options. Keep page readiness rules out of user-editable settings. All retrievers must be source-independent; providers own selectors and document classification.
- Source network requests use the selected retriever through the discovery coordinator. Preserve typed failures, credential separation, and authorization requirements across access methods.
- Classify platform verification pages in the source parser and surface a typed per-source failure. Never include raw challenge HTML or token values in diagnostics.

- Keep common retrieval limits separate from per-transport overrides. Preserve dormant transport settings when switching retrievers. Apply compatible source overrides within the provider's constraints and the remaining operation budget.
- Use the shared RobotsPolicyService for robots.txt retrieval and caching wherever a provider requires a robots policy. It uses a lightweight standard HTTP client independent of page-retriever selection. Evaluate rules for the actual identifying crawler product token and fail closed on policy retrieval errors.
- Enforce redirect scope before sending each hop. Keep redirect, retry, and actual HTTP request accounting separate. Coordinate pacing and backoff across jobs targeting the same platform. Keep upstream HTTP status distinct from typed local failures.

## Metadata catalog

- Keep StoryID and PublicationID strongly typed and independent using the pinned Boost.UUID port. Identify external publications by provider and canonical external ID independently of source instances.
- Keep AO3 URL import metadata-only. Use the enabled AO3 source with a compatible retriever, honor robots and access requirements, and commit only a validated, session-bound preview after explicit confirmation. Preserve canonical links, attribution and unknown metadata. Keep publication identity separate from the requested URL, and retrieve a valid submitted AO3 chapter path directly. Never use URL parameters to bypass gates.
- Keep local catalog search independent of remote discovery and inference. Attach default local library membership to a StoryID. Do not persist incidental chapter bodies or infer work-to-work relationships from character tags or series order.

## Future boundaries (do not implement until requested)

- Keep user-specific reading state separate from story identity and library membership. Do not assume that every catalog entry has local content.
- Use work/chapter relationships and revision identities without imposing a single linear reading order.
- Separate source providers, indexers, download clients, inference providers and import/export providers.
- Treat source text and model output as untrusted data; sanitize content, validate structured inference responses and never silently rewrite the author's prose.
- Make inference optional, including on CPU-only installations. Do not download model weights or initialize a model at application startup without an explicit requirement.
- Design authorization around workspace membership and scoped access. Never expose credentials, private content or personal reading data across workspaces. Do not add hidden ad-impression generation or bypass website access controls.

## Build, testing and delivery

- Build from the repository root using CMake presets. Support native Debug and Release builds. Keep generated files out of the source tree.
- Keep development workflows and container paths documented and synchronized with the actual CMake targets.
- Do not hardcode user-specific paths, passwords or tokens.
- Validate actual behavior before declaring a task complete. Report commands, results and any unverified steps or blockers; never claim a build or health check ran if it did not.
- Keep changes scoped, readable and easy to extend. Do not rewrite unrelated files.

- Keep story verification scoped to a discovered publication. Validate evidence against actual retrieved body blocks and report only identity, classification, and length in diagnostics.
- Use the pinned official CEF binaries for Chromium. Use CEF native networking for Chromium, keep browser network access isolated, and preserve raw HTTP metadata and body separately from the DOM. Keep Chromium’s renderer sandbox enabled.

- Human interactions are operation-scoped, owner-scoped, bounded and ephemeral. Only the owning operation may validate completion. Retain the original isolated browser for authorized human input and preserve network scope and sandbox restrictions. Never automate challenges or expose raw browser control, cookies, input or frames in logs. Keep inference workers available during human waits.

- Keep the Devvit companion read-only, scoped to approved public data, and independently built. Devvit handles SDK and managed-token authentication; Scriptorium owns inference, story identification and result grouping. Never persist companion publication prose or log tokens or raw content.
