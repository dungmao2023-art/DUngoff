# PowerPoint UX acceptance — compact inspector and object selection

Windows + engine V2 required. Do not mark PASS based on source inspection alone.

- 1024×768, 1366×768 and 1920×1080: open/close and resize right inspector; verify no clipping, horizontal scrolling or overlap. Search and manually selected inspector tab must survive canvas selection.
- Insert text box, image and shape; click object border once; eight resize handles and rotation control appear on supported selections. Click blank area or enter text edit: no stale controls.
- Drag each of the 8 handles; verify actual geometry, not just preview. Repeat after zoom, scrolling, rotation, with multiple selections and on subsequent slide. Verify Undo/Redo and save/reopen PPTX.
- Drag object body; verify movement, no unintended text edit. Test rotation handle clockwise/counterclockwise; verify actual rotation and undo.
- Escape, focus loss, slide/tab change and read-only: no unintended transform; no orphan handles. Unsupported engine capability: do not offer corresponding handle.
- Check Word/Excel selection regressions and PDF tab navigation. No new engine build required by these source changes; desktop app build and real engine smoke test still required.

### Callback ordering regression
- Select a shape, enter text editing, then press Escape and select the same or another shape. Verify handles disappear only in text edit and reappear immediately without scrolling, zooming, or moving the pointer. Repeat after switching slide and switching document tab. Check at 100/125/150% DPI. Verify resize and rotation survive saving and reopening the PPTX. Existing engine UNO transform tests alone do not certify the Qt mouse-handle gesture.
