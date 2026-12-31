// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#define WT_MOD_UNIT_TEST
// 2026-12-31 https://github.com/df-windows/windhawk/issues/1
#include "feature/tab_drag_reentrancy/drag_state_tracker.hpp"
#include "support/assertions.hpp"
#include <cstdio>
#include <cwchar>
namespace {
using namespace df::wt::feature::tab_drag_reentrancy;
class FakeMapView final : public IMapViewHStringInspectableRaw {
public:
	explicit FakeMapView(bool hasWindowId, int* liveCount) : m_hasWindowId(hasWindowId), m_liveCount(liveCount) {
		++(*m_liveCount);
	}
	~FakeMapView() {
		--(*m_liveCount);
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		HRESULT r = E_NOINTERFACE;
		if (nullptr == ppv) {
			r = E_POINTER;
		}
		else {
			*ppv = nullptr;
			if (IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, kIidIMapViewHStringInspectable)) {
				*ppv = static_cast<IMapViewHStringInspectableRaw*>(this);
				AddRef();
				r = S_OK;
			}
		}
		return r;
	}
	ULONG STDMETHODCALLTYPE AddRef() override {
		return ++m_refs;
	}
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG r = --m_refs;
		if (0 == r) {
			delete this;
		}
		return r;
	}
	HRESULT STDMETHODCALLTYPE GetIids(ULONG*, GUID**) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HStringRaw*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetTrustLevel(int*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE Lookup(HStringRaw, IUnknown**) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE get_Size(UINT32* size) override {
		*size = m_hasWindowId ? 2 : 0;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE HasKey(HStringRaw key, BYTE* found) override {
		auto* str = reinterpret_cast<PCWSTR>(key);
		*found = (m_hasWindowId && nullptr != str && 0 == std::wcscmp(str, L"windowId")) ? 1 : 0;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE Split(IUnknown**, IUnknown**) override {
		return E_NOTIMPL;
	}
private:
	ULONG m_refs = 1;
	bool m_hasWindowId = false;
	int* m_liveCount = nullptr;
};
class FakeDataPackageView final : public IDataPackageViewRaw {
public:
	FakeDataPackageView(bool hasWindowId, bool agile, int* liveCount) : m_hasWindowId(hasWindowId), m_agile(agile), m_liveCount(liveCount) {
		++(*m_liveCount);
	}
	~FakeDataPackageView() {
		--(*m_liveCount);
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		HRESULT r = E_NOINTERFACE;
		if (nullptr == ppv) {
			r = E_POINTER;
		}
		else {
			*ppv = nullptr;
			if (IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, kIidIDataPackageView) || (m_agile && IsEqualGUID(riid, kIidIAgileObject))) {
				*ppv = static_cast<IDataPackageViewRaw*>(this);
				AddRef();
				r = S_OK;
			}
		}
		return r;
	}
	ULONG STDMETHODCALLTYPE AddRef() override {
		return ++m_refs;
	}
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG r = --m_refs;
		if (0 == r) {
			delete this;
		}
		return r;
	}
	HRESULT STDMETHODCALLTYPE GetIids(ULONG*, GUID**) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HStringRaw*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetTrustLevel(int*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE get_Properties(IUnknown** value) override {
		*value = new FakeMapView(m_hasWindowId, m_liveCount);
		return S_OK;
	}
private:
	ULONG m_refs = 1;
	bool m_hasWindowId = false;
	bool m_agile = false;
	int* m_liveCount = nullptr;
};
class FakeDataPackage final : public IDataPackageRaw {
public:
	FakeDataPackage(bool hasWindowId, bool agile, int* liveCount) : m_hasWindowId(hasWindowId), m_agile(agile), m_liveCount(liveCount) {
		++(*m_liveCount);
	}
	~FakeDataPackage() {
		--(*m_liveCount);
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		HRESULT r = E_NOINTERFACE;
		if (nullptr == ppv) {
			r = E_POINTER;
		}
		else {
			*ppv = nullptr;
			if (IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, kIidIDataPackage)) {
				*ppv = static_cast<IDataPackageRaw*>(this);
				AddRef();
				r = S_OK;
			}
		}
		return r;
	}
	ULONG STDMETHODCALLTYPE AddRef() override {
		return ++m_refs;
	}
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG r = --m_refs;
		if (0 == r) {
			delete this;
		}
		return r;
	}
	HRESULT STDMETHODCALLTYPE GetIids(ULONG*, GUID**) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HStringRaw*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetTrustLevel(int*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetView(IDataPackageViewRaw** result) override {
		*result = new FakeDataPackageView(m_hasWindowId, m_agile, m_liveCount);
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE get_Properties(IUnknown**) override {
		return E_NOTIMPL;
	}
private:
	ULONG m_refs = 1;
	bool m_hasWindowId = false;
	bool m_agile = false;
	int* m_liveCount = nullptr;
};
class FakeTabDragStartingArgs final : public ITabViewTabDragStartingEventArgsRaw {
public:
	FakeTabDragStartingArgs(bool hasWindowId, bool agile, int* liveCount) : m_hasWindowId(hasWindowId), m_agile(agile), m_liveCount(liveCount) {
		++(*m_liveCount);
	}
	~FakeTabDragStartingArgs() {
		--(*m_liveCount);
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		HRESULT r = E_NOINTERFACE;
		if (nullptr == ppv) {
			r = E_POINTER;
		}
		else {
			*ppv = nullptr;
			if (IsEqualGUID(riid, IID_IUnknown)) {
				*ppv = static_cast<ITabViewTabDragStartingEventArgsRaw*>(this);
				AddRef();
				r = S_OK;
			}
		}
		return r;
	}
	ULONG STDMETHODCALLTYPE AddRef() override {
		return ++m_refs;
	}
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG r = --m_refs;
		if (0 == r) {
			delete this;
		}
		return r;
	}
	HRESULT STDMETHODCALLTYPE GetIids(ULONG*, GUID**) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HStringRaw*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE GetTrustLevel(int*) override {
		return E_NOTIMPL;
	}
	HRESULT STDMETHODCALLTYPE get_Cancel(BYTE* value) override {
		*value = 0;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE put_Cancel(BYTE) override {
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE get_Data(IUnknown** value) override {
		*value = new FakeDataPackage(m_hasWindowId, m_agile, m_liveCount);
		return S_OK;
	}
private:
	ULONG m_refs = 1;
	bool m_hasWindowId = false;
	bool m_agile = false;
	int* m_liveCount = nullptr;
};
HRESULT WINAPI FakeCreateStringReference(PCWSTR sourceString, UINT32, HStringHeaderRaw*, HStringRaw* string) {
	*string = const_cast<void*>(reinterpret_cast<const void*>(sourceString));
	return S_OK;
}
void TestCaptureAndRefCounting(df::wt::test::Assertions& a) {
	int live = 0;
	auto* argsWithWindowId = new FakeTabDragStartingArgs(true, true, &live);
	IUnknown* argsPtr = argsWithWindowId;
	IUnknown* captured = nullptr;
	bool isAgile = false;
	DF_CHECK(a, TryCaptureDragDataView(&argsPtr, FakeCreateStringReference, &captured, &isAgile));
	DF_CHECK(a, nullptr != captured);
	DF_CHECK(a, isAgile);
	DragStateTracker tracker;
	uint64_t gen1 = tracker.BeginDrag(captured, reinterpret_cast<void*>(0x1000), 101, isAgile);
	DF_CHECK(a, 1 == gen1);
	DF_CHECK(a, tracker.IsActiveForThread(101));
	DF_CHECK(a, tracker.IsActiveForThread(202));
	DF_CHECK(a, ShouldSkipTermControlDragOver(false, tracker, 101));
	IUnknown* acquired = tracker.AcquireDataViewForThread(202);
	DF_CHECK(a, captured == acquired);
	acquired->Release();
	DF_CHECK(a, !tracker.ClearDrag(reinterpret_cast<void*>(0x2000), false));
	DF_CHECK(a, tracker.IsActiveForThread(101));
	DF_CHECK(a, tracker.ClearDrag(reinterpret_cast<void*>(0x1000), false));
	DF_CHECK(a, !tracker.IsActiveForThread(101));
	DF_CHECK(a, nullptr == tracker.AcquireDataViewForThread(101));
	DF_CHECK(a, !ShouldSkipTermControlDragOver(false, tracker, 101));
	DF_CHECK(a, ShouldSkipTermControlDragOver(true, tracker, 101));
	argsWithWindowId->Release();
	DF_CHECK(a, 0 == live);
	auto* argsWithoutWindowId = new FakeTabDragStartingArgs(false, false, &live);
	argsPtr = argsWithoutWindowId;
	captured = nullptr;
	isAgile = true;
	DF_CHECK(a, !TryCaptureDragDataView(&argsPtr, FakeCreateStringReference, &captured, &isAgile));
	DF_CHECK(a, nullptr == captured);
	DF_CHECK(a, !isAgile);
	argsWithoutWindowId->Release();
	DF_CHECK(a, 0 == live);
	auto* argsNonAgile = new FakeTabDragStartingArgs(true, false, &live);
	argsPtr = argsNonAgile;
	DF_CHECK(a, TryCaptureDragDataView(&argsPtr, FakeCreateStringReference, &captured, &isAgile));
	DF_CHECK(a, !isAgile);
	uint64_t gen2 = tracker.BeginDrag(captured, reinterpret_cast<void*>(0x3000), 555, isAgile);
	DF_CHECK(a, 2 == gen2);
	DF_CHECK(a, tracker.IsActiveForThread(555));
	DF_CHECK(a, !tracker.IsActiveForThread(777));
	DF_CHECK(a, nullptr == tracker.AcquireDataViewForThread(777));
	IUnknown* acquiredSameThread = tracker.AcquireDataViewForThread(555);
	DF_CHECK(a, captured == acquiredSameThread);
	acquiredSameThread->Release();
	DF_CHECK(a, tracker.ClearDrag(nullptr, true));
	argsNonAgile->Release();
	DF_CHECK(a, 0 == live);
}
}
int main() {
	df::wt::test::Assertions a;
	TestCaptureAndRefCounting(a);
	std::printf("TAB_DRAG_REENTRANCY_TESTS_PASSED=%d\n", a.PassedCount());
	return 0;
}
