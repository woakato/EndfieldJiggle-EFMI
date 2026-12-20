#include <windows.h>

extern "C" __declspec(dllexport) BOOL ReadProbeCursor(POINT* point) {
    volatile BOOL result = GetCursorPos(point);
    return result;
}

extern "C" __declspec(dllexport) int ReadProbeLeftButton() {
    return (GetAsyncKeyState(VK_LBUTTON) < 0 ? 1 : 0) | (GetKeyState(VK_LBUTTON) < 0 ? 2 : 0);
}
