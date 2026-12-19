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
- Inference: optional external inference server accessed by the C++ backend over HTTP. OpenAI-compatible APIs and Ollama are the first planned integrations; llama-server is an example of a compatible external deployment. No mandatory llama.cpp, model weights or Python dependency in the application.
- Frontend: React, TypeScript, Vite and Mantine.
- Development: VS Code, CMake Tools, GDB and Vite development server.
- Distribution: Linux Docker image with the compiled backend and production frontend served from the same origin.

## Inference deployment

Scriptorium is an inference client, not an inference engine by default. Users may connect to a server running on the same host, in another Docker container, or remotely. This allows multiple applications and hosted workspaces to reuse the same models and CPU/GPU resources rather than loading duplicate models in each application container.

- External providers are configured by endpoint, model and optional credentials. Inference remains disabled until explicitly configured; all deterministic features work without it.
- A later milestone will introduce an inference provider interface and task queue, starting with OpenAI-compatible HTTP endpoints (e.g. llama-server) and optionally a dedicated Ollama provider.
- Validate schema-constrained results, preserve original story content, apply request timeouts and resource limits, and isolate workspace credentials. External services must not be assumed to be trustworthy or available.
- Deploy inference independently: no inference container, GPU, model download or inference service is required to start Scriptorium. Optional Compose examples may show separate service deployment later.
- Embedded llama.cpp could be offered as a future opt-in build feature if useful, but it is not required and is not part of the first milestone.

## Initial scope

The first milestone is strictly a runnable application foundation: a minimal Drogon executable, a mostly empty Mantine sidebar with routed tabs, a health endpoint and a frontend-to-backend connectivity check. CMake coordinates builds, vcpkg installs native dependencies, and a compound VS Code launch starts both processes. A Docker image serves the production frontend directly through Drogon.

TASK-002 extends this foundation with typed configuration, SQLite migrations and a filesystem content store. No catalog, authentication, scraping, AI inference, permissions or reader features are implemented. Do not include llama.cpp or other inference dependencies in the default build.

See AGENTS.md for engineering conventions and TASK-001.md for the initial implementation brief.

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

The frontend requires a package lockfile. If it is absent, the VS Code frontend
dependency task and CMake web target now bootstrap it automatically using npm.
The first resolution requires network access to the npm registry. You may also
generate it manually from the repository root:

```sh
npm --prefix Web install --package-lock-only
```

Commit the generated `Web/package-lock.json`. Subsequent builds use `npm ci` (not
`npm install`) for repeatable installations.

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
The compound configures/builds the Debug executable once, installs web dependencies
using npm ci (generating the lockfile first if missing), and runs the backend
under GDB and Vite in separate debug sessions. GDB passes --config Development/config.toml and uses the repository root as its cwd.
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

Open <http://localhost:8787> for production. The four frontend routes support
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
disposable and separate from persistent database and binary objects. The only
database schema is the versioned migration bookkeeping table; feature schemas
are not yet implemented. Neither storage root is exposed through static HTTP.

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
