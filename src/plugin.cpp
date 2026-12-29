// Hide the Bible If God Watchin
//
// Pause the game and click both analogue sticks: morality penalties are
// ignored until it is done again or the game is closed. Gains still count.
//
// The pause menu stops the game's scripts, and script ticks with them, so the
// controller is read on a thread of the mod's own. Penalties are stopped where
// the game applies them, not undone afterwards.

#include "banner.hpp"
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
#include <string>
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

// The game has no single pause flag. Scripts set one byte, the frontend another,
// and any other system can file a pause request, which sets a third. The little
// functions that return them hold the distance to each, so they prove the offsets.
constexpr std::uint64_t user_pause_rva = 0xABBE2E0;
constexpr std::uint64_t menu_pause_rva = 0xABBE2E1;
constexpr std::uint64_t get_user_pause_rva = 0x523C900;
constexpr std::uint8_t get_user_pause_bytes[] = {0x8A, 0x05, 0xDA, 0x19, 0x98, 0x05, 0xC3};
constexpr std::uint64_t get_menu_pause_rva = 0x523C910;
constexpr std::uint8_t get_menu_pause_bytes[] = {0x0F, 0xB6, 0x05, 0xCA, 0x19, 0x98, 0x05, 0xC3};

constexpr std::uint64_t request_pause_rva = 0x7446278;
constexpr std::uint64_t get_request_pause_rva = 0x4F7B6A0;
constexpr std::uint8_t get_request_pause_bytes[] = {0x80, 0x3D, 0xD1, 0xAB, 0x4C, 0x02,
                                                    0x00, 0x0F, 0x95, 0xC0, 0xC3};

// The pause menu itself: a component in the HUD manager's table of
// { u32 name hash, pointer }. Its state is where this function says it is.
constexpr std::uint64_t hud_manager_rva = 0x999ABD8;
constexpr std::uint64_t hud_state_rva = 0x4DF8430;
constexpr std::uint8_t hud_state_bytes[] = {0x48, 0x8D, 0x41, 0x18, 0xC3};
constexpr std::uint32_t pause_menu_hash = 0x01C46AD2;

constexpr std::uint64_t show_hint_native = 0x56495345484E5431; // VISE::_SHOW_HINT

// ---------------------------------------------------------------------------
// State. Never saved: every session starts with penalties on.

std::atomic<bool> g_hidden{false};  // by the player
std::atomic<bool> g_mission{false}; // by a custom mission that is on
std::atomic<std::uint32_t> g_blocked{0};
std::atomic<std::uint32_t> g_toggles{0};
std::atomic<bool> g_told{false}; // the last toggle's message was shown while paused
std::atomic<std::uint32_t> g_pause_seen{0}; // every pause signal seen this session, for the log
std::atomic<std::uint32_t> g_pads_seen{0};  // controllers that answered during a pause, one bit each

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
std::uint32_t g_logged_pause = 0;
vise_handle_t g_event{};
bible::MissionWatch g_missions; // script tick thread only
HANDLE g_stop = nullptr;
HANDLE g_thread = nullptr;

bool hidden() noexcept
{
    return g_hidden.load(std::memory_order_relaxed);
}

bool blocking() noexcept
{
    return hidden() || g_mission.load(std::memory_order_relaxed);
}

