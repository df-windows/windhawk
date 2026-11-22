# `Layout Persistence` Feature (`df::wt::feature::layout_persistence`)

Saves window and tab layout on tab, pane, and window mutations (`2000` ms debounce) with a rare native Win32 `WM_TIMER` safety net (default `1800` s / 30 min) on `WindowEmperor`'s hidden message window for unhooked changes (window move/resize, pane close/resize, working directory updates without tab switches) and resilience if optional UI symbols rename in future Windows Terminal updates, while protecting multi-window startup restoration and optionally flushing state files to disk via `FlushFileBuffers`.  
Part of the unified [«Dmitrii Fediuk»](../.md) (`df-wt`) Windhawk mod.

## 1. Problem and Root Cause

In `Microsoft.WindowsTerminalPreview` `1.26.3133.0` (`WindowsTerminal.exe` `1.26.2611.9003`):

1. `WindowEmperor::_setupSessionPersistence` hardcodes `_persistStateTimer.Interval(std::chrono::minutes(5))` (`0xB2D05E00` 100-ns ticks) with no user setting, action, or CLI trigger.  
1. `_persistStateTimer` wraps `Windows::UI::Xaml::DispatcherTimer`, which stalls or skips ticks when windows are minimized, inactive, or suspended, and resets its 5-minute countdown on every `SettingsChanged` reload without saving first.  
1. Opening, closing, reordering, renaming, or dragging tabs, splitting panes, or opening/closing non-final windows never calls `WindowEmperor::_persistState()`, leaving `elevated-state.json` / `state.json` stale across crashes or early process exits.  
1. In elevated mode (`EnableLUA: 0`), `ApplicationState::_writeLocalContents` writes `elevated-state.json` directly via `til::io::write_utf8_string_to_file` (`CREATE_ALWAYS`) without `FlushFileBuffers`.

## 2. Algorithm and Architecture

The feature is isolated in `df::wt::feature::layout_persistence` with zero cross-feature dependencies and zero hardcoded `WindowEmperor` or `TerminalPage` struct offsets:

1. **Pure scheduling state machine** ([persistence_scheduler.hpp](../../⛯/src/main/df/wt/feature/layout_persistence/persistence_scheduler.hpp)): `PersistenceScheduler` encapsulates setting clamping (`NormalizeConfig`), cold-start grace protection, startup-restore hold with a bounded safety cap, zero-window/headless protection, active pointer/drag deferral, reentrancy prevention, periodic minimum-gap deduplication, runtime `firstWindowPreference` synchronization, and shutdown suppression.  
1. **Thin Windhawk hook adapter** ([layout_persistence_hooks.hpp](../../⛯/src/main/df/wt/feature/layout_persistence/layout_persistence_hooks.hpp)):
   - `WindowsTerminal.exe` — hooks `WindowEmperor::_createMessageWindow`, `WindowEmperor::_messageHandler`, `WindowEmperor::_persistState`, and optional lifecycle hooks (`_setupSessionPersistence`, `_finalizeSessionPersistence`, `CreateNewWindow`), and resolves `WindowEmperor::_wndProc` (resolve-only) to discover an already-running `WindowEmperor` hidden message window (`GWLP_WNDPROC` + `GWLP_USERDATA`) on hot injection inside `Wh_ModAfterInit`.  
   - `Microsoft.Terminal.Settings.Model.dll` — resolves `implementation::ApplicationState::SharedInstance` (resolve-only) to obtain an `AddRef`'d `IApplicationState*` passed directly to `WindowEmperor::_persistState` on `WindowEmperor`'s main UI thread, then calls `Release()`.  
   - `TerminalApp.dll` (all optional so the native Win32 periodic timer remains functional even if UI internals rename across updates) — hooks `TerminalPage::_OnTabItemsChanged`, `_OnTabSelectionChanged`, `_SplitPane`, `_HandleRenameTab`, `_onTabStripDrop`, `_RequestWindowRename`, `SetFullscreen`, and `SetFocusMode` to schedule a debounced layout save via `PostMessageW` to `WindowEmperor`'s message window.  
1. **UI-thread execution and clean unload**: both the periodic timer (`kPeriodicTimerId`) and the one-shot debounce timer (`kDebounceTimerId`) use `TIMERPROC == nullptr` so they dispatch strictly as `WM_TIMER` on `WindowEmperor`'s main UI thread; before executing `_persistState`, the handler checks active `CASCADIA_HOSTING_WINDOW_CLASS` count via `EnumWindows` and defers if a mouse button is held or capture is active.  
   On `WM_ENDSESSION`, `WM_DESTROY`, `_finalizeSessionPersistence`, or `Wh_ModBeforeUninit`, both Win32 timers are killed synchronously on the UI thread.  
1. **Optional disk flush**: when `layoutPersistFlushToDisk` is enabled, after `_persistState` finishes, `FlushStateFilesIfEnabled` opens existing `elevated-state.json` and `state.json` under the resolved `LocalState` directory (`GetCurrentPackageFamilyName` → `%LOCALAPPDATA%\Packages\<PFN>\LocalState`, or unpackaged `%LOCALAPPDATA%\Microsoft\Windows Terminal`) and calls `FlushFileBuffers`.

## 3. Settings

1. `layoutPersistIntervalSeconds` (default `1800`, clamped `5–86400`, `0` disables): fallback native Win32 periodic `WM_TIMER` interval in seconds (covers unhooked changes such as window move/resize, pane close/resize, or working directory updates without tab switching, and preserves persistence if an optional `TerminalPage` symbol renames in a future Windows Terminal release).  
1. `layoutPersistDebounceMs` (default `2000`, clamped `250–30000`, `0` disables): primary coalescing debounce delay in milliseconds after tab, pane, or window layout mutations.  
1. `layoutPersistStartupGraceSeconds` (default `15`, clamped `0–120`): minimum delay after cold start before layout persistence runs, preventing partial overwrites while multi-window sessions restore asynchronously.  
1. `layoutPersistFlushToDisk` (default `true` / `1`): calls `FlushFileBuffers` on `elevated-state.json` and `state.json` after each layout save.

## 4. Tests

1. [layout_persistence_test.cpp](../../⛯/src/test/df/wt/feature/layout_persistence/layout_persistence_test.cpp) — `66` unit assertions covering configuration clamping (`1800` s default, `5–86400` s range, event-only mode with `0` periodic interval), cold-start grace deferral, startup-restore hold and safety cap, hot-inject immediate readiness, zero-window guard, active-interaction deferral, reentrancy protection, periodic minimum-gap deduplication, dirty-state override, runtime `firstWindowPreference` disable/re-enable, and shutdown suppression.
