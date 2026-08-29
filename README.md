# Synapse Chart

Console-first, first-party chart compiler and renderer for Synapse. The first
bounded slice imports Structurizr workspace JSON or a safe direct DSL profile,
normalizes C4 semantics, builds non-executable `.synchart` bundles, and exports
static SVG or a portable
offline interactive HTML viewer without PlantUML.

```bash
synapse-chart inspect docs/c4/workspace.dsl --format json
synapse-chart build docs/c4/workspace.dsl --output architecture.synchart
synapse-chart tui architecture.synchart --view SystemContext
synapse-chart view architecture.synchart --view SystemContext
synapse-chart export architecture.synchart --view SystemContext \
  --artifact interactive-html --output architecture.html
synapse-chart export architecture.synchart --view SystemContext \
  --artifact svg --output SystemContext.svg
```

The direct DSL adapter is deliberately data-only. It rejects `!include`,
`!script`, plugins and unknown model/view statements rather than reading another
file, launching code or silently producing an incomplete model. Style and
property blocks are bounded and skipped because Alpha 1 does not claim style
parity.

The browser-independent native C TUI provides view selection, canvas panning,
node search and details, relationship highlighting, dynamic-step navigation and
scoped-view drill-down. Its human presentation is deterministic `en_US` under
every session locale. The desktop MIME handler starts this terminal viewer;
Synapse Files uses fixed direct argv through Foot.

C4 remains a typed chart family. A bounded downstream scene and grid-layout
layer now supplies geometry and semantic presentation styles to both SVG and
TUI rendering without flattening C4 domain semantics. This is the extraction
boundary for future typed chart families, including a separately modeled
knowledge graph.

The optional interactive HTML export provides the corresponding graphical
view-selection, pan/zoom, search, details, highlighting, dynamic steps and
C1→C2→C3 drill-down. It is one self-contained file, performs no network
requests, and inserts model text through DOM `textContent`.

`.synchart` currently contains exactly `manifest.json` and `model.json` in a
deterministic ZIP container. It contains data only, not JavaScript or HTML. The
manifest binds the normalized model hash. The installed, verified renderer owns
executable presentation code. `tui` needs no browser. The optional `view`
command publishes a content-addressed mode-0600 HTML artifact inside the
caller-owned runtime directory and opens it through `xdg-open`; it never logs or
returns that private path.

No WAR, JVM, JRE, font or icon pack is bundled. See
[`docs/provenance.md`](docs/provenance.md) for the pinned C4/Structurizr review,
attribution, naming and dependency boundary.

## Alpha 1 boundary

Implemented:

- bounded Structurizr `workspace.json` import;
- bounded direct `.dsl` safe profile for flat/hierarchical identifiers, people,
  systems, containers, components, relationships, deployment instances and the
  five supported view kinds;
- Context, Container, Component, Dynamic and Deployment view inventories;
- C4 typed model and deterministic grid layout;
- `.synchart`, SVG and offline interactive-HTML output;
- browser-independent interactive ncursesw viewer in C;
- stable text/JSON CLI contracts;
- atomic no-overwrite publication and hostile-label escaping.

Not yet claimed:

- complete Structurizr DSL compatibility, includes, macros, archetypes,
  expressions or external resolution;
- complete Structurizr styles, boundaries, manual vertices or automatic layout
  parity;
- PNG/PDF/Sixel output;
- flow, sequence, state, ER, dependency or quantitative chart families;
- editing, serving, package publication or physical acceptance.

The renderer follows the public C4 visual vocabulary but is not the official
Structurizr renderer. Any upstream code adaptation requires an exact license,
commit and attribution review.
