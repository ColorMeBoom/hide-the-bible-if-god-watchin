// Hide the Bible If God Watchin
//
// Pause the game and click both analogue sticks: morality penalties are
// ignored until it is done again or the game is closed. Gains still count.
//
// The pause menu stops the game's scripts, and script ticks with them, so the
// controller is read on a thread of the mod's own. Penalties are stopped where
// the game applies them, not undone afterwards.

#include "logic.hpp"

#include <vise.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string_view>

namespace {

// ---------------------------------------------------------------------------
// The game, version 1.0.2.1. Offsets are from the start of its image. Every
// one is checked against the code bytes below before the mod does anything.

// void apply(record, reason, amount): every morality change earned in play.
constexpr std::uint64_t apply_rva = 0x2848910;
constexpr std::uint8_t apply_bytes[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55,
                                        0x53, 0x48, 0x81, 0xEC, 0x58, 0x01, 0x00, 0x00};
using ApplyFn = void(void* record, std::uint32_t reason, float amount);

// void set_score(character, score): a script writes the score itself.
constexpr std::uint64_t set_score_rva = 0x450FB70;
constexpr std::uint8_t set_score_bytes[] = {0x48, 0x83, 0xEC, 0x38, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x20,
                                            0xC5, 0xF8, 0x28, 0xF1, 0xE8, 0x9D, 0x70, 0x62, 0xFD};
using SetScoreFn = void(std::uint32_t character, float score);

// void set_breaking_points(character, count)
constexpr std::uint64_t set_breaks_rva = 0x450FBE0;
constexpr std::uint8_t set_breaks_bytes[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x89, 0xD6,
                                             0xE8, 0x34, 0x70, 0x62, 0xFD};
using SetBreaksFn = void(std::uint32_t character, std::int32_t count);

// float get_score(character) and int get_breaking_points(character)
constexpr std::uint64_t get_score_rva = 0x4516290;
constexpr std::uint8_t get_score_bytes[] = {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x87, 0x09, 0x62, 0xFD};
using GetScoreFn = float(std::uint32_t character);
constexpr std::uint64_t get_breaks_rva = 0x45162F0;
constexpr std::uint8_t get_breaks_bytes[] = {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x27, 0x09, 0x62, 0xFD};
using GetBreaksFn = std::int32_t(std::uint32_t character);

// The game's two pause bytes, and the two little functions that return them
// (their bytes hold the distance to each one, so they prove both offsets).
constexpr std::uint64_t user_pause_rva = 0xABBE2E0;
constexpr std::uint64_t menu_pause_rva = 0xABBE2E1;
constexpr std::uint64_t get_user_pause_rva = 0x523C900;
constexpr std::uint8_t get_user_pause_bytes[] = {0x8A, 0x05, 0xDA, 0x19, 0x98, 0x05, 0xC3};
constexpr std::uint64_t get_menu_pause_rva = 0x523C910;
constexpr std::uint8_t get_menu_pause_bytes[] = {0x0F, 0xB6, 0x05, 0xCA, 0x19, 0x98, 0x05, 0xC3};

constexpr std::uint64_t show_hint_native = 0x56495345484E5431; // VISE::_SHOW_HINT

// ---------------------------------------------------------------------------
// State. Never saved: every session starts with penalties on.

std::atomic<bool> g_hidden{false};
std::atomic<std::uint32_t> g_blocked{0};
std::atomic<std::uint32_t> g_toggles{0};

// Written before the hooks go live, and valid until the process ends.
ApplyFn* g_apply = nullptr;
SetScoreFn* g_set_score = nullptr;
SetBreaksFn* g_set_breaks = nullptr;
GetScoreFn* g_get_score = nullptr;
GetBreaksFn* g_get_breaks = nullptr;
std::uintptr_t g_base = 0;

vise::Host g_host{nullptr};
vise_handle_t g_tick{};
std::array<vise_handle_t, 3> g_hooks{};
std::uint32_t g_announced = 0; // toggles already told to the player (tick thread only)
HANDLE g_stop = nullptr;
HANDLE g_thread = nullptr;

bool hidden() noexcept
{
    return g_hidden.load(std::memory_order_relaxed);
}

void count_blocked() noexcept
{
    g_blocked.fetch_add(1, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// The hooks. These run on the game's threads: no natives, no logging.

void on_apply(void* record, std::uint32_t reason, float amount)
{
    if (bible::blocks_change(hidden(), amount)) {
        count_blocked();
        return;
    }
    g_apply(record, reason, amount);
}

void on_set_score(std::uint32_t character, float score)
{
    if (hidden() && bible::blocks_score(true, g_get_score(character), score)) {
        count_blocked();
        return;
    }
    g_set_score(character, score);
}

void on_set_breaks(std::uint32_t character, std::int32_t count)
{
    if (hidden() && bible::blocks_breaking_points(true, g_get_breaks(character), count)) {
        count_blocked();
        return;
    }
    g_set_breaks(character, count);
}

// ---------------------------------------------------------------------------
// The controller

struct XInputState {
    DWORD packet;
    std::uint16_t buttons;
    std::uint8_t triggers[2];
    std::int16_t sticks[4];
};
static_assert(sizeof(XInputState) == 16);
struct XInputVibration {
    std::uint16_t left;
    std::uint16_t right;
};
using GetStateFn = DWORD(WINAPI*)(DWORD, XInputState*);
using SetStateFn = DWORD(WINAPI*)(DWORD, XInputVibration*);

constexpr DWORD pad_count = 4;
constexpr DWORD poll_ms = 15;       // while paused
constexpr DWORD idle_ms = 50;       // while playing: only the pause bytes are read
constexpr ULONGLONG rescan_ms = 2000; // empty slots are slow to ask on Windows

template <typename Fn>
Fn proc(HMODULE module, const char* name) noexcept
{
    const FARPROC found = ::GetProcAddress(module, name);
    Fn fn = nullptr;
    static_assert(sizeof(fn) == sizeof(found));
    std::memcpy(&fn, &found, sizeof(fn));
    return fn;
}

bool paused() noexcept
{
    const auto byte = [](std::uint64_t rva) {
        return *reinterpret_cast<const volatile std::uint8_t*>(g_base + static_cast<std::uintptr_t>(rva));
    };
    return byte(user_pause_rva) != 0 || byte(menu_pause_rva) != 0;
}

// False once the mod is being stopped.
bool wait(DWORD ms) noexcept
{
    return ::WaitForSingleObject(g_stop, ms) == WAIT_TIMEOUT;
}

// The pause menu holds the game's hint box back, so the controller answers
// first: one long buzz when penalties go off, two short ones when they return.
void buzz(SetStateFn set_state, DWORD pad, bool now_hidden) noexcept
{
    if (!set_state)
        return;
    XInputVibration on{40000, 40000};
    XInputVibration off{0, 0};
    const int count = now_hidden ? 1 : 2;
    const DWORD length = now_hidden ? 450 : 120;
    for (int i = 0; i < count; ++i) {
        set_state(pad, &on);
        const bool go_on = wait(length);
        set_state(pad, &off);
        if (!go_on || !wait(120))
            return;
    }
}

DWORD WINAPI watch_controller(void*)
{
    HMODULE xinput = ::GetModuleHandleW(L"xinput1_4.dll");
    if (!xinput)
        xinput = ::LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!xinput)
        return 0;
    const auto get_state = proc<GetStateFn>(xinput, "XInputGetState");
    const auto set_state = proc<SetStateFn>(xinput, "XInputSetState");
    if (!get_state)
        return 0;

    std::array<bible::PausedChord, pad_count> chords{};
    std::array<ULONGLONG, pad_count> ask_again{};
    bool is_paused = false;
    while (wait(is_paused ? poll_ms : idle_ms)) {
        is_paused = paused();
        if (!is_paused) {
            for (auto& chord : chords)
                (void)chord.update(false, 0);
            continue;
        }
        const ULONGLONG now = ::GetTickCount64();
        for (DWORD pad = 0; pad < pad_count; ++pad) {
            if (now < ask_again[pad])
                continue;
            XInputState state{};
            if (get_state(pad, &state) != ERROR_SUCCESS) {
                ask_again[pad] = now + rescan_ms;
                (void)chords[pad].update(false, 0);
                continue;
            }
            if (!chords[pad].update(true, state.buttons))
                continue;
            const bool now_hidden = !g_hidden.load(std::memory_order_relaxed);
            g_hidden.store(now_hidden, std::memory_order_relaxed);
            g_toggles.fetch_add(1, std::memory_order_release);
            buzz(set_state, pad, now_hidden);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// The script tick: stopped while paused, so this speaks up on return to play.

void show_hint(const char* title, const char* body) noexcept
{
    vise::NativeCall call;
    call.push_u64(reinterpret_cast<std::uintptr_t>(title));
    call.push_u64(reinterpret_cast<std::uintptr_t>(body));
    call.push_f32(5.0f);
    for (int i = 0; i < 4; ++i)
        call.push_u32(0);
    (void)g_host.invoke_native(show_hint_native, call);
}

void VISE_CALL on_tick(void*, double)
{
    const std::uint32_t toggles = g_toggles.load(std::memory_order_acquire);
    if (toggles == g_announced || paused())
        return;
    // Toggled an even number of times in one pause: nothing changed.
    const bool changed = ((toggles - g_announced) & 1u) != 0;
    g_announced = toggles;
    if (!changed)
        return;
    if (hidden()) {
        g_blocked.store(0, std::memory_order_relaxed);
        g_host.log(VISE_LOG_INFO, "hide-the-bible: on, morality penalties are ignored");
        show_hint("Bible hidden", "Morality penalties are off.");
        return;
    }
    char line[112];
    std::snprintf(line, sizeof(line), "hide-the-bible: off, morality is back to normal (%u penalties ignored)",
                  static_cast<unsigned>(g_blocked.load(std::memory_order_relaxed)));
    g_host.log(VISE_LOG_INFO, line);
    show_hint("Bible back out", "Morality penalties count again.");
}

// ---------------------------------------------------------------------------
// Start and stop

void stop() noexcept
{
    g_hidden.store(false, std::memory_order_relaxed);
    if (g_thread) {
        ::SetEvent(g_stop);
        ::WaitForSingleObject(g_thread, INFINITE);
        ::CloseHandle(g_thread);
        g_thread = nullptr;
    }
    if (g_stop) {
        ::CloseHandle(g_stop);
        g_stop = nullptr;
    }
    if (vise_handle_valid(g_tick))
        (void)g_host.unregister_tick(g_tick);
    g_tick = {};
    for (auto& hook : g_hooks) {
        if (vise_handle_valid(hook))
            (void)g_host.unregister_hook(hook);
        hook = {};
    }
}

bool code_is(std::uint64_t image_size, std::uint64_t rva, std::span<const std::uint8_t> bytes) noexcept
{
    return rva + bytes.size() <= image_size &&
           std::memcmp(reinterpret_cast<const void*>(g_base + static_cast<std::uintptr_t>(rva)), bytes.data(),
                       bytes.size()) == 0;
}

vise_status_t start()
{
    vise_target_image_info_v1 image{};
    image.size = sizeof(image);
    const vise_host_api_v1* const table = g_host.get();
    if (!table->target_image)
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = table->target_image(table->ctx, &image); status != VISE_OK)
        return status;
    g_base = static_cast<std::uintptr_t>(image.base_address);
    if (!code_is(image.image_size, get_score_rva, get_score_bytes) ||
        !code_is(image.image_size, get_breaks_rva, get_breaks_bytes) ||
        !code_is(image.image_size, get_user_pause_rva, get_user_pause_bytes) ||
        !code_is(image.image_size, get_menu_pause_rva, get_menu_pause_bytes)) {
        g_host.log(VISE_LOG_ERROR, "hide-the-bible: this is not version 1.0.2.1 of the game; the mod stays off");
        return VISE_ERR_NOT_SUPPORTED;
    }
    g_get_score = reinterpret_cast<GetScoreFn*>(g_base + get_score_rva);
    g_get_breaks = reinterpret_cast<GetBreaksFn*>(g_base + get_breaks_rva);

    if (const auto status = g_host.register_hook(apply_rva, &on_apply, &g_apply, &g_hooks[0], apply_bytes);
        status != VISE_OK)
        return status;
    if (const auto status =
            g_host.register_hook(set_score_rva, &on_set_score, &g_set_score, &g_hooks[1], set_score_bytes);
        status != VISE_OK)
        return status;
    if (const auto status =
            g_host.register_hook(set_breaks_rva, &on_set_breaks, &g_set_breaks, &g_hooks[2], set_breaks_bytes);
        status != VISE_OK)
        return status;
    if (const auto status = g_host.register_tick(&on_tick, nullptr, &g_tick); status != VISE_OK)
        return status;

    g_stop = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_stop)
        return VISE_ERR_INTERNAL;
    g_thread = ::CreateThread(nullptr, 0, &watch_controller, nullptr, 0, nullptr);
    return g_thread ? VISE_OK : VISE_ERR_INTERNAL;
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (g_host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (!api.has_hooks())
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "hide-the-bible", MOD_VERSION, "ColorMeBoom"); status != VISE_OK)
        return status;

    g_host = api;
    if (const auto status = start(); status != VISE_OK) {
        api.log(VISE_LOG_ERROR, "hide-the-bible: could not start; morality is untouched");
        stop();
        g_host = vise::Host{nullptr};
        return status;
    }
    api.log(VISE_LOG_INFO, "hide-the-bible: ready; pause and click both sticks");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (!g_host || g_host.get() != host)
        return;
    stop();
    g_host = vise::Host{nullptr};
}
