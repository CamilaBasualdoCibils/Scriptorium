# TASK-001 — Initialize Scriptorium

## Objective

Create a minimal runnable C++20 Drogon backend, React/TypeScript Mantine frontend,
vcpkg dependencies, CMake builds, VS Code debugging and a Docker build pipeline.
The default inference architecture is a separately deployed optional service;
do not implement integration in this milestone.

## Requirements

- Root CMake project and Ninja debug/release presets in build/debug and build/release.
  Use vcpkg manifest mode via VCPKG_ROOT with an immutable tested baseline shared
  with Docker. Declare only Drogon and necessary dependencies; link its actual
  exported CMake target. No llama.cpp, inference runtime, GPU or models.
- Native executable target scriptorium. CMake web target runs npm ci and Vite
  production build, staging in the build tree. Release default build and install
  include bin/scriptorium and share/scriptorium/web; Debug can build native alone.
  docker-image is an explicit non-default target.
- Drogon listens on configurable SCRIPTORIUM_HOST (127.0.0.1), SCRIPTORIUM_PORT
  (8787), serves exactly one API GET /api/v1/health returning HTTP 200 and JSON
  {"status":"ok","service":"scriptorium"}. Static root uses SCRIPTORIUM_WEB_ROOT.
  Serve production assets and SPA frontend deep links; unknown API and missing
  assets remain errors. Debug allows missing frontend, Release fails clearly.
- Vite React/TypeScript with Mantine core/hooks, npm package-lock.json and npm ci.
  MantineProvider/AppShell, responsive accessible navigation, routed Dashboard,
  Library, Activity, Settings placeholders, active tab and browser history.
  Dashboard title and real Connected/Disconnected status. Dev server strictly
  127.0.0.1:5173, proxies /api to 127.0.0.1:8787; relative API requests.
- VS Code tasks for Debug configure/build and frontend dependency installation
  and Vite. cppdbg GDB backend configuration uses actual Debug executable;
  JavaScript debug terminal runs Vite. Compound Scriptorium: Full Stack stops
  both processes, no duplicate builds or dev servers, no automatic browser.
- Multi-stage Docker build using pinned vcpkg and Release preset, lean Debian
  runtime, only executable/assets/needed libraries, non-root, port 8787,
  host 0.0.0.0, no Node/compiler/Vite/inference. Executable Docker/build.sh
  resolves repository root relative to itself and supports optional image tag.
- README documents setup, build, launch, environment variables, Docker and test
  commands. Update AGENTS.md only for actual convention changes.

## Acceptance criteria

1. Debug and Release configure/build with the vcpkg manifest.
2. Debug listener and exact health JSON via curl.
3. Vite browser shows sidebar and Connected; error when backend unavailable.
4. All four placeholder tabs navigable.
5. VS Code compound starts GDB and Vite; C++ breakpoint and frontend hot reload.
6. Release install includes executable and assets; serves dashboard, static
   assets, deep link; unknown API remains error.
7. Docker/build.sh builds image; non-root container serves health and frontend.
8. No mandatory inference runtime/models in manifest, links or image; startup
   independent of inference service.
9. README setup/build/run instructions; report unexercised criteria and exact
   blockers.

## Non-goals

No accounts, authorization, database, catalog/work/chapter model, scraping,
source adapters, acquisition queue, external download clients, inference
providers/configuration/model management, reader, artwork search or production
hosting infrastructure.
