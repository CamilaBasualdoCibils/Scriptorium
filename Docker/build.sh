#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
TAG="${1:-scriptorium:latest}"
docker build --file "$ROOT/Docker/Dockerfile" --tag "$TAG" "$ROOT"
