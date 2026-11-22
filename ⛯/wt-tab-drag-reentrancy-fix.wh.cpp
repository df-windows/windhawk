// ==WindhawkMod==
// @id              wt-tab-drag-reentrancy-fix
// @name            Windows Terminal Tab Drag Reentrancy Fix
// @description     Prevents 0xc000027b XAML COM reentrancy crashes during tab drag-and-drop in Windows Terminal
// @version         1.0.0
// @author          Dmitrii Fediuk
// @github          https://github.com/dmitrii-fediuk
// @include         WindowsTerminal.exe
// @architecture    x86-64
// ==/WindhawkMod==
// ==WindhawkModReadme==
/*
# Windows Terminal Tab Drag Reentrancy Fix
Fixes `0xc000027b` (`Windows.UI.Xaml.dll!CXcpDispatcher::OnReentrancyProtectedWindowMessage`, microsoft/terminal#20512) during tab drag-and-drop in Windows Terminal:
1. Tracks internal tab drags from `TerminalPage::_onTabDragStarting` until `TerminalPage::_TabDragCompleted`, `TerminalPage::_sendDraggedTabToWindow`, or `TerminalPage::~TerminalPage`.
2. Captures an in-process `IDataPackageView` snapshot directly from `TabViewTabDragStartingEventArgs::Data()->GetView()` before OLE drag-and-drop enters `DataExchange.dll`.
3. Short-circuits `TermControl::_DragOverHandler` while an internal tab drag is active (and optionally for external drags via settings).
4. Serves the in-process `IDataPackageView` from `DirectUI::DragEventArgs::get_DataViewImpl` during internal tab drags so `TerminalPage::_onTabStripDragOver` and `TerminalPage::_onTabStripDrop` never invoke synchronous cross-apartment COM RPC through `DataExchange!DropTargetInternal::DragInfo::get_Data`.
*/
// ==/WindhawkModReadme==
// ==WindhawkModSettings==
/*
- blockExternalTerminalDragOver: false
  $name: Block external drag-over on terminal canvas
  $description: Also skip TermControl::_DragOverHandler for external Explorer file/text drags (mitigates GH#20515; disables dropping files/text onto terminal content)
*/
// ==/WindhawkModSettings==
#include <windows.h>
#include <unknwn.h>
#include <atomic>
#include <cstdint>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>
#ifndef WT_MOD_UNIT_TEST
#include <windhawk_utils.h>
#endif
namespace {
constexpr GUID kIidIAgileObject = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};
constexpr GUID kIidIDataPackage = {0x61ebf5c7, 0xefea, 0x4346, {0x95, 0x54, 0x98, 0x1d, 0x7e, 0x19, 0x8f, 0xfe}};
constexpr GUID kIidIDataPackageView = {0x7b840471, 0x5900, 0x4d85, {0xa9, 0x0b, 0x10, 0xcb, 0x85, 0xfe, 0x35, 0x52}};
constexpr GUID kIidIMapViewHStringInspectable = {0xbb78502a, 0xf79d, 0x54fa, {0x92, 0xc9, 0x90, 0xc5, 0x03, 0x9f, 0xdf, 0x7e}};
using HStringRaw = void*;
struct HStringHeaderRaw {
	union {
		void* reserved1;
		char reserved2[24];
	} reserved;
};
using WindowsCreateStringReference_t = HRESULT(WINAPI*)(PCWSTR sourceString, UINT32 length, HStringHeaderRaw* hstringHeader, HStringRaw* string);
struct IInspectableRaw : IUnknown {
	virtual HRESULT STDMETHODCALLTYPE GetIids(ULONG* iidCount, GUID** iids) = 0;
	virtual HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HStringRaw* className) = 0;
	virtual HRESULT STDMETHODCALLTYPE GetTrustLevel(int* trustLevel) = 0;
};
struct IDataPackageViewRaw : IInspectableRaw {
	virtual HRESULT STDMETHODCALLTYPE get_Properties(IUnknown** value) = 0;
};
struct IDataPackageRaw : IInspectableRaw {
	virtual HRESULT STDMETHODCALLTYPE GetView(IDataPackageViewRaw** result) = 0;
	virtual HRESULT STDMETHODCALLTYPE get_Properties(IUnknown** value) = 0;
};
struct IMapViewHStringInspectableRaw : IInspectableRaw {
	virtual HRESULT STDMETHODCALLTYPE Lookup(HStringRaw key, IUnknown** value) = 0;
	virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* size) = 0;
	virtual HRESULT STDMETHODCALLTYPE HasKey(HStringRaw key, BYTE* found) = 0;
	virtual HRESULT STDMETHODCALLTYPE Split(IUnknown** first, IUnknown** second) = 0;
};
struct ITabViewTabDragStartingEventArgsRaw : IInspectableRaw {
	virtual HRESULT STDMETHODCALLTYPE get_Cancel(BYTE* value) = 0;
	virtual HRESULT STDMETHODCALLTYPE put_Cancel(BYTE value) = 0;
	virtual HRESULT STDMETHODCALLTYPE get_Data(IUnknown** value) = 0;
};
enum class TargetModuleKind {
	kNone,
	kTermControl,
	kTerminalApp,
	kWindowsUiXaml,
};
class DragStateTracker {
public:
	DragStateTracker() {
		InitializeSRWLock(&m_lock);
	}
	IUnknown* AcquireDataViewForThread(DWORD threadId) {
		IUnknown* r = nullptr;
		AcquireSRWLockShared(&m_lock);
		if (m_active && nullptr != m_dataView && (m_isAgile || m_threadId == threadId)) {
			m_dataView->AddRef();
			r = m_dataView;
		}
		ReleaseSRWLockShared(&m_lock);
		return r;
	}
	uint64_t BeginDrag(IUnknown* ownedDataView, void* sourcePage, DWORD threadId, bool isAgile) {
		IUnknown* previousView = nullptr;
		AcquireSRWLockExclusive(&m_lock);
		previousView = m_dataView;
		m_dataView = ownedDataView;
		m_sourcePage = sourcePage;
		m_threadId = threadId;
		m_isAgile = isAgile;
		m_active = (nullptr != ownedDataView);
		uint64_t r = ++m_generation;
		ReleaseSRWLockExclusive(&m_lock);
		if (nullptr != previousView) {
			previousView->Release();
		}
		return r;
	}
	bool ClearDrag(void* sourcePage, bool forceClear) {
		IUnknown* previousView = nullptr;
		bool r = false;
		AcquireSRWLockExclusive(&m_lock);
		if (m_active && (forceClear || nullptr == sourcePage || m_sourcePage == sourcePage)) {
			previousView = m_dataView;
			m_dataView = nullptr;
			m_sourcePage = nullptr;
			m_threadId = 0;
			m_isAgile = false;
			m_active = false;
			r = true;
		}
		ReleaseSRWLockExclusive(&m_lock);
		if (nullptr != previousView) {
			previousView->Release();
		}
		return r;
	}
	bool IsActiveForThread(DWORD threadId) {
		AcquireSRWLockShared(&m_lock);
		bool r = m_active && (m_isAgile || m_threadId == threadId);
		ReleaseSRWLockShared(&m_lock);
		return r;
	}
private:
	SRWLOCK m_lock;
	IUnknown* m_dataView = nullptr;
	void* m_sourcePage = nullptr;
	DWORD m_threadId = 0;
	uint64_t m_generation = 0;
	bool m_isAgile = false;
	bool m_active = false;
};
bool EqualsInsensitive(std::wstring_view a, std::wstring_view b) {
	bool r = false;
	if (a.size() == b.size()) {
		r = true;
		for (size_t i = 0; i < a.size(); ++i) {
			if (std::towlower(a[i]) != std::towlower(b[i])) {
				r = false;
				break;
			}
		}
	}
	return r;
}
std::wstring_view ExtractFileName(std::wstring_view path) {
	size_t slashPos = path.find_last_of(L"\\/");
	std::wstring_view r = (std::wstring_view::npos == slashPos) ? path : path.substr(slashPos + 1);
	return r;
}
TargetModuleKind IdentifyTargetModule(PCWSTR path) {
	TargetModuleKind r = TargetModuleKind::kNone;
	if (nullptr != path && L'\0' != path[0]) {
		std::wstring_view fileName = ExtractFileName(path);
		if (EqualsInsensitive(fileName, L"Microsoft.Terminal.Control.dll")) {
			r = TargetModuleKind::kTermControl;
		}
		else if (EqualsInsensitive(fileName, L"TerminalApp.dll")) {
			r = TargetModuleKind::kTerminalApp;
		}
		else if (EqualsInsensitive(fileName, L"Windows.UI.Xaml.dll")) {
			r = TargetModuleKind::kWindowsUiXaml;
		}
	}
	return r;
}
bool IsValidFunctionSymbol(std::wstring_view symbol, std::wstring_view requiredFragment) {
	bool r = false;
	if (std::wstring_view::npos != symbol.find(requiredFragment)) {
		bool isHelper =
			std::wstring_view::npos != symbol.find(L"dtor$") ||
			std::wstring_view::npos != symbol.find(L"catch$") ||
			std::wstring_view::npos != symbol.find(L"`1'::") ||
			std::wstring_view::npos != symbol.find(L"scalar deleting") ||
			std::wstring_view::npos != symbol.find(L"vector deleting") ||
			std::wstring_view::npos != symbol.find(L"thunk") ||
			std::wstring_view::npos != symbol.find(L"lambda");
		r = !isHelper;
	}
	return r;
}
bool ShouldSkipTermControlDragOver(bool blockExternal, DragStateTracker& tracker, DWORD threadId) {
	return blockExternal || tracker.IsActiveForThread(threadId);
}
bool VerifyDataPackageViewHasWindowId(IDataPackageViewRaw* dataView, WindowsCreateStringReference_t createStringRef);
bool TryCaptureDragDataView(const void* argsRef, WindowsCreateStringReference_t createStringRef, IUnknown** outDataView, bool* outIsAgile) {
	bool r = false;
	if (nullptr != outDataView) {
		*outDataView = nullptr;
	}
	if (nullptr != outIsAgile) {
		*outIsAgile = false;
	}
	if (nullptr != argsRef && nullptr != outDataView && nullptr != outIsAgile) {
		IUnknown* rawArgs = *reinterpret_cast<IUnknown* const*>(argsRef);
		if (nullptr != rawArgs) {
			auto* typedArgs = reinterpret_cast<ITabViewTabDragStartingEventArgsRaw*>(rawArgs);
			IUnknown* rawData = nullptr;
			if (SUCCEEDED(typedArgs->get_Data(&rawData)) && nullptr != rawData) {
				IDataPackageRaw* dataPackage = nullptr;
				if (SUCCEEDED(rawData->QueryInterface(kIidIDataPackage, reinterpret_cast<void**>(&dataPackage))) && nullptr != dataPackage) {
					IDataPackageViewRaw* dataView = nullptr;
					if (SUCCEEDED(dataPackage->GetView(&dataView)) && nullptr != dataView) {
						if (VerifyDataPackageViewHasWindowId(dataView, createStringRef)) {
							IUnknown* typedView = nullptr;
							if (SUCCEEDED(dataView->QueryInterface(kIidIDataPackageView, reinterpret_cast<void**>(&typedView))) && nullptr != typedView) {
								IUnknown* agile = nullptr;
								if (SUCCEEDED(typedView->QueryInterface(kIidIAgileObject, reinterpret_cast<void**>(&agile))) && nullptr != agile) {
									*outIsAgile = true;
									agile->Release();
								}
								*outDataView = typedView;
								r = true;
							}
						}
						dataView->Release();
					}
					dataPackage->Release();
				}
				rawData->Release();
			}
		}
	}
	return r;
}
bool VerifyDataPackageViewHasWindowId(IDataPackageViewRaw* dataView, WindowsCreateStringReference_t createStringRef) {
	bool r = false;
	if (nullptr != dataView && nullptr != createStringRef) {
		IUnknown* rawProps = nullptr;
		if (SUCCEEDED(dataView->get_Properties(&rawProps)) && nullptr != rawProps) {
			IMapViewHStringInspectableRaw* mapView = nullptr;
			if (SUCCEEDED(rawProps->QueryInterface(kIidIMapViewHStringInspectable, reinterpret_cast<void**>(&mapView))) && nullptr != mapView) {
				HStringHeaderRaw header{};
				HStringRaw hWindowId = nullptr;
				constexpr wchar_t kKey[] = L"windowId";
				if (SUCCEEDED(createStringRef(kKey, 8, &header, &hWindowId)) && nullptr != hWindowId) {
					BYTE found = 0;
					if (SUCCEEDED(mapView->HasKey(hWindowId, &found))) {
						r = (0 != found);
					}
				}
				mapView->Release();
			}
			rawProps->Release();
		}
	}
	return r;
}
#ifndef WT_MOD_UNIT_TEST
using DragEventArgsGetDataViewImpl_t = HRESULT(__fastcall*)(void* pThis, void** ppValue);
using LoadLibraryExW_t = HMODULE(WINAPI*)(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags);
using LoadPackagedLibrary_t = HMODULE(WINAPI*)(LPCWSTR lpwLibFileName, DWORD Reserved);
using TermControlDragOverHandler_t = void(__fastcall*)(void* pThis, const void* sender, const void* args);
using TerminalPageDtor_t = void(__fastcall*)(void* pThis);
using TerminalPageOnTabDragStarting_t = void(__fastcall*)(void* pThis, const void* sender, const void* args);
using TerminalPageSendDraggedTabToWindow_t = void(__fastcall*)(void* pThis, const void* windowId, UINT32 tabIndex, const void* dragPoint);
using TerminalPageTabDragCompleted_t = void(__fastcall*)(void* pThis, const void* sender, const void* args);
struct ModSettings {
	std::atomic<bool> blockExternalTerminalDragOver{false};
};
struct FallbackSymbolTarget {
	PCWSTR fragment;
	void* hookFunc;
	void** origFunc;
	bool optional;
	bool found;
};
DragStateTracker g_dragState;
ModSettings g_settings;
SRWLOCK g_hookLock = SRWLOCK_INIT;
std::atomic<bool> g_hookedTermControl{false};
std::atomic<bool> g_hookedTerminalApp{false};
std::atomic<bool> g_hookedXaml{false};
std::atomic<bool> g_allModulesHooked{false};
std::atomic<bool> g_uninitializing{false};
std::atomic<uint64_t> g_skippedTermControlCount{0};
std::atomic<uint64_t> g_interceptedDataViewCount{0};
thread_local bool g_inLoadLibraryHook = false;
DragEventArgsGetDataViewImpl_t g_origDragEventArgsGetDataViewImpl = nullptr;
LoadLibraryExW_t g_origLoadLibraryExW = nullptr;
LoadPackagedLibrary_t g_origLoadPackagedLibrary = nullptr;
TermControlDragOverHandler_t g_origTermControlDragOverHandler = nullptr;
TerminalPageDtor_t g_origTerminalPageDtor = nullptr;
TerminalPageOnTabDragStarting_t g_origOnTabDragStarting = nullptr;
TerminalPageSendDraggedTabToWindow_t g_origSendDraggedTabToWindow = nullptr;
TerminalPageTabDragCompleted_t g_origTabDragCompleted = nullptr;
HRESULT __fastcall DragEventArgsGetDataViewImplHook(void* pThis, void** ppValue);
void __fastcall OnTabDragStartingHook(void* pThis, const void* sender, const void* args);
void __fastcall SendDraggedTabToWindowHook(void* pThis, const void* windowId, UINT32 tabIndex, const void* dragPoint);
void __fastcall TabDragCompletedHook(void* pThis, const void* sender, const void* args);
void __fastcall TermControlDragOverHandlerHook(void* pThis, const void* sender, const void* args);
void __fastcall TerminalPageDtorHook(void* pThis);
bool TryHookModule(TargetModuleKind kind, HMODULE module, bool applyNow);
HRESULT __fastcall DragEventArgsGetDataViewImplHook(void* pThis, void** ppValue) {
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
			Wh_Log(L"Served in-process IDataPackageView from get_DataViewImpl (count=%llu)", static_cast<unsigned long long>(count));
			r = S_OK;
		}
	}
	return r;
}
WindowsCreateStringReference_t GetCreateStringReference() {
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
bool HookSymbolsByFragmentFallback(HMODULE module, FallbackSymbolTarget* targets, size_t targetCount) {
	bool r = false;
	WH_FIND_SYMBOL findSymbol{};
	HANDLE symHandle = Wh_FindFirstSymbol(module, nullptr, &findSymbol);
	if (nullptr != symHandle) {
		do {
			if (nullptr != findSymbol.symbol && nullptr != findSymbol.address) {
				std::wstring_view symView(findSymbol.symbol);
				bool allResolved = true;
				for (size_t i = 0; i < targetCount; ++i) {
					if (!targets[i].found) {
						if (IsValidFunctionSymbol(symView, targets[i].fragment)) {
							if (Wh_SetFunctionHook(findSymbol.address, targets[i].hookFunc, targets[i].origFunc)) {
								targets[i].found = true;
								Wh_Log(L"Fallback symbol hook matched: %s -> %p", findSymbol.symbol, findSymbol.address);
							}
						}
						if (!targets[i].found) {
							allResolved = false;
						}
					}
				}
				if (allResolved) {
					break;
				}
			}
		} while (Wh_FindNextSymbol(symHandle, &findSymbol));
		Wh_FindCloseSymbol(symHandle);
		r = true;
		for (size_t i = 0; i < targetCount; ++i) {
			if (!targets[i].found && !targets[i].optional) {
				Wh_Log(L"Required symbol not found: %s", targets[i].fragment);
				r = false;
			}
		}
	}
	return r;
}
bool HookTermControlModule(HMODULE module) {
	WindhawkUtils::SYMBOL_HOOK hooks[] = {
		{
			{
				L"private: void __cdecl winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::DragEventArgs const &)",
				L"public: void __cdecl winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::DragEventArgs const &)",
			},
			&g_origTermControlDragOverHandler,
			TermControlDragOverHandlerHook,
		},
	};
	bool r = WindhawkUtils::HookSymbols(module, hooks, ARRAYSIZE(hooks));
	if (!r) {
		FallbackSymbolTarget fallback[] = {
			{L"TermControl::_DragOverHandler(", reinterpret_cast<void*>(TermControlDragOverHandlerHook), reinterpret_cast<void**>(&g_origTermControlDragOverHandler), false, false},
		};
		r = HookSymbolsByFragmentFallback(module, fallback, ARRAYSIZE(fallback));
	}
	return r;
}
bool HookTerminalAppModule(HMODULE module) {
	WindhawkUtils::SYMBOL_HOOK hooks[] = {
		{
			{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_onTabDragStarting(struct winrt::Microsoft::UI::Xaml::Controls::TabView const &,struct winrt::Microsoft::UI::Xaml::Controls::TabViewTabDragStartingEventArgs const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_onTabDragStarting(struct winrt::Microsoft::UI::Xaml::Controls::TabView const &,struct winrt::Microsoft::UI::Xaml::Controls::TabViewTabDragStartingEventArgs const &)",
			},
			&g_origOnTabDragStarting,
			OnTabDragStartingHook,
		},
		{
			{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_TabDragCompleted(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::Foundation::IInspectable const &)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_TabDragCompleted(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::Foundation::IInspectable const &)",
			},
			&g_origTabDragCompleted,
			TabDragCompletedHook,
		},
		{
			{
				L"private: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_sendDraggedTabToWindow(struct winrt::hstring const &,unsigned int,class std::optional<struct winrt::Windows::Foundation::Point>)",
				L"public: void __cdecl winrt::TerminalApp::implementation::TerminalPage::_sendDraggedTabToWindow(struct winrt::hstring const &,unsigned int,class std::optional<struct winrt::Windows::Foundation::Point>)",
			},
			&g_origSendDraggedTabToWindow,
			SendDraggedTabToWindowHook,
		},
		{
			{
				L"public: virtual __cdecl winrt::TerminalApp::implementation::TerminalPage::~TerminalPage(void)",
				L"public: __cdecl winrt::TerminalApp::implementation::TerminalPage::~TerminalPage(void)",
			},
			&g_origTerminalPageDtor,
			TerminalPageDtorHook,
			true,
		},
	};
	bool r = WindhawkUtils::HookSymbols(module, hooks, ARRAYSIZE(hooks));
	if (!r) {
		FallbackSymbolTarget fallback[] = {
			{L"TerminalPage::_onTabDragStarting(", reinterpret_cast<void*>(OnTabDragStartingHook), reinterpret_cast<void**>(&g_origOnTabDragStarting), false, false},
			{L"TerminalPage::_TabDragCompleted(", reinterpret_cast<void*>(TabDragCompletedHook), reinterpret_cast<void**>(&g_origTabDragCompleted), false, false},
			{L"TerminalPage::_sendDraggedTabToWindow(", reinterpret_cast<void*>(SendDraggedTabToWindowHook), reinterpret_cast<void**>(&g_origSendDraggedTabToWindow), false, false},
			{L"implementation::TerminalPage::~TerminalPage(", reinterpret_cast<void*>(TerminalPageDtorHook), reinterpret_cast<void**>(&g_origTerminalPageDtor), true, false},
		};
		r = HookSymbolsByFragmentFallback(module, fallback, ARRAYSIZE(fallback));
	}
	return r;
}
bool HookWindowsUiXamlModule(HMODULE module) {
	WindhawkUtils::SYMBOL_HOOK hooks[] = {
		{
			{
				L"public: long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct Windows::ApplicationModel::DataTransfer::IDataPackageView * *)",
				L"public: virtual long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct Windows::ApplicationModel::DataTransfer::IDataPackageView * *)",
				L"public: long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct ABI::Windows::ApplicationModel::DataTransfer::IDataPackageView * *)",
			},
			&g_origDragEventArgsGetDataViewImpl,
			DragEventArgsGetDataViewImplHook,
		},
	};
	bool r = WindhawkUtils::HookSymbols(module, hooks, ARRAYSIZE(hooks));
	if (!r) {
		FallbackSymbolTarget fallback[] = {
			{L"DirectUI::DragEventArgs::get_DataViewImpl(", reinterpret_cast<void*>(DragEventArgsGetDataViewImplHook), reinterpret_cast<void**>(&g_origDragEventArgsGetDataViewImpl), false, false},
		};
		r = HookSymbolsByFragmentFallback(module, fallback, ARRAYSIZE(fallback));
	}
	return r;
}
HMODULE WINAPI LoadLibraryExWHook(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
	HMODULE r = g_origLoadLibraryExW(lpLibFileName, hFile, dwFlags);
	bool isImageLoad = (0 == (dwFlags & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE)));
	if (nullptr != r && isImageLoad && !g_inLoadLibraryHook && !g_allModulesHooked.load(std::memory_order_relaxed) && !g_uninitializing.load(std::memory_order_relaxed)) {
		TargetModuleKind kind = IdentifyTargetModule(lpLibFileName);
		if (TargetModuleKind::kNone != kind) {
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
		if (TargetModuleKind::kNone != kind) {
			g_inLoadLibraryHook = true;
			TryHookModule(kind, r, true);
			g_inLoadLibraryHook = false;
		}
	}
	return r;
}
void LoadSettings() {
	g_settings.blockExternalTerminalDragOver.store(0 != Wh_GetIntSetting(L"blockExternalTerminalDragOver"), std::memory_order_relaxed);
}
void __fastcall OnTabDragStartingHook(void* pThis, const void* sender, const void* args) {
	g_origOnTabDragStarting(pThis, sender, args);
	IUnknown* dataView = nullptr;
	bool isAgile = false;
	if (TryCaptureDragDataView(args, GetCreateStringReference(), &dataView, &isAgile)) {
		uint64_t gen = g_dragState.BeginDrag(dataView, pThis, GetCurrentThreadId(), isAgile);
		Wh_Log(L"Internal tab drag started (gen=%llu, page=%p, agile=%d)", static_cast<unsigned long long>(gen), pThis, isAgile ? 1 : 0);
	}
	else {
		Wh_Log(L"TabDragStarting did not yield internal tab drag payload (page=%p)", pThis);
	}
}
void __fastcall SendDraggedTabToWindowHook(void* pThis, const void* windowId, UINT32 tabIndex, const void* dragPoint) {
	g_origSendDraggedTabToWindow(pThis, windowId, tabIndex, dragPoint);
	if (g_dragState.ClearDrag(pThis, false)) {
		Wh_Log(L"Internal tab drag cleared in _sendDraggedTabToWindow (page=%p)", pThis);
	}
}
void __fastcall TabDragCompletedHook(void* pThis, const void* sender, const void* args) {
	g_origTabDragCompleted(pThis, sender, args);
	if (g_dragState.ClearDrag(pThis, true)) {
		Wh_Log(L"Internal tab drag cleared in _TabDragCompleted (page=%p)", pThis);
	}
}
void __fastcall TermControlDragOverHandlerHook(void* pThis, const void* sender, const void* args) {
	if (ShouldSkipTermControlDragOver(g_settings.blockExternalTerminalDragOver.load(std::memory_order_relaxed), g_dragState, GetCurrentThreadId())) {
		uint64_t count = g_skippedTermControlCount.fetch_add(1, std::memory_order_relaxed) + 1;
		if (1 == count || 0 == (count % 50)) {
			Wh_Log(L"Skipped TermControl::_DragOverHandler (count=%llu)", static_cast<unsigned long long>(count));
		}
	}
	else {
		g_origTermControlDragOverHandler(pThis, sender, args);
	}
}
void __fastcall TerminalPageDtorHook(void* pThis) {
	if (g_dragState.ClearDrag(pThis, false)) {
		Wh_Log(L"Internal tab drag cleared in ~TerminalPage (page=%p)", pThis);
	}
	g_origTerminalPageDtor(pThis);
}
bool TryHookModule(TargetModuleKind kind, HMODULE module, bool applyNow) {
	bool r = false;
	if (nullptr != module) {
		AcquireSRWLockExclusive(&g_hookLock);
		bool alreadyHooked = false;
		if (TargetModuleKind::kTermControl == kind) {
			alreadyHooked = g_hookedTermControl.load(std::memory_order_relaxed);
		}
		else if (TargetModuleKind::kTerminalApp == kind) {
			alreadyHooked = g_hookedTerminalApp.load(std::memory_order_relaxed);
		}
		else if (TargetModuleKind::kWindowsUiXaml == kind) {
			alreadyHooked = g_hookedXaml.load(std::memory_order_relaxed);
		}
		if (alreadyHooked) {
			r = true;
		}
		else if (!g_uninitializing.load(std::memory_order_relaxed)) {
			bool hooked = false;
			if (TargetModuleKind::kTermControl == kind) {
				hooked = HookTermControlModule(module);
				if (hooked) {
					g_hookedTermControl.store(true, std::memory_order_relaxed);
					Wh_Log(L"Hooked Microsoft.Terminal.Control.dll (%p)", module);
				}
			}
			else if (TargetModuleKind::kTerminalApp == kind) {
				hooked = HookTerminalAppModule(module);
				if (hooked) {
					g_hookedTerminalApp.store(true, std::memory_order_relaxed);
					Wh_Log(L"Hooked TerminalApp.dll (%p)", module);
				}
			}
			else if (TargetModuleKind::kWindowsUiXaml == kind) {
				hooked = HookWindowsUiXamlModule(module);
				if (hooked) {
					g_hookedXaml.store(true, std::memory_order_relaxed);
					Wh_Log(L"Hooked Windows.UI.Xaml.dll (%p)", module);
				}
			}
			if (hooked && applyNow) {
				Wh_ApplyHookOperations();
			}
			if (g_hookedTermControl.load(std::memory_order_relaxed) && g_hookedTerminalApp.load(std::memory_order_relaxed) && g_hookedXaml.load(std::memory_order_relaxed)) {
				g_allModulesHooked.store(true, std::memory_order_relaxed);
				Wh_Log(L"All 3 target modules hooked successfully");
			}
			r = hooked;
		}
		ReleaseSRWLockExclusive(&g_hookLock);
	}
	return r;
}
void UpdateAllModulesFlag() {
	if (g_hookedTermControl.load(std::memory_order_relaxed) && g_hookedTerminalApp.load(std::memory_order_relaxed) && g_hookedXaml.load(std::memory_order_relaxed)) {
		g_allModulesHooked.store(true, std::memory_order_relaxed);
	}
}
#endif
}
#ifndef WT_MOD_UNIT_TEST
BOOL Wh_ModInit() {
	Wh_Log(L"Initializing wt-tab-drag-reentrancy-fix");
	LoadSettings();
	HMODULE termControlMod = GetModuleHandleW(L"Microsoft.Terminal.Control.dll");
	HMODULE terminalAppMod = GetModuleHandleW(L"TerminalApp.dll");
	HMODULE xamlMod = GetModuleHandleW(L"Windows.UI.Xaml.dll");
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
void Wh_ModBeforeUninit() {
	g_uninitializing.store(true, std::memory_order_relaxed);
}
void Wh_ModSettingsChanged() {
	LoadSettings();
}
void Wh_ModUninit() {
	g_dragState.ClearDrag(nullptr, true);
	Wh_Log(L"Unloaded wt-tab-drag-reentrancy-fix (skippedDragOver=%llu, interceptedDataView=%llu)", static_cast<unsigned long long>(g_skippedTermControlCount.load(std::memory_order_relaxed)), static_cast<unsigned long long>(g_interceptedDataViewCount.load(std::memory_order_relaxed)));
}
#endif
