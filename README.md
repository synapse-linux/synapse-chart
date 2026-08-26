# Synapse Chart

Console-first, first-party chart compiler and renderer for Synapse. The first
bounded slice imports Structurizr workspace JSON, normalizes C4 semantics,
builds non-executable `.synchart` bundles, and exports static SVG or a portable
offline interactive HTML viewer without PlantUML.

```bash
synapse-chart inspect docs/c4/workspace.json --format json
synapse-chart build docs/c4/workspace.json --output architecture.synchart
synapse-chart view architecture.synchart --view SystemContext
synapse-chart export architecture.synchart --view SystemContext \
  --artifact interactive-html --output architecture.html
synapse-chart export architecture.synchart --view SystemContext \
  --artifact svg --output SystemContext.svg
```

The interactive export provides view selection, pan/zoom, search, element
information, relationship highlighting, dynamic-step navigation and C1→C2→C3
drill-down where matching scoped views exist. It is one self-contained file,
performs no network requests, and inserts model text through DOM `textContent`.

`.synchart` currently contains exactly `manifest.json` and `model.json` in a
deterministic ZIP container. It contains data only, not JavaScript or HTML. The
manifest binds the normalized model hash. The installed, verified renderer owns
executable presentation code. `view` publishes a content-addressed mode-0600
HTML artifact inside the caller-owned runtime directory and opens it through
`xdg-open`; it never logs or returns that private path.

## Alpha 1 boundary

Implemented:

- bounded Structurizr `workspace.json` import;
- Context, Container, Component, Dynamic and Deployment view inventories;
- C4 typed model and deterministic grid layout;
- `.synchart`, SVG and offline interactive-HTML output;
- stable text/JSON CLI contracts;
- atomic no-overwrite publication and hostile-label escaping.

Not yet claimed:

- direct Structurizr DSL parsing;
- complete Structurizr styles, boundaries, manual vertices or automatic layout
  parity;
- PNG/PDF/Sixel/TUI output;
- flow, sequence, state, ER, dependency or quantitative chart families;
- editing, serving, package publication or physical acceptance.

The renderer follows the public C4 visual vocabulary but is not the official
Structurizr renderer. Any upstream code adaptation requires an exact license,
commit and attribution review.
