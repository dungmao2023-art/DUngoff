# Workspace UX acceptance

- Left menu: default 72 px icon rail; hover expands to 241 px overlay. Leave collapses after 280 ms. Verify document viewport dimensions and zoom are identical before/after hover. No expansion during a held mouse button. Test crossing child widgets, dropdown/modal, window resize, keyboard pin (Ctrl+Shift+M), pinned layout and unpin.
- Ribbon: collapse button saves 142 px; tab click opens again; check all four document types, font menu, undo and selection retention. Do not hide controls while entering data.
- Presentation: inspector initially closed, rail always available, slide list 144 px and collapsible; verify editing and selecting after collapsing/expanding. User-driven inspector selection must not be overridden.
- PDF engine-based viewer: page list can be collapsed; native PDF reader has its own separate controls and still requires review.
- Word/Excel: helper panels already start closed; retain open panels during range selection or active editing. Verify all widths and labels at 1024×768, 1366×768, 1920×1080, 125/150% Windows scaling.
- Verify keyboard focus and screen-reader accessible names. Verify no orphan popup or unintended reflow.
- Source changes only; build and Windows runtime QA required before release.
