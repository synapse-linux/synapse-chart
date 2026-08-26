# Provenance, licensing and naming

Review date: 2026-08-26

Machine-readable lock: [`PROVENANCE.lock.json`](PROVENANCE.lock.json)

Synapse Chart is an independently implemented GPL-3.0-or-later C17 program. It
is a C4-compatible compiler and renderer; it is **not** the official Structurizr
renderer and is not endorsed by Structurizr Limited or Simon Brown.

## C4 vocabulary and visual reference

The public C4 model website was reviewed as the semantic and visual reference:

- URL: <https://c4model.com/>
- retrieved document SHA-256:
  `5c2ac1d09ecb2802bf061be0b475a945dd47c235b4e4075e6a2e679c9c0477ed`
- attribution: “The C4 model for visualising software architecture”, created by
  Simon Brown;
- site notice: the website and example diagrams are licensed under
  [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

Synapse Chart uses the published abstraction names (person, software system,
container and component), supporting dynamic/deployment view names, generic
box-and-arrow notation and a familiar blue C4-compatible palette. The C4 site
itself describes the model as notation- and tooling-independent. This document
provides attribution for that vocabulary and visual reference.

No C4 website HTML, JavaScript, CSS, image, icon or font file is distributed in
Synapse Chart.

## Structurizr compatibility references

The current public Structurizr repositories were inspected only to establish
naming, input compatibility and licensing boundaries:

- [`structurizr/structurizr`](https://github.com/structurizr/structurizr/commit/9ff16634c3b8574584262ae8545510bbb1d1b4bd),
  commit `9ff16634c3b8574584262ae8545510bbb1d1b4bd`, Apache-2.0;
- [`structurizr/cli`](https://github.com/structurizr/cli/commit/64464b193376e8f902383204c96c2ea53bb618b4),
  commit `64464b193376e8f902383204c96c2ea53bb618b4`, Apache-2.0;
- inspected Apache-2.0 license document SHA-256:
  `c71d239df91726fc519c6eb72d318ec65820627232b2f796219e87dcf35d0ab4`.

No source code, parser, layout implementation, renderer asset, theme, template,
JavaScript or binary from those repositories was copied, translated, linked or
bundled. The C parser, normalized model, layout, SVG, HTML and terminal renderer
are first-party implementations. Compatibility testing uses small original
fixtures plus user-owned project workspaces.

“Structurizr” is used descriptively to identify accepted workspace JSON and the
bounded DSL compatibility profile. Product surfaces must say “C4-compatible” or
“Structurizr workspace compatible”, never “official Structurizr renderer”.

## Fonts, icons and generated assets

- No font file is bundled. SVG/HTML request `Noto Sans` when already available
  and otherwise use the platform sans-serif fallback.
- No third-party icon set is bundled. Static output uses elementary SVG geometry;
  the native terminal viewer uses ncurses ACS terminal glyphs.
- `.synchart` contains only normalized typed data and integrity metadata. It
  contains no renderer source, executable asset, font, icon, HTML or JavaScript.
- Model authors retain responsibility for names, descriptions and other source
  material placed in their own diagrams.

## Linked system libraries

The executable dynamically links the released GPL-3.0-or-later
`libsynapse-core` and system-provided json-c, libarchive, OpenSSL libcrypto and
ncursesw. Their binaries and source are not vendored into this repository.
Package metadata declares these dependencies separately.

## Size and distribution boundary

The first-party implementation intentionally avoids vendoring the upstream WAR,
a JVM or a JRE. This keeps the source and native packages below GitHub's 100 MiB
single-file limit while preserving a reviewable, non-executing interchange
format. Reduced size does not imply complete Structurizr DSL or rendering
parity; unsupported semantics continue to fail explicitly.
