// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#pragma once
#include <windows.h>
#include <unknwn.h>
#include <cstdint>
namespace df::wt::feature::tab_drag_reentrancy {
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
inline bool ShouldSkipTermControlDragOver(bool blockExternal, DragStateTracker& tracker, DWORD threadId) {
	return blockExternal || tracker.IsActiveForThread(threadId);
}
inline bool VerifyDataPackageViewHasWindowId(IDataPackageViewRaw* dataView, WindowsCreateStringReference_t createStringRef) {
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
inline bool TryCaptureDragDataView(const void* argsRef, WindowsCreateStringReference_t createStringRef, IUnknown** outDataView, bool* outIsAgile) {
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
}
