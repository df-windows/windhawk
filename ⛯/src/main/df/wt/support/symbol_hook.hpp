// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#pragma once
#include <windows.h>
#include <string_view>
#ifndef WT_MOD_UNIT_TEST
#include <windhawk_utils.h>
#endif
namespace df::wt::support {
inline bool IsValidFunctionSymbol(std::wstring_view symbol, std::wstring_view requiredFragment) {
	bool r = false;
	if (std::wstring_view::npos != symbol.find(requiredFragment)) {
		bool isHelper =
			std::wstring_view::npos != symbol.find(L"dtor$") ||
			std::wstring_view::npos != symbol.find(L"catch$") ||
			std::wstring_view::npos != symbol.find(L"`1'::") ||
			std::wstring_view::npos != symbol.find(L"scalar deleting") ||
			std::wstring_view::npos != symbol.find(L"vector deleting") ||
			std::wstring_view::npos != symbol.find(L"thunk") ||
			std::wstring_view::npos != symbol.find(L"lambda") ||
			std::wstring_view::npos != symbol.find(L"`vftable'") ||
			std::wstring_view::npos != symbol.find(L"<parameters>");
		r = !isHelper;
	}
	return r;
}
#ifndef WT_MOD_UNIT_TEST
struct FallbackSymbolTarget {
	PCWSTR fragment;
	void* hookFunc;
	void** origFunc;
	bool optional;
	bool found;
};
inline bool HookSymbolsByFragmentFallback(HMODULE module, FallbackSymbolTarget* targets, size_t targetCount) {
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
							if (nullptr == targets[i].hookFunc) {
								if (nullptr != targets[i].origFunc) {
									*targets[i].origFunc = findSymbol.address;
								}
								targets[i].found = true;
								Wh_Log(L"Fallback symbol resolved (resolve-only): %s -> %p", findSymbol.symbol, findSymbol.address);
							}
							else if (Wh_SetFunctionHook(findSymbol.address, targets[i].hookFunc, targets[i].origFunc)) {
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
#endif
}
