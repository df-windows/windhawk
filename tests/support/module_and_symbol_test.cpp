// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#define WT_MOD_UNIT_TEST
// 2026-12-31 https://github.com/df-windows/windhawk/issues/1
#include "support/module_match.hpp"
#include "support/symbol_hook.hpp"
#include "support/assertions.hpp"
#include <cstdio>
namespace {
using namespace df::wt::support;
void TestModuleMatching(df::wt::test::Assertions& a) {
	DF_CHECK(a, TargetModuleKind::kWindowsTerminalExe == IdentifyTargetModule(L"C:\\Program Files\\WindowsApps\\Microsoft.WindowsTerminalPreview\\WindowsTerminal.exe"));
	DF_CHECK(a, TargetModuleKind::kWindowsTerminalExe == IdentifyTargetModule(L"windowsterminal.exe"));
	DF_CHECK(a, TargetModuleKind::kTermControl == IdentifyTargetModule(L"C:\\Program Files\\WindowsApps\\Microsoft.WindowsTerminalPreview\\Microsoft.Terminal.Control.dll"));
	DF_CHECK(a, TargetModuleKind::kTerminalApp == IdentifyTargetModule(L"terminalapp.dll"));
	DF_CHECK(a, TargetModuleKind::kSettingsModel == IdentifyTargetModule(L"C:/Program Files/WindowsApps/Microsoft.WindowsTerminalPreview/Microsoft.Terminal.Settings.Model.dll"));
	DF_CHECK(a, TargetModuleKind::kWindowsUiXaml == IdentifyTargetModule(L"C:/Windows/System32/Windows.UI.Xaml.dll"));
	DF_CHECK(a, TargetModuleKind::kNone == IdentifyTargetModule(L"C:\\Windows\\System32\\kernel32.dll"));
	DF_CHECK(a, TargetModuleKind::kNone == IdentifyTargetModule(nullptr));
	DF_CHECK(a, TargetModuleKind::kNone == IdentifyTargetModule(L""));
}
void TestSymbolFiltering(df::wt::test::Assertions& a) {
	DF_CHECK(a, IsValidFunctionSymbol(L"private: void __cdecl winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler(struct winrt::Windows::Foundation::IInspectable const &,struct winrt::Windows::UI::Xaml::DragEventArgs const &)", L"TermControl::_DragOverHandler("));
	DF_CHECK(a, !IsValidFunctionSymbol(L"`winrt::Microsoft::Terminal::Control::implementation::TermControl::_DragOverHandler'::`1'::dtor$0", L"TermControl::_DragOverHandler("));
	DF_CHECK(a, !IsValidFunctionSymbol(L"`winrt::TerminalApp::implementation::TerminalPage::_TabDragCompleted'::`1'::catch$31", L"TerminalPage::_TabDragCompleted("));
	DF_CHECK(a, !IsValidFunctionSymbol(L"public: virtual void * __cdecl winrt::TerminalApp::implementation::TerminalPage::`scalar deleting destructor'(unsigned int)", L"TerminalPage::~TerminalPage("));
	DF_CHECK(a, IsValidFunctionSymbol(L"public: long __cdecl DirectUI::DragEventArgs::get_DataViewImpl(struct Windows::ApplicationModel::DataTransfer::IDataPackageView * *)", L"DirectUI::DragEventArgs::get_DataViewImpl("));
	DF_CHECK(a, IsValidFunctionSymbol(L"private: void __cdecl WindowEmperor::_persistState(struct winrt::Microsoft::Terminal::Settings::Model::ApplicationState const &)const ", L"WindowEmperor::_persistState("));
	DF_CHECK(a, !IsValidFunctionSymbol(L"const winrt::impl::produce<ApplicationState>::`vftable'", L"ApplicationState"));
	DF_CHECK(a, !IsValidFunctionSymbol(L"`TerminalPage::_RemoveTabs'::`22'::<parameters>::<parameters>", L"TerminalPage::_RemoveTabs"));
}
}
int main() {
	df::wt::test::Assertions a;
	TestModuleMatching(a);
	TestSymbolFiltering(a);
	std::printf("MODULE_AND_SYMBOL_TESTS_PASSED=%d\n", a.PassedCount());
	return 0;
}
