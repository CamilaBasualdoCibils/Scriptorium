#!/usr/bin/env bash
set -u

export OLLAMA_HOST=127.0.0.1:11434
endpoint=http://127.0.0.1:11434
model=qwen3:4b-instruct
child=
idle=
cleanup() {
    if [[ -n "$idle" ]]; then kill "$idle" 2>/dev/null || true; fi
    if [[ -n "$child" ]]; then
        kill "$child" 2>/dev/null || true
        wait "$child" 2>/dev/null || true
    fi
}
trap cleanup EXIT
trap 'exit 0' INT TERM

idle_until_stopped() {
    if [[ ${1:-} == --check ]]; then return; fi
    while true; do
        sleep 60 &
        idle=$!
        wait "$idle"
    done
}

tags() { curl -fsS --noproxy '*' --max-time 1 "$endpoint/api/tags" 2>/dev/null; }
if ! command -v curl >/dev/null || ! command -v node >/dev/null; then
    echo "Optional Ollama needs curl and Node.js to check readiness."
    idle_until_stopped "$@"
    exit 0
fi
if ! listing=$(tags); then
    if ! command -v ollama >/dev/null; then
        echo "Optional Ollama is unavailable. Install Ollama to use inference discovery."
        idle_until_stopped "$@"
        exit 0
    fi
    ollama serve &
    child=$!
    for attempt in {1..15}; do
        if listing=$(tags); then break; fi
        if ! kill -0 "$child" 2>/dev/null; then break; fi
        sleep 1
    done
    if [[ -z "$listing" ]]; then
        echo "Ollama did not become ready at $endpoint. Check the port and server output."
        idle_until_stopped "$@"
        exit 0
    fi
else
    echo "Using existing Ollama at $endpoint."
fi
if ! node -e '
    try {
        const models = JSON.parse(process.argv[1]).models;
        process.exit(Array.isArray(models) && models.some(model => model.name === process.argv[2]) ? 0 : 1);
    } catch { process.exit(1); }
' "$listing" "$model"; then
    echo "Optional model is missing. Install it once with: ollama pull $model"
else
    echo "Ollama is ready at $endpoint with $model."
fi
if [[ -n "$child" && ${1:-} != --check ]]; then wait "$child"; fi
idle_until_stopped "$@"
