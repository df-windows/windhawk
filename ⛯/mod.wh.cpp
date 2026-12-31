// ==WindhawkMod==
// @id              df-wt
// @name            Dmitrii Fediuk
// @description     Unified Windows Terminal customizations: tab drag COM reentrancy fix and reliable event-driven layout persistence
// @version         1.0.0
// @author          Dmitrii Fediuk
// @github          https://github.com/dmitrii-fediuk
// @include         WindowsTerminal.exe
// @architecture    x86-64
// ==/WindhawkMod==
// ==WindhawkModReadme==
/*
# «Dmitrii Fediuk» Windows Terminal Mod (`df-wt`)
Unified local Windhawk mod for `WindowsTerminal.exe` (`x86-64`) grouping independent Windows Terminal features:
1. `tab_drag_reentrancy` — prevents `0xc000027b` (`CXcpDispatcher::OnReentrancyProtectedWindowMessage`, microsoft/terminal#20512) during tab drag-and-drop by serving an in-process `IDataPackageView` snapshot and short-circuiting `TermControl::_DragOverHandler` while an internal tab drag is active.
2. `layout_persistence` — saves window and tab layout after tab, pane, and window mutations (`2000 ms` debounce) with a rare native Win32 `WM_TIMER` safety net (default `1800 s` / 30 min) for unhooked changes and future update resilience, startup-restore protection, and optional `FlushFileBuffers` durability.
*/
// ==/WindhawkModReadme==
// ==WindhawkModSettings==
/*
- blockExternalTerminalDragOver: false
  $name: Block external drag-over on terminal canvas
  $description: Also skip TermControl::_DragOverHandler for external Explorer file/text drags (mitigates GH#20515; disables dropping files/text onto terminal content)
- layoutPersistIntervalSeconds: 1800
  $name: Fallback periodic layout persistence interval (seconds)
  $description: Safety-net Win32 timer interval for unhooked changes such as window move/resize or pane resize (5-86400; 0 disables periodic timer while keeping event-driven saves)
- layoutPersistDebounceMs: 2000
  $name: Layout change save debounce (milliseconds)
  $description: Delay after tab, pane, or window layout changes before persisting layout (250-30000; 0 disables event-driven persistence)
- layoutPersistStartupGraceSeconds: 15
  $name: Startup restore grace period (seconds)
  $description: Minimum delay after cold start before layout persistence runs, protecting multi-window/tab restoration (0-120)
- layoutPersistFlushToDisk: true
  $name: Flush state files to disk
  $description: Call FlushFileBuffers on elevated-state.json / state.json after layout persistence to reduce truncation/zeroing risk on power loss
*/
// ==/WindhawkModSettings==
#include <windows.h>
#include <atomic>
#include <vector>
// 2026-12-31 https://github.com/df-windows/windhawk/issues/1
#include "support/module_match.hpp"
#include "support/symbol_hook.hpp"
#include "feature/tab_drag_reentrancy/tab_drag_hooks.hpp"
#include "feature/layout_persistence/layout_persistence_hooks.hpp"
#ifndef WT_MOD_UNIT_TEST
#include <windhawk_utils.h>
namespace {
using namespace df::wt::support;
using LoadLibraryExW_t = HMODULE(WINAPI*)(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags);
using LoadPackagedLibrary_t = HMODULE(WINAPI*)(LPCWSTR lpwLibFileName, DWORD Reserved);
SRWLOCK g_hookLock = SRWLOCK_INIT;
std::atomic<bool> g_hookedExe{false};
std::atomic<bool> g_hookedTermControl{false};
std::atomic<bool> g_hookedTerminalApp{false};
std::atomic<bool> g_hookedSettingsModel{false};
std::atomic<bool> g_hookedXaml{false};
std::atomic<bool> g_allModulesHooked{false};
std::atomic<bool> g_uninitializing{false};
thread_local bool g_inLoadLibraryHook = false;
LoadLibraryExW_t g_origLoadLibraryExW = nullptr;
LoadPackagedLibrary_t g_origLoadPackagedLibrary = nullptr;
std::atomic<bool>* HookedFlagFor(TargetModuleKind kind) {
	std::atomic<bool>* r = nullptr;
	if (TargetModuleKind::kWindowsTerminalExe == kind) {
		r = &g_hookedExe;
	}
	else if (TargetModuleKind::kTermControl == kind) {
		r = &g_hookedTermControl;
	}
	else if (TargetModuleKind::kTerminalApp == kind) {
		r = &g_hookedTerminalApp;
	}
	else if (TargetModuleKind::kSettingsModel == kind) {
		r = &g_hookedSettingsModel;
	}
	else if (TargetModuleKind::kWindowsUiXaml == kind) {
		r = &g_hookedXaml;
	}
	return r;
}
PCWSTR ModuleLabelFor(TargetModuleKind kind) {
	PCWSTR r = L"unknown";
	if (TargetModuleKind::kWindowsTerminalExe == kind) {
		r = L"WindowsTerminal.exe";
	}
	else if (TargetModuleKind::kTermControl == kind) {
		r = L"Microsoft.Terminal.Control.dll";
	}
	else if (TargetModuleKind::kTerminalApp == kind) {
		r = L"TerminalApp.dll";
	}
	else if (TargetModuleKind::kSettingsModel == kind) {
		r = L"Microsoft.Terminal.Settings.Model.dll";
	}
	else if (TargetModuleKind::kWindowsUiXaml == kind) {
		r = L"Windows.UI.Xaml.dll";
	}
	return r;
}
void UpdateAllModulesFlag() {
	if (g_hookedExe.load(std::memory_order_relaxed) &&
		g_hookedTermControl.load(std::memory_order_relaxed) &&
		g_hookedTerminalApp.load(std::memory_order_relaxed) &&
		g_hookedSettingsModel.load(std::memory_order_relaxed) &&
		g_hookedXaml.load(std::memory_order_relaxed)) {
		if (!g_allModulesHooked.exchange(true, std::memory_order_relaxed)) {
			Wh_Log(L"All 5 target modules hooked successfully");
		}
	}
}
bool HookModuleForAllFeatures(TargetModuleKind kind, HMODULE module) {
	std::vector<WindhawkUtils::SYMBOL_HOOK> hooks;
	df::wt::feature::tab_drag_reentrancy::AppendModuleSymbolHooks(kind, hooks);
	df::wt::feature::layout_persistence::AppendModuleSymbolHooks(kind, hooks);
	bool r = true;
	if (!hooks.empty()) {
		r = WindhawkUtils::HookSymbols(module, hooks.data(), hooks.size());
		if (!r) {
			Wh_Log(L"WindhawkUtils::HookSymbols fell back to fragment scan for %s", ModuleLabelFor(kind));
			std::vector<FallbackSymbolTarget> fallback;
			df::wt::feature::tab_drag_reentrancy::AppendModuleFallbackTargets(kind, fallback);
			df::wt::feature::layout_persistence::AppendModuleFallbackTargets(kind, fallback);
			if (!fallback.empty()) {
				r = HookSymbolsByFragmentFallback(module, fallback.data(), fallback.size());
			}
		}
	}
	return r;
}
bool TryHookModule(TargetModuleKind kind, HMODULE module, bool applyNow) {
	bool r = false;
	std::atomic<bool>* flag = HookedFlagFor(kind);
	if (nullptr != module && nullptr != flag) {
		AcquireSRWLockExclusive(&g_hookLock);
		if (flag->load(std::memory_order_relaxed)) {
			r = true;
		}
		else if (!g_uninitializing.load(std::memory_order_relaxed)) {
			bool hooked = HookModuleForAllFeatures(kind, module);
			if (hooked) {
				flag->store(true, std::memory_order_relaxed);
				Wh_Log(L"Hooked %s (%p)", ModuleLabelFor(kind), module);
				if (applyNow) {
					Wh_ApplyHookOperations();
				}
				UpdateAllModulesFlag();
			}
			r = hooked;
		}
		ReleaseSRWLockExclusive(&g_hookLock);
	}
	return r;
}
HMODULE WINAPI LoadLibraryExWHook(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
	HMODULE r = g_origLoadLibraryExW(lpLibFileName, hFile, dwFlags);
	bool isImageLoad = (0 == (dwFlags & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)));
	if (nullptr != r && isImageLoad && !g_inLoadLibraryHook && !g_allModulesHooked.load(std::memory_order_relaxed) && !g_uninitializing.load(std::memory_order_relaxed)) {
		TargetModuleKind kind = IdentifyTargetModule(lpLibFileName);
		if (TargetModuleKind::kNone != kind && TargetModuleKind::kWindowsTerminalExe != kind) {
			g_inLoadLibraryHook = true;
			TryHookModule(kind, r, true);
			g_inLoadLibraryHook = false;
		}
	}
	return r;
}
HMODULE WINAPI LoadPackagedLibraryHook(LPCWSTR lpwLibFileName, DWORD reserved) {
	HMODULE r = g_origLoadPackagedLibrary(lpwLibFileName, reserved);
	if (nullptr != r && !g_inLoadLibraryHook && !g_allModulesHooked.load(std::memory_order_relaxed) && !g_uninitializing.load(std::memory_order_relaxed)) {
		TargetModuleKind kind = IdentifyTargetModule(lpwLibFileName);
		if (TargetModuleKind::kNone != kind && TargetModuleKind::kWindowsTerminalExe != kind) {
			g_inLoadLibraryHook = true;
			TryHookModule(kind, r, true);
			g_inLoadLibraryHook = false;
		}
	}
	return r;
}
void LoadAllSettings() {
	df::wt::feature::tab_drag_reentrancy::LoadSettings();
	df::wt::feature::layout_persistence::LoadSettings();
}
}
BOOL Wh_ModInit() {
	Wh_Log(L"Initializing df-wt");
	LoadAllSettings();
	HMODULE exeMod = GetModuleHandleW(nullptr);
	HMODULE termControlMod = GetModuleHandleW(L"Microsoft.Terminal.Control.dll");
	HMODULE terminalAppMod = GetModuleHandleW(L"TerminalApp.dll");
	HMODULE settingsModelMod = GetModuleHandleW(L"Microsoft.Terminal.Settings.Model.dll");
	HMODULE xamlMod = GetModuleHandleW(L"Windows.UI.Xaml.dll");
	if (nullptr != exeMod) {
		TryHookModule(TargetModuleKind::kWindowsTerminalExe, exeMod, false);
	}
	if (nullptr != settingsModelMod) {
		TryHookModule(TargetModuleKind::kSettingsModel, settingsModelMod, false);
	}
	if (nullptr != termControlMod) {
		TryHookModule(TargetModuleKind::kTermControl, termControlMod, false);
	}
	if (nullptr != terminalAppMod) {
		TryHookModule(TargetModuleKind::kTerminalApp, terminalAppMod, false);
	}
	if (nullptr != xamlMod) {
		TryHookModule(TargetModuleKind::kWindowsUiXaml, xamlMod, false);
	}
	UpdateAllModulesFlag();
	if (!g_allModulesHooked.load(std::memory_order_relaxed)) {
		HMODULE kernelBase = GetModuleHandleW(L"kernelbase.dll");
		if (nullptr != kernelBase) {
			auto pLoadLibraryExW = reinterpret_cast<LoadLibraryExW_t>(GetProcAddress(kernelBase, "LoadLibraryExW"));
			if (nullptr != pLoadLibraryExW) {
				WindhawkUtils::SetFunctionHook(pLoadLibraryExW, LoadLibraryExWHook, &g_origLoadLibraryExW);
			}
			auto pLoadPackagedLibrary = reinterpret_cast<LoadPackagedLibrary_t>(GetProcAddress(kernelBase, "LoadPackagedLibrary"));
			if (nullptr != pLoadPackagedLibrary) {
				WindhawkUtils::SetFunctionHook(pLoadPackagedLibrary, LoadPackagedLibraryHook, &g_origLoadPackagedLibrary);
			}
		}
		Wh_Log(L"Registered deferred module load hooks for cold-start initialization");
	}
	return TRUE;
}
void Wh_ModAfterInit() {
	df::wt::feature::layout_persistence::OnModAfterInit();
}
void Wh_ModBeforeUninit() {
	g_uninitializing.store(true, std::memory_order_relaxed);
	df::wt::feature::layout_persistence::OnModBeforeUninit();
}
void Wh_ModSettingsChanged() {
	LoadAllSettings();
}
void Wh_ModUninit() {
	df::wt::feature::layout_persistence::OnModUninit();
	df::wt::feature::tab_drag_reentrancy::OnModUninit();
	Wh_Log(L"Unloaded df-wt");
}
#endif
