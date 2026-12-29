<!-- SPDX-License-Identifier: MIT -->
# Synapse Chart

[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
[![Version](https://img.shields.io/badge/version-0.1.0--alpha.1-orange)](CHANGELOG.md)
[![Language: C17](https://img.shields.io/badge/language-C17-informational)](Makefile)

Console-first, first-party C17 chart compiler and renderer for Synapse. It
imports Structurizr workspace JSON or a safe, data-only Structurizr DSL profile,
compiles deterministic non-executable `.synchart` bundles, renders separately
typed `synapse.knowledge.graph/v1` graphs, and outputs static SVG, offline
interactive HTML, or a browser-independent `ncursesw` terminal view—without a
JVM, PlantUML, or bundled fonts and icon packs. Synapse Chart is C4-compatible
and Structurizr workspace compatible (safe profile); it is **not** the official
Structurizr renderer.

## Features

- **JVM-free C4 compilation** — validates bounded Structurizr `workspace.json`,
  normalized `synapse.chart.model/v1`, and safe-profile `.dsl` inputs while
  rejecting `!include`, `!script`, plugins, macros, and external resolution.
- **Non-executable `.synchart` bundles** — writes deterministic uncompressed ZIP
  archives containing only `manifest.json` (`synapse.chart.bundle/v1`) and
  `model.json` (`synapse.chart.model/v1`) bound by `modelSha256`.
- **Typed Knowledge Graph adapter** — validates exact-major
  `synapse.knowledge.graph/v1` inputs into the downstream `sc_scene` layer using
  a deterministic bounded sunflower force layout (≤ 512 notes) with a grid
  fallback (> 512 notes).
- **Browser-independent `ncursesw` TUI** — native C terminal viewer with view
  switching, canvas panning, search, details, relationship highlighting, dynamic
  steps, and scoped drill-down; deterministic `en_US` under every session locale.
- **Escaped SVG & offline interactive HTML** — atomically publishes (no
  overwrite) XML-escaped static SVG and single-file CSP-locked offline HTML
  rendering model text strictly via DOM `textContent`.
- **Desktop MIME & CLI contracts** — registers `application/vnd.synapse.chart`
  (`*.synchart`) to launch `synapse-chart tui` via `foot`, alongside stable text
  and versioned JSON CLI receipts (`synapse.chart.*/v1`).
- **Explicit Alpha 1 scope** — does not claim complete Structurizr DSL, style,
  or automatic-layout parity, PNG/PDF/Sixel export, Knowledge `.synchart`
  bundling, or source editing (`0.1.0-alpha.1` on `develop`, not yet merged to
  `main`).

## Quick Start

### Prerequisites

- C17 compiler (`cc`), `make`, and `pkg-config`
- Released MIT `libsynapse-core` (`synapse-core` via `pkg-config`, or staged via
  `CORE_ROOT=<prefix>`)
- System libraries: `json-c`, `libarchive`, OpenSSL `libcrypto`, `ncursesw`,
  and `libm`

### Build & Test

```sh
make
make test
```

### Basic Usage

```sh
# Inspect a Structurizr DSL or workspace.json
synapse-chart inspect tests/fixtures/workspace.dsl --format json

# Compile a deterministic, data-only C4 .synchart bundle
synapse-chart build tests/fixtures/workspace.dsl --output architecture.synchart

# Open the browser-independent native C TUI
synapse-chart tui architecture.synchart --view SystemContext

# Export static SVG or a self-contained offline interactive HTML viewer
synapse-chart export architecture.synchart --view SystemContext \
  --artifact svg --output SystemContext.svg
synapse-chart export architecture.synchart --view SystemContext \
  --artifact interactive-html --output architecture.html

# Open an optional private runtime HTML view via xdg-open
synapse-chart view architecture.synchart --view SystemContext

# Inspect or export a typed Synapse Knowledge graph (global view)
synapse-chart inspect tests/fixtures/knowledge-graph.json --format json
synapse-chart export tests/fixtures/knowledge-graph.json \
  --artifact svg --output knowledge.svg
```

## Documentation

- **[User Manual](docs/usermanual/index.adoc)** — step-by-step guide for
  importing Structurizr `.json`/`.dsl`, building `.synchart` bundles, rendering
  Knowledge graphs, TUI navigation, SVG/HTML export, MIME integration, and
  troubleshooting.
- **[Architecture (arc42)](docs/arc42/arc42-template.adoc)** — 12-section
  architecture documentation, C4 views, ADRs, ISO/IEC 25010 quality scenarios,
  risks/technical debt, and Appendices indexing
  [architecture.md](docs/architecture.md),
  [json-contracts.md](docs/json-contracts.md),
  [provenance.md](docs/provenance.md),
  [PROVENANCE.lock.json](docs/PROVENANCE.lock.json),
  [CHANGELOG.md](CHANGELOG.md), and [AGENTS.md](AGENTS.md).

## Contributing

Follow the repository engineering contract in [AGENTS.md](AGENTS.md) and the
Synapse workspace Git Flow policy (`feature/*` off `develop`; strict C17,
sanitizer, analyzer, hostile-input, and reproducibility gates).

## License & Attribution

First-party source code is licensed under the MIT License; see
[LICENSE](LICENSE).

- **C4 model vocabulary & visual reference**: "The C4 model for visualising
  software architecture", created by Simon Brown
  ([c4model.com](https://c4model.com/), licensed under
  [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)).
- **Structurizr compatibility**: clean-room compatibility with public
  Structurizr workspace JSON and a bounded data-only DSL profile; see
  [docs/provenance.md](docs/provenance.md) and
  [docs/PROVENANCE.lock.json](docs/PROVENANCE.lock.json) for pinned Apache-2.0
  references and the zero-upstream-code-adaptation boundary.