void count_blocked() noexcept
{
    g_blocked.fetch_add(1, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// The hooks. These run on the game's threads: no natives, no logging.

void on_apply(void* record, std::uint32_t reason, float amount)
{
    if (bible::blocks_change(blocking(), amount)) {
        count_blocked();
        return;
    }
    g_apply(record, reason, amount);
}

void on_set_score(std::uint32_t character, float score)
{
    if (blocking() && bible::blocks_score(true, g_get_score(character), score)) {
        count_blocked();
        return;
    }
    g_set_score(character, score);
}

void on_set_breaks(std::uint32_t character, std::int32_t count)
{
    if (blocking() && bible::blocks_breaking_points(true, g_get_breaks(character), count)) {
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

// The game may free what it points at while this thread reads it, so its
// structures are copied through the system, which fails instead of faulting.
template <typename T>
bool read(std::uintptr_t address, T& out) noexcept
{
    SIZE_T got = 0;
    return ::ReadProcessMemory(::GetCurrentProcess(), reinterpret_cast<const void*>(address), &out, sizeof(out),
                               &got) != 0 &&
           got == sizeof(out);
}

bool pause_menu_shown() noexcept
{
    struct Entry {
        std::uint32_t hash;
        std::uint32_t pad;
        std::uint64_t component;
    };
    static_assert(sizeof(Entry) == 16);
    std::uint64_t manager = 0;
    std::uint64_t entries = 0;
    std::uint16_t count = 0;
    if (!read(g_base + hud_manager_rva, manager) || manager == 0 || !read(manager + 0x20, entries) ||
        !read(manager + 0x28, count) || entries == 0)
        return false;
    std::array<Entry, 64> table{}; // the game has 29
    if (count == 0 || count > table.size())
        return false;
    SIZE_T got = 0;
    const SIZE_T size = count * sizeof(Entry);
    if (!::ReadProcessMemory(::GetCurrentProcess(), reinterpret_cast<const void*>(entries), table.data(), size, &got) ||
        got != size)
        return false;
    for (std::uint16_t i = 0; i < count; ++i) {
        if (table[i].hash != pause_menu_hash)
            continue;
        const std::uint64_t component = table[i].component;
        std::uint64_t vtable = 0;
        std::uint64_t state_fn = 0;
        std::uint32_t visibility = 0;
        std::uint16_t hidden_by = 0;
        std::uint8_t state = 0;
        return read(component, vtable) && read(vtable + 0x28, state_fn) && state_fn == g_base + hud_state_rva &&
               read(component + 0x34, visibility) && read(component + 0x38, hidden_by) &&
               read(component + 0x3A, state) && state == 2 && hidden_by == 0 &&
               ((visibility & 2u) != 0 || (visibility & 1u) == 0);
    }
    return false;
}

// Which of the pause signals are on; 0 while playing.
constexpr std::uint32_t pause_script = 1;
constexpr std::uint32_t pause_frontend = 2;
constexpr std::uint32_t pause_request = 4;
constexpr std::uint32_t pause_menu = 8;

std::uint32_t pause_signals() noexcept
{
    const auto on = [](std::uint64_t rva) {
        return *reinterpret_cast<const volatile std::uint8_t*>(g_base + static_cast<std::uintptr_t>(rva)) != 0;
    };
    return (on(user_pause_rva) ? pause_script : 0) | (on(menu_pause_rva) ? pause_frontend : 0) |
           (on(request_pause_rva) ? pause_request : 0) | (pause_menu_shown() ? pause_menu : 0);
}

// False once the mod is being stopped.
bool wait(DWORD ms) noexcept
{
    return ::WaitForSingleObject(g_stop, ms) == WAIT_TIMEOUT;
}

// The controller answers too: one long buzz when penalties go off, two short ones when they return.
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

// The player's own sounds: HideTheBible\\on.wav and off.wav beside the .asi.
// Either may be missing. A new sound cuts off the one still playing.
class Sounds {
public:
    Sounds() noexcept
    {
        HMODULE self = nullptr;
        if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR>(&g_hidden), &self))
            return;
        std::array<wchar_t, 1024> path{};
        const DWORD length = ::GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0 || length >= path.size())
            return;
        try {
            const std::wstring file(path.data(), length);
            const std::wstring beside = file.substr(0, file.find_last_of(L"\\/") + 1);
            folder_ = beside + L"HideTheBible\\";
            // VISE can run a copy of the .asi from a folder inside plugins.
            if (::GetFileAttributesW(folder_.c_str()) == INVALID_FILE_ATTRIBUTES)
                folder_ = beside + L"..\\HideTheBible\\";
        } catch (...) {
            return;
        }
        if (const HMODULE winmm = ::LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
            play_ = proc<PlayFn>(winmm, "PlaySoundW");
    }
    ~Sounds()
    {
        if (play_)
            play_(nullptr, nullptr, 0);
    }
    Sounds(const Sounds&) = delete;
    Sounds& operator=(const Sounds&) = delete;

    void play(bool now_hidden) const noexcept
    {
        if (!play_)
            return;
        constexpr DWORD async = 0x1, no_default = 0x2, filename = 0x20000; // SND_*
        try {
            const std::wstring file = folder_ + (now_hidden ? L"on.wav" : L"off.wav");
            if (::GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES)
                play_(file.c_str(), nullptr, async | no_default | filename);
        } catch (...) {
        }
    }

private:
    using PlayFn = BOOL(WINAPI*)(LPCWSTR, HMODULE, DWORD);
    std::wstring folder_;
    PlayFn play_ = nullptr;
};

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

    const Sounds sounds;
    bible::Banner banner;
    std::array<bible::PausedChord, pad_count> chords{};
    std::array<ULONGLONG, pad_count> ask_again{};
    bool is_paused = false;
    while (wait(is_paused ? poll_ms : idle_ms)) {
        const std::uint32_t signals = pause_signals();
        is_paused = signals != 0;
        g_pause_seen.fetch_or(signals, std::memory_order_relaxed);
        if (!is_paused) {
            banner.hide();
            banner.update();
            for (auto& chord : chords)
                (void)chord.update(false, 0);
            continue;
        }
        banner.update();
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
            g_pads_seen.fetch_or(1u << pad, std::memory_order_relaxed);
            if (!chords[pad].update(true, state.buttons))
                continue;
            const bool now_hidden = !g_hidden.load(std::memory_order_relaxed);
            g_hidden.store(now_hidden, std::memory_order_relaxed);
            g_told.store(now_hidden ? banner.show(L"Bible hidden", L"Morality penalties are off")
                                    : banner.show(L"Bible back out", L"Morality penalties count again"),
                         std::memory_order_relaxed);
            g_toggles.fetch_add(1, std::memory_order_release);
            sounds.play(now_hidden);
            buzz(set_state, pad, now_hidden);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// The script tick: stopped while paused, so this runs on return to play.

// The game's hint box gets in the way of play, so it is only for when the
// message could not be shown over the pause menu, and it is short.
void show_hint(const char* title, const char* body) noexcept
{
    if (g_told.load(std::memory_order_relaxed))
        return;
    vise::NativeCall call;
    call.push_u64(reinterpret_cast<std::uintptr_t>(title));
    call.push_u64(reinterpret_cast<std::uintptr_t>(body));
    call.push_f32(2.5f);
    for (int i = 0; i < 4; ++i)
        call.push_u32(0);
    (void)g_host.invoke_native(show_hint_native, call);
}

// ---------------------------------------------------------------------------
// Custom missions

constexpr std::string_view mission_event = "sm.mission_on";

void VISE_CALL on_mission(void*, vise_str_view_t, vise_str_view_t payload)
{
    g_missions.hear(vise::view(payload));
}

void watch_missions(double dt) noexcept
{
    g_missions.tick(dt);
    if (g_missions.on() == g_mission.load(std::memory_order_relaxed))
        return;
    const bool on = g_missions.on();
    g_mission.store(on, std::memory_order_relaxed);
    if (on) {
        if (!hidden())
            g_blocked.store(0, std::memory_order_relaxed);
        g_host.log(VISE_LOG_INFO, "hide-the-bible: a custom mission is on, morality penalties are ignored");
        return;
    }
    char line[112];
    std::snprintf(line, sizeof(line), "hide-the-bible: the custom mission is over (%u penalties ignored)",
                  static_cast<unsigned>(g_blocked.load(std::memory_order_relaxed)));
    g_host.log(VISE_LOG_INFO, line);
}

void VISE_CALL on_tick(void*, double dt)
{
    if (pause_signals() != 0)
        return;
    watch_missions(dt);
    // For bug reports: which signals this session's pauses showed.
    if (const std::uint32_t seen = g_pause_seen.load(std::memory_order_relaxed); seen != g_logged_pause) {
        g_logged_pause = seen;
        char text[96];
        std::snprintf(text, sizeof(text), "hide-the-bible: saw a pause (signals %u, controllers %u, toggles %u)",
                      static_cast<unsigned>(seen), static_cast<unsigned>(g_pads_seen.load(std::memory_order_relaxed)),
                      static_cast<unsigned>(g_toggles.load(std::memory_order_relaxed)));
        g_host.log(VISE_LOG_INFO, text);
    }
    const std::uint32_t toggles = g_toggles.load(std::memory_order_acquire);
    if (toggles == g_announced)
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
    if (vise_handle_valid(g_event))
        (void)g_host.unsubscribe_event(g_event);
    g_event = {};
    g_missions = {};
    g_mission.store(false, std::memory_order_relaxed);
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
        !code_is(image.image_size, get_menu_pause_rva, get_menu_pause_bytes) ||
        !code_is(image.image_size, get_request_pause_rva, get_request_pause_bytes) ||
        !code_is(image.image_size, hud_state_rva, hud_state_bytes)) {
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

    // Without the event bus only the sticks switch the penalties off.
    if (g_host.subscribe_event(mission_event, &on_mission, nullptr, &g_event) != VISE_OK)
        g_host.log(VISE_LOG_WARN, "hide-the-bible: can't hear of custom missions");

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
