# `Tab Drag Reentrancy` Feature (`df::wt::feature::tab_drag_reentrancy`)

Eliminates `0xc000027b` (`Windows.UI.Xaml.dll!CXcpDispatcher::OnReentrancyProtectedWindowMessage`, [Issue #20512 · microsoft/terminal](https://github.com/microsoft/terminal/issues/20512)) during tab drag-and-drop in Windows Terminal without modifying or rebuilding Windows Terminal.  
Part of the unified [«Dmitrii Fediuk»](../.md) (`df-wt`) Windhawk mod.

## 1. Problem and Root Cause

On Windows 10 `19045`, dragging a Windows Terminal tab triggers synchronous `DragOver` / `Drop` callbacks inside `Windows.UI.Xaml.dll!CXcpDispatcher::OnReentrancyProtectedWindowMessage` on the single Classic STA UI thread.  
Calling `DragEventArgs::DataView()` crosses into `DataExchange!DropTargetInternal::DragInfo::get_Data`, which enters COM's Classic STA modal loop (`combase!CCliModalLoop::PeekRPCAndDDEMessage` → `user32!PeekMessageW`), dispatches queued `CoreMessaging` timer callbacks, re-enters `OnReentrancyProtectedWindowMessage`, and fail-fast terminates `WindowsTerminal.exe` with `0xc000027b`.

## 2. Algorithm and Architecture

The feature is isolated in `df::wt::feature::tab_drag_reentrancy` with pure domain logic in [drag_state_tracker.hpp](../../⛯/src/main/df/wt/feature/tab_drag_reentrancy/drag_state_tracker.hpp) and a thin Windhawk symbol-hook adapter in [tab_drag_hooks.hpp](../../⛯/src/main/df/wt/feature/tab_drag_reentrancy/tab_drag_hooks.hpp):

1. `TerminalApp.dll` — `TerminalPage::_onTabDragStarting`: runs the original handler (which writes `windowId` and `pid` into `e.Data().Properties()`), captures an in-process `IDataPackageView` snapshot directly from `e.Data()->GetView()`, verifies the `windowId` key via `WindowsCreateStringReference` + `IMapView::HasKey`, queries `IAgileObject`, and registers the active drag in `DragStateTracker`.  
1. `Microsoft.Terminal.Control.dll` — `TermControl::_DragOverHandler`: returns immediately before `e.DataView()` while an internal tab drag is active on the current thread (or unconditionally when `blockExternalTerminalDragOver` is enabled in mod settings).  
1. `Windows.UI.Xaml.dll` — `DirectUI::DragEventArgs::get_DataViewImpl`: returns an `AddRef`'d reference to the captured in-process `IDataPackageView` while an internal tab drag is active, so `TerminalPage::_onTabStripDragOver` and `TerminalPage::_onTabStripDrop` read `windowId` and `pid` entirely in-process without calling `DataExchange.dll` and without hardcoded `TerminalPage` struct offsets.  
1. `TerminalApp.dll` — `TerminalPage::_TabDragCompleted`, `TerminalPage::_sendDraggedTabToWindow`, and `TerminalPage::~TerminalPage`: clear the drag state and release the captured `IDataPackageView` across all drag-termination paths (in-window reorder, Escape/cancel, cross-window merge, tear-off to new window, and unexpected window closure).

## 3. Settings

1. `blockExternalTerminalDragOver` (default `false` / `0`): set to `true` (`1`) to also bypass `TermControl::_DragOverHandler` for external Explorer file/text drags ([Issue #20515 · microsoft/terminal](https://github.com/microsoft/terminal/issues/20515)), trading away dropping files onto terminal content.

## 4. Tests

1. [tab_drag_reentrancy_test.cpp](../../⛯/src/test/df/wt/feature/tab_drag_reentrancy/tab_drag_reentrancy_test.cpp) — 29 unit assertions covering COM reference-count balance (`0` leaks), agile and non-agile thread isolation, `windowId` property verification, drag lifecycle transitions, and `blockExternalTerminalDragOver` behavior.
