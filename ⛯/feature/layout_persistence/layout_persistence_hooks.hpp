// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#pragma once
#include <windows.h>
#include <unknwn.h>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>
// 2026-12-31 https://github.com/df-windows/windhawk/issues/1
#include "feature/layout_persistence/persistence_scheduler.hpp"
#include "support/module_match.hpp"
#include "support/symbol_hook.hpp"
#ifndef WT_MOD_UNIT_TEST
#include <windhawk_utils.h>
namespace df::wt::feature::layout_persistence {
constexpr UINT kWmCloseTerminalWindow = WM_USER;
constexpr UINT kMsgArmTimers = WM_APP + 0x3DF0;
constexpr UINT kMsgScheduleDebounce = WM_APP + 0x3DF1;
constexpr UINT kMsgCleanupTimers = WM_APP + 0x3DF2;
constexpr UINT_PTR kPeriodicTimerId = 0xDF570001u;
constexpr UINT_PTR kDebounceTimerId = 0xDF570002u;
using ApplicationStateSharedInstance_t = IUnknown**(__fastcall*)(IUnknown** outState);
using GetCurrentPackageFamilyName_t = LONG(WINAPI*)(UINT32* packageFamilyNameLength, PWSTR packageFamilyName);
using TerminalPageBoolMethod_t = void(__fastcall*)(void* pThis, bool flag);
using TerminalPageEventHandler_t = void(__fastcall*)(void* pThis, const void* sender, const void* args);
using TerminalPageHStringMethod_t = void(__fastcall*)(void* pThis, const void* hstrRef);
using TerminalPageSplitPane_t = void(__fastcall*)(void* pThis, const void* tab, int32_t splitDirection, float splitSize, void* newPane);
using WindowEmperorCreateMessageWindow_t = void(__fastcall*)(void* pThis, PCWSTR className);
using WindowEmperorCreateNewWindow_t = void(__fastcall*)(void* pThis, void* args);
using WindowEmperorFinalizeSessionPersistence_t = void(__fastcall*)(const void* pThis);
using WindowEmperorMessageHandler_t = LRESULT(__fastcall*)(void* pThis, HWND window, UINT message, WPARAM wParam, LPARAM lParam);
using WindowEmperorPersistState_t = void(__fastcall*)(const void* pThis, IUnknown* const* stateRef);
using WindowEmperorSetupSessionPersistence_t = void(__fastcall*)(void* pThis, bool enabled);
using WindowEmperorWndProc_t = LRESULT(CALLBACK*)(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
inline SRWLOCK g_stateLock = SRWLOCK_INIT;
inline PersistenceScheduler g_scheduler;
inline void* g_emperor = nullptr;
inline HWND g_emperorHwnd = nullptr;
inline bool g_sawColdStartCreate = false;
inline std::atomic<bool> g_uninitializing{false};
inline ApplicationStateSharedInstance_t g_origApplicationStateSharedInstance = nullptr;
inline TerminalPageEventHandler_t g_origOnTabItemsChanged = nullptr;
inline TerminalPageEventHandler_t g_origOnTabSelectionChanged = nullptr;
inline TerminalPageSplitPane_t g_origSplitPane = nullptr;
inline TerminalPageEventHandler_t g_origHandleRenameTab = nullptr;
inline TerminalPageEventHandler_t g_origOnTabStripDrop = nullptr;
inline TerminalPageHStringMethod_t g_origRequestWindowRename = nullptr;
inline TerminalPageBoolMethod_t g_origSetFullscreen = nullptr;
inline TerminalPageBoolMethod_t g_origSetFocusMode = nullptr;
inline WindowEmperorCreateMessageWindow_t g_origCreateMessageWindow = nullptr;
inline WindowEmperorCreateNewWindow_t g_origCreateNewWindow = nullptr;
inline WindowEmperorFinalizeSessionPersistence_t g_origFinalizeSessionPersistence = nullptr;
inline WindowEmperorMessageHandler_t g_origMessageHandler = nullptr;
inline WindowEmperorPersistState_t g_origPersistState = nullptr;
inline WindowEmperorSetupSessionPersistence_t g_origSetupSessionPersistence = nullptr;
inline WindowEmperorWndProc_t g_origWndProc = nullptr;
struct WindowCountContext {
	DWORD processId;
	uint32_t count;
};
struct EmperorSearchContext {
	DWORD processId;
	LONG_PTR targetWndProc;
	HWND foundHwnd;
	void* foundEmperor;
};
inline BOOL CALLBACK CountTerminalWindowsProc(HWND hwnd, LPARAM lParam) {
	auto* ctx = reinterpret_cast<WindowCountContext*>(lParam);
	DWORD pid = 0;
	GetWindowThreadProcessId(hwnd, &pid);
	if (pid == ctx->processId) {
		wchar_t cls[64]{};
		int len = GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
		if (0 < len && support::EqualsInsensitive(std::wstring_view(cls, static_cast<size_t>(len)), L"CASCADIA_HOSTING_WINDOW_CLASS")) {
			++ctx->count;
		}
	}
	return TRUE;
}
inline uint32_t CountActiveTerminalWindows() {
	WindowCountContext ctx{GetCurrentProcessId(), 0};
	EnumWindows(CountTerminalWindowsProc, reinterpret_cast<LPARAM>(&ctx));
	return ctx.count;
}
inline BOOL CALLBACK FindEmperorWindowProc(HWND hwnd, LPARAM lParam) {
	BOOL r = TRUE;
	auto* ctx = reinterpret_cast<EmperorSearchContext*>(lParam);
	DWORD pid = 0;
	GetWindowThreadProcessId(hwnd, &pid);
	if (pid == ctx->processId) {
		LONG_PTR wndProc = GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
		LONG_PTR userData = GetWindowLongPtrW(hwnd, GWLP_USERDATA);
		if (0 != userData && 0 != ctx->targetWndProc && wndProc == ctx->targetWndProc) {
			ctx->foundHwnd = hwnd;
			ctx->foundEmperor = reinterpret_cast<void*>(userData);
			r = FALSE;
		}
	}
	return r;
}
inline std::wstring ResolveLocalStateDirectory() {
	std::wstring r;
	wchar_t localAppData[MAX_PATH]{};
	DWORD envLen = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, ARRAYSIZE(localAppData));
	if (0 < envLen && envLen < ARRAYSIZE(localAppData)) {
		std::wstring base(localAppData, envLen);
		HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
		auto pGetPfn = (nullptr != kernel32) ? reinterpret_cast<GetCurrentPackageFamilyName_t>(GetProcAddress(kernel32, "GetCurrentPackageFamilyName")) : nullptr;
		UINT32 pfnLen = 0;
		if (nullptr != pGetPfn && ERROR_INSUFFICIENT_BUFFER == pGetPfn(&pfnLen, nullptr) && 1 < pfnLen) {
			std::wstring pfn(pfnLen, L'\0');
			if (ERROR_SUCCESS == pGetPfn(&pfnLen, pfn.data())) {
				if (!pfn.empty() && L'\0' == pfn.back()) {
					pfn.pop_back();
				}
				r = base + L"\\Packages\\" + pfn + L"\\LocalState";
			}
		}
		if (r.empty()) {
			r = base + L"\\Microsoft\\Windows Terminal";
		}
	}
	return r;
}
inline void FlushSingleFileToDisk(const std::wstring& path) {
	HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (INVALID_HANDLE_VALUE != h) {
		FlushFileBuffers(h);
		CloseHandle(h);
	}
}
inline void FlushStateFilesIfEnabled() {
	bool shouldFlush = false;
	AcquireSRWLockShared(&g_stateLock);
	shouldFlush = g_scheduler.Config().flushToDisk;
	ReleaseSRWLockShared(&g_stateLock);
	if (shouldFlush) {
		static std::wstring s_stateDir = ResolveLocalStateDirectory();
		if (!s_stateDir.empty()) {
			FlushSingleFileToDisk(s_stateDir + L"\\elevated-state.json");
			FlushSingleFileToDisk(s_stateDir + L"\\state.json");
		}
	}
}
inline bool IsUserInteractionActive() {
	bool leftDown = (0 != (GetKeyState(VK_LBUTTON) & 0x8000));
	bool rightDown = (0 != (GetKeyState(VK_RBUTTON) & 0x8000));
	bool hasCapture = (nullptr != GetCapture());
	return leftDown || rightDown || hasCapture;
}
inline void BindEmperorIfNeeded(void* emperor, HWND hwnd, bool isColdStart) {
	bool newlyBound = false;
	AcquireSRWLockExclusive(&g_stateLock);
	if (nullptr != emperor && nullptr != hwnd) {
		if (g_emperor != emperor || g_emperorHwnd != hwnd) {
			g_emperor = emperor;
			g_emperorHwnd = hwnd;
			g_scheduler.MarkAttached(GetTickCount64(), isColdStart);
			newlyBound = true;
		}
	}
	ReleaseSRWLockExclusive(&g_stateLock);
	if (newlyBound) {
		Wh_Log(L"[layout_persistence] Attached to WindowEmperor (%p, hwnd=%p, coldStart=%d)", emperor, hwnd, isColdStart ? 1 : 0);
	}
}
inline void ArmPeriodicTimerOnUiThread(HWND hwnd) {
	if (nullptr != hwnd && !g_uninitializing.load(std::memory_order_relaxed)) {
		uint32_t intervalMs = 0;
		AcquireSRWLockShared(&g_stateLock);
		intervalMs = g_scheduler.PeriodicTimerIntervalMs();
		ReleaseSRWLockShared(&g_stateLock);
		if (0 < intervalMs) {
			SetTimer(hwnd, kPeriodicTimerId, intervalMs, nullptr);
			Wh_Log(L"[layout_persistence] Armed Win32 periodic timer (hwnd=%p, intervalMs=%u)", hwnd, intervalMs);
		}
		else {
			KillTimer(hwnd, kPeriodicTimerId);
			Wh_Log(L"[layout_persistence] Stopped Win32 periodic timer (hwnd=%p)", hwnd);
		}
	}
}
inline void ScheduleDebouncedPersist(PCWSTR reason) {
	if (!g_uninitializing.load(std::memory_order_relaxed)) {
		HWND targetHwnd = nullptr;
		uint32_t delayMs = 0;
		AcquireSRWLockExclusive(&g_stateLock);
		targetHwnd = g_emperorHwnd;
		if (nullptr != targetHwnd) {
			delayMs = g_scheduler.OnLayoutChanged(GetTickCount64());
		}
		ReleaseSRWLockExclusive(&g_stateLock);
		if (nullptr != targetHwnd && 0 < delayMs) {
			PostMessageW(targetHwnd, kMsgScheduleDebounce, static_cast<WPARAM>(delayMs), 0);
			Wh_Log(L"[layout_persistence] Scheduled debounced save (reason=%s, delayMs=%u)", reason, delayMs);
		}
	}
}
struct PersistScopeGuard {
	bool succeeded = false;
	PersistScopeGuard() {
		AcquireSRWLockExclusive(&g_stateLock);
		g_scheduler.EnterPersist();
		ReleaseSRWLockExclusive(&g_stateLock);
	}
	~PersistScopeGuard() {
		AcquireSRWLockExclusive(&g_stateLock);
		g_scheduler.LeavePersist(GetTickCount64(), succeeded);
		ReleaseSRWLockExclusive(&g_stateLock);
	}
};
inline void TryExecutePersistOnUiThread(HWND hwnd, bool isPeriodic) {
	if (!g_uninitializing.load(std::memory_order_relaxed) && nullptr != g_origPersistState && nullptr != g_origApplicationStateSharedInstance) {
		uint32_t windowCount = CountActiveTerminalWindows();
		bool interactionActive = IsUserInteractionActive();
		void* emperor = nullptr;
		PersistDecision decision{};
		AcquireSRWLockExclusive(&g_stateLock);
		emperor = g_emperor;
		if (nullptr != emperor) {
			decision = g_scheduler.EvaluatePersist(isPeriodic, GetTickCount64(), windowCount, interactionActive);
		}
		ReleaseSRWLockExclusive(&g_stateLock);
		if (decision.shouldPersist && nullptr != emperor) {
			IUnknown* rawState = nullptr;
			bool persisted = false;
			{
				PersistScopeGuard guard;
				g_origApplicationStateSharedInstance(&rawState);
				if (nullptr != rawState) {
					g_origPersistState(emperor, &rawState);
					rawState->Release();
					rawState = nullptr;
					guard.succeeded = true;
					persisted = true;
				}
			}
			if (persisted) {
				FlushStateFilesIfEnabled();
				PersistenceStats stats{};
				AcquireSRWLockShared(&g_stateLock);
				stats = g_scheduler.Stats();
				ReleaseSRWLockShared(&g_stateLock);
				Wh_Log(L"[layout_persistence] Persisted layout (trigger=%s, windows=%u, total=%llu)", isPeriodic ? L"periodic" : L"event", windowCount, static_cast<unsigned long long>(stats.persistCount));
			}
		}
		else if (decision.shouldScheduleRetry && 0 < decision.retryDelayMs && nullptr != hwnd) {
			SetTimer(hwnd, kDebounceTimerId, decision.retryDelayMs, nullptr);
			Wh_Log(L"[layout_persistence] Deferred layout persist (reason=%d, retryMs=%u, windows=%u)", static_cast<int>(decision.skipReason), decision.retryDelayMs, windowCount);
		}
	}
}
inline void __fastcall WindowEmperorCreateMessageWindowHook(void* pThis, PCWSTR className) {
	g_origCreateMessageWindow(pThis, className);
	AcquireSRWLockExclusive(&g_stateLock);
	g_sawColdStartCreate = true;
	ReleaseSRWLockExclusive(&g_stateLock);
	EmperorSearchContext ctx{GetCurrentProcessId(), reinterpret_cast<LONG_PTR>(g_origWndProc), nullptr, nullptr};
	if (0 != ctx.targetWndProc) {
		EnumWindows(FindEmperorWindowProc, reinterpret_cast<LPARAM>(&ctx));
	}
	if (nullptr != ctx.foundHwnd) {
		BindEmperorIfNeeded(pThis, ctx.foundHwnd, true);
		ArmPeriodicTimerOnUiThread(ctx.foundHwnd);
	}
}
inline void __fastcall WindowEmperorCreateNewWindowHook(void* pThis, void* args) {
	g_origCreateNewWindow(pThis, args);
	ScheduleDebouncedPersist(L"CreateNewWindow");
}
inline void __fastcall WindowEmperorFinalizeSessionPersistenceHook(const void* pThis) {
	HWND hwnd = nullptr;
	AcquireSRWLockExclusive(&g_stateLock);
	g_scheduler.MarkShuttingDown();
	hwnd = g_emperorHwnd;
	ReleaseSRWLockExclusive(&g_stateLock);
	if (nullptr != hwnd) {
		KillTimer(hwnd, kPeriodicTimerId);
		KillTimer(hwnd, kDebounceTimerId);
	}
	g_origFinalizeSessionPersistence(pThis);
	FlushStateFilesIfEnabled();
}
inline LRESULT __fastcall WindowEmperorMessageHandlerHook(void* pThis, HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
	LRESULT r = 0;
	bool handled = false;
	if (!g_uninitializing.load(std::memory_order_relaxed) && nullptr != pThis && nullptr != window) {
		bool needBind = false;
		bool coldStart = false;
		AcquireSRWLockShared(&g_stateLock);
		needBind = (nullptr == g_emperorHwnd);
		coldStart = g_sawColdStartCreate;
		ReleaseSRWLockShared(&g_stateLock);
		if (needBind) {
			BindEmperorIfNeeded(pThis, window, coldStart);
			ArmPeriodicTimerOnUiThread(window);
		}
	}
	if (kMsgArmTimers == message) {
		ArmPeriodicTimerOnUiThread(window);
		handled = true;
	}
	else if (kMsgScheduleDebounce == message) {
		if (!g_uninitializing.load(std::memory_order_relaxed)) {
			UINT delayMs = static_cast<UINT>(wParam);
			if (0 < delayMs) {
				SetTimer(window, kDebounceTimerId, delayMs, nullptr);
			}
		}
		handled = true;
	}
	else if (kMsgCleanupTimers == message) {
		KillTimer(window, kPeriodicTimerId);
		KillTimer(window, kDebounceTimerId);
		handled = true;
	}
	else if (WM_TIMER == message && kDebounceTimerId == wParam) {
		KillTimer(window, kDebounceTimerId);
		TryExecutePersistOnUiThread(window, false);
		handled = true;
	}
	else if (WM_TIMER == message && kPeriodicTimerId == wParam) {
		TryExecutePersistOnUiThread(window, true);
		handled = true;
	}
	else if (WM_ENDSESSION == message || WM_DESTROY == message || WM_NCDESTROY == message) {
		AcquireSRWLockExclusive(&g_stateLock);
		g_scheduler.MarkShuttingDown();
		ReleaseSRWLockExclusive(&g_stateLock);
		KillTimer(window, kPeriodicTimerId);
		KillTimer(window, kDebounceTimerId);
	}
	if (!handled) {
		r = g_origMessageHandler(pThis, window, message, wParam, lParam);
		if (kWmCloseTerminalWindow == message) {
			ScheduleDebouncedPersist(L"WM_CLOSE_TERMINAL_WINDOW");
		}
	}
	return r;
}
inline void __fastcall WindowEmperorPersistStateHook(const void* pThis, IUnknown* const* stateRef) {
	bool persisted = false;
	{
		PersistScopeGuard guard;
		g_origPersistState(pThis, stateRef);
		guard.succeeded = true;
		persisted = true;
	}
	if (persisted) {
		FlushStateFilesIfEnabled();
	}
}
inline void __fastcall WindowEmperorSetupSessionPersistenceHook(void* pThis, bool enabled) {
	g_origSetupSessionPersistence(pThis, enabled);
	HWND hwnd = nullptr;
	AcquireSRWLockExclusive(&g_stateLock);
	g_scheduler.SetSessionPersistenceEnabled(enabled);
	hwnd = g_emperorHwnd;
	ReleaseSRWLockExclusive(&g_stateLock);
	if (nullptr != hwnd) {
		PostMessageW(hwnd, kMsgArmTimers, 0, 0);
	}
	Wh_Log(L"[layout_persistence] Observed _setupSessionPersistence(enabled=%d)", enabled ? 1 : 0);
}
inline void __fastcall OnTabItemsChangedHook(void* pThis, const void* sender, const void* args) {
	g_origOnTabItemsChanged(pThis, sender, args);
	ScheduleDebouncedPersist(L"TabItemsChanged");
}
inline void __fastcall OnTabSelectionChangedHook(void* pThis, const void* sender, const void* args) {
	g_origOnTabSelectionChanged(pThis, sender, args);
	ScheduleDebouncedPersist(L"TabSelectionChanged");
}
inline void __fastcall SplitPaneHook(void* pThis, const void* tab, int32_t splitDirection, float splitSize, void* newPane) {
	g_origSplitPane(pThis, tab, splitDirection, splitSize, newPane);
	ScheduleDebouncedPersist(L"SplitPane");
}
inline void __fastcall HandleRenameTabHook(void* pThis, const void* sender, const void* args) {
	g_origHandleRenameTab(pThis, sender, args);
	ScheduleDebouncedPersist(L"RenameTab");
}
inline void __fastcall OnTabStripDropHook(void* pThis, const void* sender, const void* args) {
	g_origOnTabStripDrop(pThis, sender, args);
	ScheduleDebouncedPersist(L"TabStripDrop");
}
inline void __fastcall RequestWindowRenameHook(void* pThis, const void* newName) {
	g_origRequestWindowRename(pThis, newName);
	ScheduleDebouncedPersist(L"RenameWindow");
}
inline void __fastcall SetFullscreenHook(void* pThis, bool newFullscreen) {
	g_origSetFullscreen(pThis, newFullscreen);
	ScheduleDebouncedPersist(L"SetFullscreen");
}
inline void __fastcall SetFocusModeHook(void* pThis, bool inFocusMode) {
	g_origSetFocusMode(pThis, inFocusMode);
	ScheduleDebouncedPersist(L"SetFocusMode");
}
inline void AppendModuleSymbolHooks(support::TargetModuleKind kind, std::vector<WindhawkUtils::SYMBOL_HOOK>& outHooks) {
	if (support::TargetModuleKind::kWindowsTerminalExe == kind) {
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl WindowEmperor::_createMessageWindow(wchar_t const *)",
				L"public: void __cdecl WindowEmperor::_createMessageWindow(wchar_t const *)",
			},
			&g_origCreateMessageWindow,
			WindowEmperorCreateMessageWindowHook);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: static __int64 __cdecl WindowEmperor::_wndProc(struct HWND__ *,unsigned int,unsigned __int64,__int64)",
				L"public: static __int64 __cdecl WindowEmperor::_wndProc(struct HWND__ *,unsigned int,unsigned __int64,__int64)",
			},
			&g_origWndProc,
			nullptr);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: __int64 __cdecl WindowEmperor::_messageHandler(struct HWND__ *,unsigned int,unsigned __int64,__int64)",
				L"public: __int64 __cdecl WindowEmperor::_messageHandler(struct HWND__ *,unsigned int,unsigned __int64,__int64)",
			},
			&g_origMessageHandler,
			WindowEmperorMessageHandlerHook);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl WindowEmperor::_persistState(struct winrt::Microsoft::Terminal::Settings::Model::ApplicationState const &)const ",
				L"private: void __cdecl WindowEmperor::_persistState(struct winrt::Microsoft::Terminal::Settings::Model::ApplicationState const &)const",
				L"public: void __cdecl WindowEmperor::_persistState(struct winrt::Microsoft::Terminal::Settings::Model::ApplicationState const &)const ",
				L"public: void __cdecl WindowEmperor::_persistState(struct winrt::Microsoft::Terminal::Settings::Model::ApplicationState const &)const",
			},
			&g_origPersistState,
			WindowEmperorPersistStateHook);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl WindowEmperor::_setupSessionPersistence(bool)",
				L"public: void __cdecl WindowEmperor::_setupSessionPersistence(bool)",
			},
			&g_origSetupSessionPersistence,
			WindowEmperorSetupSessionPersistenceHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl WindowEmperor::_finalizeSessionPersistence(void)const ",
				L"private: void __cdecl WindowEmperor::_finalizeSessionPersistence(void)const",
				L"public: void __cdecl WindowEmperor::_finalizeSessionPersistence(void)const ",
				L"public: void __cdecl WindowEmperor::_finalizeSessionPersistence(void)const",
			},
			&g_origFinalizeSessionPersistence,
			WindowEmperorFinalizeSessionPersistenceHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"public: void __cdecl WindowEmperor::CreateNewWindow(struct winrt::TerminalApp::WindowRequestedArgs)",
			},
			&g_origCreateNewWindow,
			WindowEmperorCreateNewWindowHook,
			true);
	}
	else if (support::TargetModuleKind::kSettingsModel == kind) {
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"public: static struct winrt::Microsoft::Terminal::Settings::Model::ApplicationState __cdecl winrt::Microsoft::Terminal::Settings::Model::implementation::ApplicationState::SharedInstance(void)",
			},
			&g_origApplicationStateSharedInstance,
			nullptr);
	}
	else if (support::TargetModuleKind::kTerminalApp == kind) {
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_OnTabItemsChanged(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::Foundation::Collections::IVectorChangedEventArgs const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_OnTabItemsChanged(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::Foundation::Collections::IVectorChangedEventArgs const &)",
			},
			&g_origOnTabItemsChanged,
			OnTabItemsChangedHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_OnTabSelectionChanged(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::Controls::SelectionChangedEventArgs const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_OnTabSelectionChanged(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::Controls::SelectionChangedEventArgs const &)",
			},
			&g_origOnTabSelectionChanged,
			OnTabSelectionChangedHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_SplitPane(struct winrt::com_ptr<struct winrt::TerminalApp::implementation::Tab> const &,enum winrt::Microsoft::Terminal::Settings::Model::SplitDirection,float,class std::shared_ptr<class Pane>)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_SplitPane(struct winrt::com_ptr<struct winrt::TerminalApp::implementation::Tab> const &,enum winrt::Microsoft::Terminal::Settings::Model::SplitDirection,float,class std::shared_ptr<class Pane>)",
			},
			&g_origSplitPane,
			SplitPaneHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_HandleRenameTab(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Microsoft::Terminal::Settings::Model::ActionEventArgs const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_HandleRenameTab(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Microsoft::Terminal::Settings::Model::ActionEventArgs const &)",
			},
			&g_origHandleRenameTab,
			HandleRenameTabHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_onTabStripDrop(struct winrt::Windows::Foundation::IInspectable,struct winrt::Windows::UI::Xaml::DragEventArgs)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_onTabStripDrop(struct winrt::Windows::Foundation::IInspectable,struct winrt::Windows::UI::Xaml::DragEventArgs)",
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_onTabStripDrop(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::DragEventArgs const &)",
			},
			&g_origOnTabStripDrop,
			OnTabStripDropHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_RequestWindowRename(struct winrt::hstring const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_RequestWindowRename(struct winrt::hstring const &)",
			},
			&g_origRequestWindowRename,
			RequestWindowRenameHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::SetFullscreen(bool)",
			},
			&g_origSetFullscreen,
			SetFullscreenHook,
			true);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::SetFocusMode(bool)",
			},
			&g_origSetFocusMode,
			SetFocusModeHook,
			true);
	}
}
inline void AppendModuleFallbackTargets(support::TargetModuleKind kind, std::vector<support::FallbackSymbolTarget>& outTargets) {
	if (support::TargetModuleKind::kWindowsTerminalExe == kind) {
		outTargets.push_back({L"WindowEmperor::_createMessageWindow(", reinterpret_cast<void*>(WindowEmperorCreateMessageWindowHook), reinterpret_cast<void**>(&g_origCreateMessageWindow), false, nullptr != g_origCreateMessageWindow});
		outTargets.push_back({L"WindowEmperor::_wndProc(", nullptr, reinterpret_cast<void**>(&g_origWndProc), false, nullptr != g_origWndProc});
		outTargets.push_back({L"WindowEmperor::_messageHandler(", reinterpret_cast<void*>(WindowEmperorMessageHandlerHook), reinterpret_cast<void**>(&g_origMessageHandler), false, nullptr != g_origMessageHandler});
		outTargets.push_back({L"WindowEmperor::_persistState(", reinterpret_cast<void*>(WindowEmperorPersistStateHook), reinterpret_cast<void**>(&g_origPersistState), false, nullptr != g_origPersistState});
		outTargets.push_back({L"WindowEmperor::_setupSessionPersistence(", reinterpret_cast<void*>(WindowEmperorSetupSessionPersistenceHook), reinterpret_cast<void**>(&g_origSetupSessionPersistence), true, nullptr != g_origSetupSessionPersistence});
		outTargets.push_back({L"WindowEmperor::_finalizeSessionPersistence(", reinterpret_cast<void*>(WindowEmperorFinalizeSessionPersistenceHook), reinterpret_cast<void**>(&g_origFinalizeSessionPersistence), true, nullptr != g_origFinalizeSessionPersistence});
		outTargets.push_back({L"WindowEmperor::CreateNewWindow(", reinterpret_cast<void*>(WindowEmperorCreateNewWindowHook), reinterpret_cast<void**>(&g_origCreateNewWindow), true, nullptr != g_origCreateNewWindow});
	}
	else if (support::TargetModuleKind::kSettingsModel == kind) {
		outTargets.push_back({L"implementation::ApplicationState::SharedInstance(", nullptr, reinterpret_cast<void**>(&g_origApplicationStateSharedInstance), false, nullptr != g_origApplicationStateSharedInstance});
	}
	else if (support::TargetModuleKind::kTerminalApp == kind) {
		outTargets.push_back({L"TerminalPage::_OnTabItemsChanged(", reinterpret_cast<void*>(OnTabItemsChangedHook), reinterpret_cast<void**>(&g_origOnTabItemsChanged), true, nullptr != g_origOnTabItemsChanged});
		outTargets.push_back({L"TerminalPage::_OnTabSelectionChanged(", reinterpret_cast<void*>(OnTabSelectionChangedHook), reinterpret_cast<void**>(&g_origOnTabSelectionChanged), true, nullptr != g_origOnTabSelectionChanged});
		outTargets.push_back({L"TerminalPage::_SplitPane(struct winrt::com_ptr<", reinterpret_cast<void*>(SplitPaneHook), reinterpret_cast<void**>(&g_origSplitPane), true, nullptr != g_origSplitPane});
		outTargets.push_back({L"TerminalPage::_HandleRenameTab(", reinterpret_cast<void*>(HandleRenameTabHook), reinterpret_cast<void**>(&g_origHandleRenameTab), true, nullptr != g_origHandleRenameTab});
		outTargets.push_back({L"TerminalPage::_onTabStripDrop(", reinterpret_cast<void*>(OnTabStripDropHook), reinterpret_cast<void**>(&g_origOnTabStripDrop), true, nullptr != g_origOnTabStripDrop});
		outTargets.push_back({L"TerminalPage::_RequestWindowRename(", reinterpret_cast<void*>(RequestWindowRenameHook), reinterpret_cast<void**>(&g_origRequestWindowRename), true, nullptr != g_origRequestWindowRename});
		outTargets.push_back({L"TerminalPage::SetFullscreen(", reinterpret_cast<void*>(SetFullscreenHook), reinterpret_cast<void**>(&g_origSetFullscreen), true, nullptr != g_origSetFullscreen});
		outTargets.push_back({L"TerminalPage::SetFocusMode(", reinterpret_cast<void*>(SetFocusModeHook), reinterpret_cast<void**>(&g_origSetFocusMode), true, nullptr != g_origSetFocusMode});
	}
}
inline void LoadSettings() {
	int rawInterval = Wh_GetIntSetting(L"layoutPersistIntervalSeconds");
	int rawDebounce = Wh_GetIntSetting(L"layoutPersistDebounceMs");
	int rawGrace = Wh_GetIntSetting(L"layoutPersistStartupGraceSeconds");
	bool rawFlush = (0 != Wh_GetIntSetting(L"layoutPersistFlushToDisk"));
	PersistenceConfig cfg = NormalizeConfig(rawInterval, rawDebounce, rawGrace, rawFlush);
	HWND hwnd = nullptr;
	AcquireSRWLockExclusive(&g_stateLock);
	g_scheduler.Configure(cfg);
	hwnd = g_emperorHwnd;
	ReleaseSRWLockExclusive(&g_stateLock);
	Wh_Log(L"[layout_persistence] Loaded settings (intervalSec=%u, debounceMs=%u, startupGraceSec=%u, flush=%d)", cfg.periodicIntervalSeconds, cfg.debounceMs, cfg.startupGraceSeconds, cfg.flushToDisk ? 1 : 0);
	if (nullptr != hwnd) {
		PostMessageW(hwnd, kMsgArmTimers, 0, 0);
	}
}
inline void OnModAfterInit() {
	if (nullptr != g_origWndProc && !g_uninitializing.load(std::memory_order_relaxed)) {
		EmperorSearchContext ctx{GetCurrentProcessId(), reinterpret_cast<LONG_PTR>(g_origWndProc), nullptr, nullptr};
		EnumWindows(FindEmperorWindowProc, reinterpret_cast<LPARAM>(&ctx));
		if (nullptr != ctx.foundHwnd && nullptr != ctx.foundEmperor) {
			BindEmperorIfNeeded(ctx.foundEmperor, ctx.foundHwnd, false);
			PostMessageW(ctx.foundHwnd, kMsgArmTimers, 0, 0);
		}
	}
}
inline void OnModBeforeUninit() {
	g_uninitializing.store(true, std::memory_order_relaxed);
	HWND hwnd = nullptr;
	AcquireSRWLockExclusive(&g_stateLock);
	g_scheduler.MarkShuttingDown();
	hwnd = g_emperorHwnd;
	ReleaseSRWLockExclusive(&g_stateLock);
	if (nullptr != hwnd && IsWindow(hwnd)) {
		SendMessageTimeoutW(hwnd, kMsgCleanupTimers, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 500, nullptr);
	}
}
inline void OnModUninit() {
	PersistenceStats stats{};
	AcquireSRWLockExclusive(&g_stateLock);
	stats = g_scheduler.Stats();
	g_emperor = nullptr;
	g_emperorHwnd = nullptr;
	ReleaseSRWLockExclusive(&g_stateLock);
	Wh_Log(L"[layout_persistence] Unloaded (persisted=%llu, periodicTicks=%llu, eventTriggers=%llu, skipped=%llu)", static_cast<unsigned long long>(stats.persistCount), static_cast<unsigned long long>(stats.periodicTriggerCount), static_cast<unsigned long long>(stats.eventTriggerCount), static_cast<unsigned long long>(stats.skippedCount));
}
}
#endif
