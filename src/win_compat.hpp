#pragma once

#include <windows.h>
#include <cstring>

namespace bmd::win {

template<class Function>
Function find_proc(HMODULE module, const char* name) noexcept {
    const FARPROC address = module ? GetProcAddress(module, name) : nullptr;
    Function function = nullptr;
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

inline UINT system_dpi() noexcept {
    using Function = UINT (WINAPI*)();
    static const auto modern = find_proc<Function>(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem");
    if (modern) return modern();

    const HDC dc = GetDC(nullptr);
    if (!dc) return 96;
    const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return dpi > 0 ? static_cast<UINT>(dpi) : 96;
}

inline UINT window_dpi(HWND window) noexcept {
    using Function = UINT (WINAPI*)(HWND);
    static const auto modern = find_proc<Function>(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    return modern ? modern(window) : system_dpi();
}

inline BOOL adjust_window_rect(LPRECT rect, DWORD style, BOOL menu, DWORD ex_style, UINT dpi) noexcept {
    using Function = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const auto modern = find_proc<Function>(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
    return modern ? modern(rect, style, menu, ex_style, dpi) : AdjustWindowRectEx(rect, style, menu, ex_style);
}

inline int system_metric(int index, UINT dpi) noexcept {
    using Function = int (WINAPI*)(int, UINT);
    static const auto modern = find_proc<Function>(GetModuleHandleW(L"user32.dll"), "GetSystemMetricsForDpi");
    return modern ? modern(index, dpi) : GetSystemMetrics(index);
}

struct DllSearch {
    BOOL (WINAPI* set_default)(DWORD);
    PVOID (WINAPI* add_directory)(PCWSTR);
    BOOL (WINAPI* remove_directory)(PVOID);

    explicit operator bool() const noexcept {
        return set_default && add_directory && remove_directory;
    }
};

inline const DllSearch& dll_search() noexcept {
    static const auto kernel = GetModuleHandleW(L"kernel32.dll");
    static const DllSearch functions{
        find_proc<decltype(DllSearch::set_default)>(kernel, "SetDefaultDllDirectories"),
        find_proc<decltype(DllSearch::add_directory)>(kernel, "AddDllDirectory"),
        find_proc<decltype(DllSearch::remove_directory)>(kernel, "RemoveDllDirectory"),
    };
    return functions;
}

inline constexpr char dll_search_error[] =
    "Windows DLL search functions are unavailable. Windows 7 SP1 requires "
    "KB2533623 or a later update that includes it to load the FFmpeg libraries.";

} // namespace bmd::win
