// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <vector>
// 2026-12-31 https://github.com/df-windows/windhawk/issues/1
#include "feature/tab_drag_reentrancy/drag_state_tracker.hpp"
#include "support/module_match.hpp"
#include "support/symbol_hook.hpp"
#ifndef WT_MOD_UNIT_TEST
#include <windhawk_utils.h>
namespace df::wt::feature::tab_drag_reentrancy {
using DragEventArgsGetDataViewImpl_t = HRESULT(__fastcall*)(void* pThis, void** ppValue);
using TermControlDragOverHandler_t = void(__fastcall*)(void* pThis, const void* sender, const void* args);
using TerminalPageDtor_t = void(__fastcall*)(void* pThis);
using TerminalPageOnTabDragStarting_t = void(__fastcall*)(void* pThis, const void* sender, const void* args);
using TerminalPageSendDraggedTabToWindow_t = void(__fastcall*)(void* pThis, const void* windowId, UINT32 tabIndex, const void* dragPoint);
using TerminalPageTabDragCompleted_t = void(__fastcall*)(void* pThis, const void* sender, const void* args);
inline DragStateTracker g_dragState;
inline std::atomic<bool> g_blockExternalTerminalDragOver{false};
inline std::atomic<uint64_t> g_skippedTermControlCount{0};
inline std::atomic<uint64_t> g_interceptedDataViewCount{0};
inline DragEventArgsGetDataViewImpl_t g_origDragEventArgsGetDataViewImpl = nullptr;
inline TermControlDragOverHandler_t g_origTermControlDragOverHandler = nullptr;
inline TerminalPageDtor_t g_origTerminalPageDtor = nullptr;
inline TerminalPageOnTabDragStarting_t g_origOnTabDragStarting = nullptr;
inline TerminalPageSendDraggedTabToWindow_t g_origSendDraggedTabToWindow = nullptr;
inline TerminalPageTabDragCompleted_t g_origTabDragCompleted = nullptr;
inline WindowsCreateStringReference_t GetCreateStringReference() {
	static WindowsCreateStringReference_t pFn = []() -> WindowsCreateStringReference_t {
		WindowsCreateStringReference_t resolved = nullptr;
		HMODULE mod = GetModuleHandleW(L"combase.dll");
		if (nullptr == mod) {
			mod = LoadLibraryW(L"combase.dll");
		}
		if (nullptr != mod) {
			resolved = reinterpret_cast<WindowsCreateStringReference_t>(GetProcAddress(mod, "WindowsCreateStringReference"));
		}
		return resolved;
	}();
	return pFn;
}
inline HRESULT __fastcall DragEventArgsGetDataViewImplHook(void* pThis, void** ppValue) {
	HRESULT r = S_OK;
	if (nullptr == ppValue) {
		r = g_origDragEventArgsGetDataViewImpl(pThis, ppValue);
	}
	else {
		IUnknown* cachedView = g_dragState.AcquireDataViewForThread(GetCurrentThreadId());
		if (nullptr == cachedView) {
			r = g_origDragEventArgsGetDataViewImpl(pThis, ppValue);
		}
		else {
			*ppValue = cachedView;
			uint64_t count = g_interceptedDataViewCount.fetch_add(1, std::memory_order_relaxed) + 1;
			Wh_Log(L"[tab_drag_reentrancy] Served in-process IDataPackageView from get_DataViewImpl (count=%llu)", static_cast<unsigned long long>(count));
			r = S_OK;
		}
	}
	return r;
}
inline void __fastcall OnTabDragStartingHook(void* pThis, const void* sender, const void* args) {
	g_origOnTabDragStarting(pThis, sender, args);
	IUnknown* dataView = nullptr;
	bool isAgile = false;
	if (TryCaptureDragDataView(args, GetCreateStringReference(), &dataView, &isAgile)) {
		uint64_t gen = g_dragState.BeginDrag(dataView, pThis, GetCurrentThreadId(), isAgile);
		Wh_Log(L"[tab_drag_reentrancy] Internal tab drag started (gen=%llu, page=%p, agile=%d)", static_cast<unsigned long long>(gen), pThis, isAgile ? 1 : 0);
	}
	else {
		Wh_Log(L"[tab_drag_reentrancy] TabDragStarting did not yield internal tab drag payload (page=%p)", pThis);
	}
}
inline void __fastcall SendDraggedTabToWindowHook(void* pThis, const void* windowId, UINT32 tabIndex, const void* dragPoint) {
	g_origSendDraggedTabToWindow(pThis, windowId, tabIndex, dragPoint);
	if (g_dragState.ClearDrag(pThis, false)) {
		Wh_Log(L"[tab_drag_reentrancy] Internal tab drag cleared in _sendDraggedTabToWindow (page=%p)", pThis);
	}
}
inline void __fastcall TabDragCompletedHook(void* pThis, const void* sender, const void* args) {
	g_origTabDragCompleted(pThis, sender, args);
	if (g_dragState.ClearDrag(pThis, true)) {
		Wh_Log(L"[tab_drag_reentrancy] Internal tab drag cleared in _TabDragCompleted (page=%p)", pThis);
	}
}
inline void __fastcall TermControlDragOverHandlerHook(void* pThis, const void* sender, const void* args) {
	if (ShouldSkipTermControlDragOver(g_blockExternalTerminalDragOver.load(std::memory_order_relaxed), g_dragState, GetCurrentThreadId())) {
		uint64_t count = g_skippedTermControlCount.fetch_add(1, std::memory_order_relaxed) + 1;
		if (1 == count || 0 == (count % 50)) {
			Wh_Log(L"[tab_drag_reentrancy] Skipped TermControl::_DragOverHandler (count=%llu)", static_cast<unsigned long long>(count));
		}
	}
	else {
		g_origTermControlDragOverHandler(pThis, sender, args);
	}
}
inline void __fastcall TerminalPageDtorHook(void* pThis) {
	if (g_dragState.ClearDrag(pThis, false)) {
		Wh_Log(L"[tab_drag_reentrancy] Internal tab drag cleared in ~TerminalPage (page=%p)", pThis);
	}
	g_origTerminalPageDtor(pThis);
}
inline void AppendModuleSymbolHooks(support::TargetModuleKind kind, std::vector<WindhawkUtils::SYMBOL_HOOK>& outHooks) {
	if (support::TargetModuleKind::kTermControl == kind) {
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::DragEventArgs const &)",
				L"public: void __cdecl winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::DragEventArgs const &)",
			},
			&g_origTermControlDragOverHandler,
			TermControlDragOverHandlerHook);
	}
	else if (support::TargetModuleKind::kTerminalApp == kind) {
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_onTabDragStarting(struct winrt::Microsoft::UI::Xaml::Controls::TabView const &,struct winrt::Microsoft::UI::Xaml::Controls::TabViewTabDragStartingEventArgs const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_onTabDragStarting(struct winrt::Microsoft::UI::Xaml::Controls::TabView const &,struct winrt::Microsoft::UI::Xaml::Controls::TabViewTabDragStartingEventArgs const &)",
			},
			&g_origOnTabDragStarting,
			OnTabDragStartingHook);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_TabDragCompleted(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::Foundation::IInspectable const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_TabDragCompleted(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::Foundation::IInspectable const &)",
			},
			&g_origTabDragCompleted,
			TabDragCompletedHook);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_sendDraggedTabToWindow(struct winrt::hstring const &,unsigned int,class std::optional<struct winrt::Windows::Foundation::Point>)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_sendDraggedTabToWindow(struct winrt::hstring const &,unsigned int,class std::optional<struct winrt::Windows::Foundation::Point>)",
			},
			&g_origSendDraggedTabToWindow,
			SendDraggedTabToWindowHook);
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"public: virtual __cdecl winrt::TerminalApp::implementation::TerminalPage::~TerminalPage(void)",
				L"public: __cdecl winrt::TerminalApp::implementation::TerminalPage::~TerminalPage(void)",
			},
			&g_origTerminalPageDtor,
			TerminalPageDtorHook,
			true);
	}
	else if (support::TargetModuleKind::kWindowsUiXaml == kind) {
		outHooks.emplace_back(
			std::initializer_list<std::wstring_view>{
				L"public: long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct Windows::ApplicationModel::DataTransfer::IDataPackageView * *)",
				L"public: virtual long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct Windows::ApplicationModel::DataTransfer::IDataPackageView * *)",
				L"public: long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct ABI::Windows::ApplicationModel::DataTransfer::IDataPackageView * *)",
			},
			&g_origDragEventArgsGetDataViewImpl,
			DragEventArgsGetDataViewImplHook);
	}
}
inline void AppendModuleFallbackTargets(support::TargetModuleKind kind, std::vector<support::FallbackSymbolTarget>& outTargets) {
	if (support::TargetModuleKind::kTermControl == kind) {
		outTargets.push_back({L"TermControl::_DragOverHandler(", reinterpret_cast<void*>(TermControlDragOverHandlerHook), reinterpret_cast<void**>(&g_origTermControlDragOverHandler), false, nullptr != g_origTermControlDragOverHandler});
	}
	else if (support::TargetModuleKind::kTerminalApp == kind) {
		outTargets.push_back({L"TerminalPage::_onTabDragStarting(", reinterpret_cast<void*>(OnTabDragStartingHook), reinterpret_cast<void**>(&g_origOnTabDragStarting), false, nullptr != g_origOnTabDragStarting});
		outTargets.push_back({L"TerminalPage::_TabDragCompleted(", reinterpret_cast<void*>(TabDragCompletedHook), reinterpret_cast<void**>(&g_origTabDragCompleted), false, nullptr != g_origTabDragCompleted});
		outTargets.push_back({L"TerminalPage::_sendDraggedTabToWindow(", reinterpret_cast<void*>(SendDraggedTabToWindowHook), reinterpret_cast<void**>(&g_origSendDraggedTabToWindow), false, nullptr != g_origSendDraggedTabToWindow});
		outTargets.push_back({L"implementation::TerminalPage::~TerminalPage(", reinterpret_cast<void*>(TerminalPageDtorHook), reinterpret_cast<void**>(&g_origTerminalPageDtor), true, nullptr != g_origTerminalPageDtor});
	}
	else if (support::TargetModuleKind::kWindowsUiXaml == kind) {
		outTargets.push_back({L"DirectUI::DragEventArgs::get_DataViewImpl(", reinterpret_cast<void*>(DragEventArgsGetDataViewImplHook), reinterpret_cast<void**>(&g_origDragEventArgsGetDataViewImpl), false, nullptr != g_origDragEventArgsGetDataViewImpl});
	}
}
inline void LoadSettings() {
	g_blockExternalTerminalDragOver.store(0 != Wh_GetIntSetting(L"blockExternalTerminalDragOver"), std::memory_order_relaxed);
}
inline void OnModUninit() {
	g_dragState.ClearDrag(nullptr, true);
	Wh_Log(L"[tab_drag_reentrancy] Unloaded (skippedDragOver=%llu, interceptedDataView=%llu)", static_cast<unsigned long long>(g_skippedTermControlCount.load(std::memory_order_relaxed)), static_cast<unsigned long long>(g_interceptedDataViewCount.load(std::memory_order_relaxed)));
}
}
#endif
