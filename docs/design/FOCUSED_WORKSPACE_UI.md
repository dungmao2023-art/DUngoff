# Focused preview implementation (owner scope)

Only three regions change: ribbon, right contextual inspectors, in-document utility FloatMenu. Keep the existing title/header, left navigation, document grouping, document viewport, engine, and existing desktop minimized FloatMenu. Do not merge the broader shell PR #260 as-is.

- Ribbon: all existing commands retained; grouped live overflow menu exposes actual buttons and confirmed state even when horizontally clipped. PDF buttons have labels. Font dropdowns remain existing live ribbon widgets.
- Word: two-column text formatting, paragraph alignment, colors and context quick actions; actual state from the engine, guarded selection and existing Word actions. Font/size now use inline dropdowns with the cached engine-confirmed inventory, no unverified font writes and real command-state acknowledgements. Existing catalog remains accessible.
- Excel: two-column context suggestions; existing formula and range tabs preserved, chart/object context restrictions unchanged.
- PowerPoint: two-column format groups use existing verified action paths, no replacement of slide inspector/timeline.
- PDF: two-column context tools reuse existing controls and selection-dependent visibility; text properties and image tools remain intact.
- FloatMenu: user-invoked 2x2 popup anchored to document status bar, four context-specific real actions; closes before running an action, verifies current document, never covers the editor permanently. Existing desktop FloatMenu remains untouched.

Remaining: compile and real GUI validation on Windows/Linux; screenshot compare and adjust narrow widths; verify all selected-state updates and each popup action, paragraph spacing and Word comments require their own verified controls. No fake cloud status or placeholder commands. No change to other UI regions.

## Follow-up: direct formatting

Word line-spacing selector uses the existing three Ribbon commands. Excel adds a number-format selector and two-column font/alignment/wrap/color controls, guarded by selection revision and real cell geometry. Both selectors show a definite value only when the engine reports one exclusive true state; mixed/unknown state remains blank. All prior context suggestions and tools remain accessible. Before/after paragraph spacing and comments still require verified engine paths; no invented controls. New regression tests cover confirmed/unknown/conflicting selector states.

## Adaptive inspector layout and utility access

Long contextual action labels span both columns instead of clipping; full tooltips and accessible names remain. Reflow only when labels/visible tools change. Word font dropdown updates the cached inventory only on actual inventory change, retaining at most one original unverified font. FloatMenu gets Ctrl+Shift+J and a valid search icon. Regression covers mixed short/long placements. Real rendered screenshots still required.

## Windows ribbon number-format rendering fix (staged)

The initial Windows screenshot exposed a dark native split-button strip. Excel number format now uses an ordinary labelled button and a small custom arrow, both opening the same menu without changing the cell. General remains an explicit menu command. Existing confirmed/disabled-state synchronization and all number-format commands remain. Regression covers opening either control without a write, explicit General, percentage state, and absence of a native split menu. Requires Windows screenshot validation; the change is staged on a follow-up ref until the currently running #261 CI completes.

## Real editor visual acceptance (staged)

New isolated QA entry point opens the four existing CI fixtures in actual editor tabs, requires the native PDF reader, opens/closes/reopens each right inspector, captures editor and real context-specific four-action FloatMenu at 1366×768 and 1100×700, checks expected action IDs and dismissal, and verifies original fixture SHA-256 remains unchanged. Windows full CI must pass this test before packaging. These screenshots are not the standalone Ribbon mocks. This is a test implementation, not a recorded PASS; visual comparison and mutation/round-trip checks remain separate.

The visual acceptance also invokes the actual Excel formula-assistant and native PDF search FloatMenu buttons and checks the visible target tool, without changing source content. It restores the contextual inspector and switches back through all open document tabs. Word/PPT command mutation or playback fidelity still use separate engine acceptance tests.

## Excel double-click cell text selection

On ordinary left double-click of an already confirmed single editable Calc cell, select the entire text only after fresh engine text-caret and matching live cell/caret callbacks confirm editing. Do not select all when the sheet is in navigation, on header/fill/graphic gestures, or after a focus/keyboard/IME/part change. Timeout cancels rather than selecting the whole sheet. Writer and ordinary Impress keep engine double-click word-selection semantics; native PPT text editor already selects its input. Real TileView regression dispatches MouseButtonDblClick and checks actual engine-selected text in a disposable workbook. Runtime Windows/Linux acceptance is required.

## Excel double-click revision after failed engine CI

CI 47092207542 failed the native Ctrl+A selection regression on both platforms (98/99). Replace that approach with a real QLineEdit over the independently confirmed single cell, initialized from the raw formula callback, selecting all text. Enter / focus departure commits through the same engine EnterString path as the formula bar, Esc cancels; changed cell/part/source guards reject a stale draft. Multiline values and uncertain geometry retain the engine editor. Test now requires actual selected text in the real editor, keyboard replacement, cancel, real engine commit and Undo, and explicitly returns to the fixture cell after EnterString. No release until CI confirms the behavior.
