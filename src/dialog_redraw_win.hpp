#pragma once
#include <windows.h>

namespace bmd {
// Call after ALL child positions/columns have been updated. This is the
// full redraw from the user-tested resize experiment B; keep native layout.
inline void redraw_resized_dialog(HWND dialog) {
    if(!IsWindowVisible(dialog)||IsIconic(dialog))return;
    RedrawWindow(dialog,nullptr,nullptr,
        RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_ALLCHILDREN|RDW_UPDATENOW);
}
}
