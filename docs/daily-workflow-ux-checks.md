# Daily workflow UX checks

- Formula/address/search/comment inputs: Ctrl+C/X/V must apply to the focused input, never the cell/slide behind it. Read-only input must not fall through to document cut or paste.
- Excel formula Enter returns focus to grid; Esc keeps original cell. Verify switching sheets with a draft never writes to the wrong cell.
- Native PDF: Ctrl+- and Ctrl+= move exactly one zoom step in opposite directions; 100% reset unchanged; global zoom buttons hidden when native viewer has its own controls.
- PDF search: Enter submits. Image tools collapsed initially; open, activate each tool, collapse, then click page: no hidden editing mode. Verify both standalone and embedded reader.
- PPT resize: clicking handle without movement or Escape must not call native transform; revalidate selection before applying a drag. Verify exact coordinates and rotated shapes on real V2 engine; not certified by static inspection.
