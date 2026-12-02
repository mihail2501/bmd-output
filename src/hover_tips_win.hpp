#pragma once

#include <windows.h>
#include <commctrl.h>
#include <map>
#include <string>
#include "tooltip_bindings_win.hpp"
#include "win_compat.hpp"

namespace bmd::win {

class HoverTips {
public:
    ~HoverTips() { reset(); }

    void init(HWND owner, HINSTANCE instance) {
        reset();
        owner_ = owner;
        instance_ = instance;
        tip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                               WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                               CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                               owner, nullptr, instance, nullptr);
        if (tip_) SendMessageW(tip_, TTM_SETMAXTIPWIDTH, 0, MulDiv(300, window_dpi(owner), 96));
    }

    void reset() {
        if (tip_ && IsWindow(tip_)) DestroyWindow(tip_);
        tip_ = nullptr;
        texts_.clear();
    }

    template<std::size_t N>
    void add(const tooltip_bindings::TooltipBinding (&bindings)[N]) {
        for (const auto& binding : bindings) set(binding.control, binding.text);
    }

    void set(int control, int resource) {
        if (!tip_) return;
        HWND child = GetDlgItem(owner_, control);
        if (!child) return;
        TOOLINFOW tool{};
        tool.cbSize = sizeof(tool);
        tool.hwnd = owner_;
        tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tool.uId = reinterpret_cast<UINT_PTR>(child);
        set_tool(tool, resource);

        // The editable portion of a combo box receives its own mouse messages.
        COMBOBOXINFO combo{};
        combo.cbSize = sizeof(combo);
        if (GetComboBoxInfo(child, &combo) && combo.hwndItem &&
            GetParent(combo.hwndItem) == child &&
            (GetWindowLongPtrW(child, GWL_STYLE) & CBS_DROPDOWNLIST) != CBS_DROPDOWNLIST) {
            tool.uId = reinterpret_cast<UINT_PTR>(combo.hwndItem);
            set_tool(tool, resource);
        }
    }

    void add_disabled(int control, int resource) {
        if (!tip_) return;
        HWND child = GetDlgItem(owner_, control);
        if (!child) return;
        TOOLINFOW tool{};
        tool.cbSize = sizeof(tool);
        tool.hwnd = owner_;
        tool.uFlags = TTF_SUBCLASS;
        tool.uId = control;
        // The dialog receives mouse messages over a disabled child.
        GetWindowRect(child, &tool.rect);
        MapWindowPoints(nullptr, owner_, reinterpret_cast<POINT*>(&tool.rect), 2);
        set_tool(tool, resource);
    }

    void activate(bool enabled) const {
        if (tip_) SendMessageW(tip_, TTM_ACTIVATE, enabled, 0);
    }

private:
    struct Text { int resource = 0; std::wstring value; };

    void set_tool(TOOLINFOW& tool, int resource) {
        auto existing = texts_.find(tool.uId);
        if (existing != texts_.end() && existing->second.resource == resource) return;
        wchar_t value[256]{};
        int length = LoadStringW(instance_, resource, value, 256);
        if (length <= 0) return;
        auto& text = texts_[tool.uId];
        text.value.assign(value, length);
        text.resource = resource;
        tool.lpszText = text.value.data();
        if (existing != texts_.end()) {
            SendMessageW(tip_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
        } else if (!SendMessageW(tip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool))) {
            texts_.erase(tool.uId);
        }
    }

    HWND owner_ = nullptr;
    HWND tip_ = nullptr;
    HINSTANCE instance_ = nullptr;
    std::map<UINT_PTR, Text> texts_;
};

} // namespace bmd::win
