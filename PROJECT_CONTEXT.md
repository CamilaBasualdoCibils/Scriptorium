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
stability, and required markup under one deadline. Reddit Public Web story
verification retrieves one discovered post, verifies its identity, and limits
the model to citing observed body blocks. Fixtures verify this pipeline.
The authorized live r/HFY search stopped at Reddit verification before
returning a publication.
