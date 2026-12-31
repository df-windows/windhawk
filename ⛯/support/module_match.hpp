// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#pragma once
#include <windows.h>
#include <cwctype>
#include <string_view>
namespace df::wt::support {
enum class TargetModuleKind {
	kNone,
	kWindowsTerminalExe,
	kTermControl,
	kTerminalApp,
	kSettingsModel,
	kWindowsUiXaml,
};
inline bool EqualsInsensitive(std::wstring_view a, std::wstring_view b) {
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
inline std::wstring_view ExtractFileName(std::wstring_view path) {
	size_t slashPos = path.find_last_of(L"\\/");
	std::wstring_view r = (std::wstring_view::npos == slashPos) ? path : path.substr(slashPos + 1);
	return r;
}
inline TargetModuleKind IdentifyTargetModule(PCWSTR path) {
	TargetModuleKind r = TargetModuleKind::kNone;
	if (nullptr != path && L'\0' != path[0]) {
		std::wstring_view fileName = ExtractFileName(path);
		if (EqualsInsensitive(fileName, L"WindowsTerminal.exe")) {
			r = TargetModuleKind::kWindowsTerminalExe;
		}
		else if (EqualsInsensitive(fileName, L"Microsoft.Terminal.Control.dll")) {
			r = TargetModuleKind::kTermControl;
		}
		else if (EqualsInsensitive(fileName, L"TerminalApp.dll")) {
			r = TargetModuleKind::kTerminalApp;
		}
		else if (EqualsInsensitive(fileName, L"Microsoft.Terminal.Settings.Model.dll")) {
			r = TargetModuleKind::kSettingsModel;
		}
		else if (EqualsInsensitive(fileName, L"Windows.UI.Xaml.dll")) {
			r = TargetModuleKind::kWindowsUiXaml;
		}
	}
	return r;
}
}
