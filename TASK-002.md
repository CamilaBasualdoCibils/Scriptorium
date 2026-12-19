# TASK-002 — Configuration and local persistence

Implement only the persistence foundation for Scriptorium: typed TOML
configuration, local SQLite through Drogon's SQLite client, filesystem content
storage and separate disposable cache. Use spdlog for C++ logging.

- Ship deployment config.toml with /Config/scriptorium.db, /Library and /Cache,
  and Development/config.toml with ./Data/Config/scriptorium.db, ./Data/Library
  and ./Data/Cache. Load --config or the bundled default; environment server
  and web-root values override TOML; resolve relative paths from cwd.
- Initialize and verify SQLite foreign keys, busy timeout and WAL. Apply
  embedded versioned transactional migrations before HTTP starts, retain
  existing records, fail on errors and keep only migration bookkeeping.
- Provide IContentStore and FilesystemContentStore: SHA-256 opaque IDs, sharded
  immutable bytes, atomic concurrent publication, distinct missing/I/O errors,
  symlink and traversal rejection. No public content endpoints.
- Use the pinned vcpkg manifest with Drogon SQLite, tomlplusplus, spdlog and
  OpenSSL. No additional storage providers or inference runtime.
- GDB selects Development/config.toml from the repository root. Ignore Data/
  and keep it out of Docker. Install the bundled config outside mounted
  mutable directories. Docker runs non-root with writable /Config, /Library
  and /Cache.
- Add CTest coverage for configuration validation, filesystem operations and
  concurrent writes, SQLite persistence, transactional rollback, foreign keys
  and migration idempotency. Verify Debug/Release and Docker where possible
  and report blockers.

No catalog, chapter, account, acquisition, authorization or inference features,
Postgres, S3, Redis, SQLite BLOB content provider, reader or settings UI.
