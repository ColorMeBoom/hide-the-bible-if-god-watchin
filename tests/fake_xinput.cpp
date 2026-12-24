// A controller the test holds: one pad in slot 1, the other slots empty.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace {
std::atomic<std::uint16_t> buttons{0};
std::atomic<int> buzzes{0};
} // namespace

extern "C" {
__declspec(dllexport) DWORD WINAPI XInputGetState(DWORD pad, void* state)
{
    if (pad != 1)
        return ERROR_DEVICE_NOT_CONNECTED;
    std::memset(state, 0, 16);
    const std::uint16_t now = buttons.load();
    std::memcpy(static_cast<char*>(state) + 4, &now, sizeof(now));
    return ERROR_SUCCESS;
}
__declspec(dllexport) DWORD WINAPI XInputSetState(DWORD pad, void* vibration)
{
    std::uint16_t motors[2];
    std::memcpy(motors, vibration, sizeof(motors));
    if (pad == 1 && motors[0] != 0)
        ++buzzes;
    return ERROR_SUCCESS;
}
__declspec(dllexport) void test_press(std::uint16_t mask) { buttons = mask; }
__declspec(dllexport) int test_take_buzzes() { return buzzes.exchange(0); }
}
