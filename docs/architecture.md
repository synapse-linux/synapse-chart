# Architecture

```text
Structurizr workspace.json / .synchart
                 │ bounded importer
                 ▼
       synapse.chart.model/v1
                 │ deterministic layout
                 ▼
            typed scene
          ┌──────┴────────┐
          ▼               ▼
      static SVG    interactive HTML
```

The C17 process owns validation, normalization, layout and output publication.
The C4 adapter preserves C4 element and view kinds rather than treating them as
arbitrary nodes. Future chart adapters receive their own schema majors and
normalize only at the downstream scene boundary.

The interactive artifact embeds normalized model data plus fixed first-party
CSS/JavaScript. It has no external resources or network capability. Untrusted
model strings reach SVG as escaped XML and the browser DOM as `textContent`.
The generated artifact is presentation, not an authority for editing sources.

A `.synchart` bundle is a compiled, non-executable interchange artifact. It is
strictly read: only regular `manifest.json` and `model.json` entries are allowed;
duplicates, unknown schemas and unexpected entries fail closed.
