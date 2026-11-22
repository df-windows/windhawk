#define WT_MOD_UNIT_TEST
#include "wt-tab-drag-reentrancy-fix.wh.cpp"
#include <cstdio>
#include <cstdlib>
namespace {
int g_passed = 0;
void Assert(bool cond, const char* expr, int line) {
	if (cond) {
		++g_passed;
	}
	else {
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		std::exit(1);
	}
}
#define CHECK(expr) Assert(static_cast<bool>(expr), #expr, __LINE__)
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
		*found = (m_hasWindowId && nullptr != str && 0 == wcscmp(str, L"windowId")) ? 1 : 0;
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
void TestCaptureAndRefCounting() {
	int live = 0;
	auto* argsWithWindowId = new FakeTabDragStartingArgs(true, true, &live);
	IUnknown* argsPtr = argsWithWindowId;
	IUnknown* captured = nullptr;
	bool isAgile = false;
	CHECK(TryCaptureDragDataView(&argsPtr, FakeCreateStringReference, &captured, &isAgile));
	CHECK(nullptr != captured);
	CHECK(isAgile);
	DragStateTracker tracker;
	uint64_t gen1 = tracker.BeginDrag(captured, reinterpret_cast<void*>(0x1000), 101, isAgile);
	CHECK(1 == gen1);
	CHECK(tracker.IsActiveForThread(101));
	CHECK(tracker.IsActiveForThread(202));
	CHECK(ShouldSkipTermControlDragOver(false, tracker, 101));
	IUnknown* acquired = tracker.AcquireDataViewForThread(202);
	CHECK(captured == acquired);
	acquired->Release();
	CHECK(!tracker.ClearDrag(reinterpret_cast<void*>(0x2000), false));
	CHECK(tracker.IsActiveForThread(101));
	CHECK(tracker.ClearDrag(reinterpret_cast<void*>(0x1000), false));
	CHECK(!tracker.IsActiveForThread(101));
	CHECK(nullptr == tracker.AcquireDataViewForThread(101));
	CHECK(!ShouldSkipTermControlDragOver(false, tracker, 101));
	CHECK(ShouldSkipTermControlDragOver(true, tracker, 101));
	argsWithWindowId->Release();
	CHECK(0 == live);
	auto* argsWithoutWindowId = new FakeTabDragStartingArgs(false, false, &live);
	argsPtr = argsWithoutWindowId;
	captured = nullptr;
	isAgile = true;
	CHECK(!TryCaptureDragDataView(&argsPtr, FakeCreateStringReference, &captured, &isAgile));
	CHECK(nullptr == captured);
	CHECK(!isAgile);
	argsWithoutWindowId->Release();
	CHECK(0 == live);
	auto* argsNonAgile = new FakeTabDragStartingArgs(true, false, &live);
	argsPtr = argsNonAgile;
	CHECK(TryCaptureDragDataView(&argsPtr, FakeCreateStringReference, &captured, &isAgile));
	CHECK(!isAgile);
	uint64_t gen2 = tracker.BeginDrag(captured, reinterpret_cast<void*>(0x3000), 555, isAgile);
	CHECK(2 == gen2);
	CHECK(tracker.IsActiveForThread(555));
	CHECK(!tracker.IsActiveForThread(777));
	CHECK(nullptr == tracker.AcquireDataViewForThread(777));
	IUnknown* acquiredSameThread = tracker.AcquireDataViewForThread(555);
	CHECK(captured == acquiredSameThread);
	acquiredSameThread->Release();
	CHECK(tracker.ClearDrag(nullptr, true));
	argsNonAgile->Release();
	CHECK(0 == live);
}
void TestModuleAndSymbolMatching() {
	CHECK(TargetModuleKind::kTermControl == IdentifyTargetModule(L"C:\\Program Files\\WindowsApps\\Microsoft.WindowsTerminalPreview\\Microsoft.Terminal.Control.dll"));
	CHECK(TargetModuleKind::kTerminalApp == IdentifyTargetModule(L"terminalapp.dll"));
	CHECK(TargetModuleKind::kWindowsUiXaml == IdentifyTargetModule(L"C:/Windows/System32/Windows.UI.Xaml.dll"));
	CHECK(TargetModuleKind::kNone == IdentifyTargetModule(L"C:\\Windows\\System32\\kernel32.dll"));
	CHECK(TargetModuleKind::kNone == IdentifyTargetModule(nullptr));
	CHECK(TargetModuleKind::kNone == IdentifyTargetModule(L""));
	CHECK(IsValidFunctionSymbol(L"private: void __cdecl winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::DragEventArgs const &)", L"TermControl::_DragOverHandler("));
	CHECK(!IsValidFunctionSymbol(L"`winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler'::`1'::dtor$0", L"TermControl::_DragOverHandler("));
	CHECK(!IsValidFunctionSymbol(L"`winrt::TerminalApp::implementation::TerminalPage::_TabDragCompleted'::`1'::catch$31", L"TerminalPage::_TabDragCompleted("));
	CHECK(!IsValidFunctionSymbol(L"public: virtual void * __cdecl winrt::TerminalApp::implementation::TerminalPage::`scalar deleting destructor'(unsigned int)", L"TerminalPage::~TerminalPage("));
	CHECK(IsValidFunctionSymbol(L"public: long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct Windows::ApplicationModel::DataTransfer::IDataPackageView * *)", L"DirectUI::DragEventArgs::get_DataViewImpl("));
}
}
int main() {
	TestCaptureAndRefCounting();
	TestModuleAndSymbolMatching();
	std::printf("UNIT_TESTS_PASSED=%d\n", g_passed);
	return 0;
}
