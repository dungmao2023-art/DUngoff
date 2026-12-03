# Approved workspace preview: native UI implementation

The reference is the owner-approved light Windows mockup, not a screenshot of the running build. This implementation keeps real Qt widgets, document engine, keyboard shortcuts, save guards, and existing tools.

## Component contract

| Region | Native component | Behavior / acceptance |
|---|---|---|
| Window | MainWindow + native system title bar | Real version, build SHA and OS minimize/maximize/close; no fake chrome |
| Navigation | Sidebar + existing pin/hover motion | Word/Excel/PPT/PDF active indicator, activate open document or create/open if absent, templates/conversion prominent; existing secondary utilities retained |
| Header | TopBar | Brand, version, free indicator, working Ctrl+K command search; no duplicate app tabs during document editing |
| Ribbon | Ribbon | Existing engine commands, document-specific tabs, collapse Ctrl+F1, overflow scroll and real engine states |
| Document strip | DocTabs | All document types visible simultaneously, type icons, actual names, close/save guards, plus menu opens or creates documents |
| Canvas | DocumentTab / native PDF | Real document viewport, never a background screenshot |
| Word right | WordAssistant | Real text-format actions and current reported font/size; hide text formatting on images/tables; retain existing guarded quick actions and expandable catalog |
| Excel/PPT/PDF right | Existing contextual inspectors | Preserve selection safety; visual/interaction parity review still required |
| Status | Existing statusBar | Actual save/read-only/zoom and version; no invented autosave or cloud status |
| Floating tools | Existing desktop four-tool FloatMenu | Preserve minimize/restore behavior; no fake overlay buttons blocking the editor |

## Remaining before visual acceptance

Actual screenshots from Windows at 1366x768, 1920x1080 and narrow layouts; compare approved mockup region by region. Word format sidebar still uses existing guarded font and size dialogs rather than inline editable combos; native ribbon, paragraph spacing controls, ruler fidelity, pinned-default behavior, Excel/PPT/PDF inspector styling, and FloatMenu design parity require additional implementation and GUI validation. Keep all existing actions accessible and avoid artificial cloud/profile/notification controls. Do not claim pixel parity from source changes alone.
