# Changelog

## Unreleased — 0.1.0-alpha.1

- Re-license the independently implemented first-party source under the MIT
  License while retaining all external C4 and Structurizr provenance records.
- Add bounded Structurizr JSON import and typed C4 model.
- Add direct safe-profile Structurizr DSL parsing with disabled includes,
  scripts, plugins and external resolution.
- Add deterministic non-executable `.synchart` bundles.
- Add static SVG, self-contained interactive HTML export and private-runtime
  browser viewing through direct argv.
- Add a browser-independent ncursesw C viewer with bounded panning, selection,
  search, details, view switching, dynamic steps and scoped drill-down.
- Extract a bounded downstream scene and grid-layout layer shared by SVG and TUI
  while preserving the typed C4 model and byte-identical SVG output.
- Add exact-major `synapse.knowledge.graph/v1` validation, deterministic bounded
  force/grid layout, SVG, native TUI and offline interactive HTML rendering.
- Make TUI human presentation deterministic `en_US` across session locales.
- Make the desktop MIME handler use the native terminal viewer.
- Add view selection, search, pan/zoom, details, relationship highlighting,
  dynamic steps and scoped-view drill-down.
- Add atomic no-overwrite output and hostile model/bundle tests.
- Document pinned C4/Structurizr provenance, attribution, trademarks, fonts,
  icons and the no-upstream-code-adaptation boundary.
