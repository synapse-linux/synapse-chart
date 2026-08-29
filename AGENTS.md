# Synapse Chart agent contract

- The authoritative implementation is a C17 CLI built against released
  `libsynapse-core`; it must remain usable without Wayland or a browser.
- `.synchart` is a non-executable, versioned, bounded bundle. Reject unknown
  schema majors, duplicate entries, traversal, links and unexpected members.
- Keep chart-family semantics in typed models. Do not flatten C4, knowledge,
  sequence, state or quantitative charts into an untyped generic graph.
- Knowledge rendering consumes only exact-major derived graph data. It never
  scans or mutates a vault, opens note paths, or executes `.obsidian` content.
- Interactive HTML is an offline derived artifact. It contains no external
  scripts, network requests, raw source HTML or executable content from a
  chart model. Insert labels through text nodes only.
- Never shell-evaluate source paths, labels, IDs, output paths or renderer
  options. Generated output is atomically published without overwrite.
- C4 rendering may follow the published C4 visual vocabulary, but a first-party
  renderer must not be described as the official Structurizr renderer.
- Preserve stable IDs, view kinds, drill-down targets, dynamic order and
  deployment semantics. Unsupported semantics fail explicitly.
- Bound input bytes, output bytes, element and relationship counts, text,
  archive entries, layout coordinates and parser depth.
- Every command has useful text and versioned JSON output. JSON keys and enums
  remain locale-neutral; presentation strings use stable IDs when catalogs are
  introduced.
- Pass strict GCC/Clang, ASan/UBSan, analyzer, hostile bundle/HTML tests,
  reproducibility, hardening and `x86-64-baseline` gates before packaging.
