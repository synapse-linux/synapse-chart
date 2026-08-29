# JSON contracts

All schemas use exact major matching.

## `synapse.chart.inspect/v1`

Read-only model/view inventory. `kind=c4` retains aggregate C4 counts, counts by
C4 view kind and bounded view summaries. `kind=knowledge-graph` exposes the
global view plus note, edge and unresolved counts. Consumers branch on `kind`
and reject unknown families.

## `synapse.chart.build/v1`

Receipt for an atomically published data-only `.synchart` bundle. Includes
artifact kind, bytes, SHA-256 and view count; it does not echo the output path.

## `synapse.chart.view/v1`

Receipt confirming that a content-addressed private runtime artifact was opened
through the desktop handler. Includes view, bytes, SHA-256 and `opened`; it does
not disclose the private runtime path. This schema belongs to the optional HTML
`view` command, not the native terminal interface.

## Native `tui`

`tui` is an interactive presentation command and emits no machine-readable
receipt while curses owns the terminal. It loads the same exact-major model and
bundle contracts as every other command, rejects a non-terminal invocation and
performs no mutation or subprocess launch.

## `synapse.chart.export/v1`

Receipt for SVG or interactive-HTML publication. Includes chart-family `kind`,
artifact, view, bytes and SHA-256; it does not echo the output path. A knowledge
graph owns exactly the `global` view and rejects a C4 `--view` selector.

## Consumed `synapse.knowledge.graph/v1`

A separately owned, exact-major knowledge-domain graph. Synapse Chart validates
its source hash, sorted bounded note IDs, source hashes, aliases/tags, sorted
resolved edges, counts and endpoint integrity before mapping it to a scene.
Malformed, dangling, duplicate, traversing or inconsistent graphs fail closed.
It is never reinterpreted as C4.

## Internal `synapse.chart.scene/v1`

Non-authoritative presentation data embedded in the knowledge interactive HTML:
bounded nodes, semantic styles, coordinates and edges. It contains no absolute
vault root, source prose, executable callbacks or document-provided code.

## `synapse.chart.bundle/v1`

Manifest stored as `manifest.json` in `.synchart`. Alpha 1 permits exactly one
additional member, `model.json`, with schema `synapse.chart.model/v1` and kind
`c4`. `modelSha256` binds the normalized model bytes. Bundles contain no
executable assets.

## `synapse.chart.model/v1`

Normalized C4 model containing bounded elements, relationships and typed views.
Element IDs and relationship endpoints are validated globally. Views may only
reference existing IDs. Unknown element/view kinds fail closed.
