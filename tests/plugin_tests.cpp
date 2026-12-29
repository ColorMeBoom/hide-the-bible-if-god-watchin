// Loads the real .asi into a stand-in host: a blank image that holds only the
// bytes the mod looks for, "original" functions that act on a fake record, and
// a fake controller. No game is involved.
#include "check.hpp"

#include <vise.hpp>
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

struct Record {
    float score = 0.0f;
    std::int32_t breaks = 0;
} g_record;

constexpr std::size_t image_size = 0xB000000;
std::uint8_t* g_image = nullptr;
std::map<std::uint64_t, void*> g_detours;
vise_tick_fn g_tick = nullptr;
vise_event_fn g_event = nullptr;
std::vector<std::string> g_hints;
std::string g_log;

void original_apply(void* record, std::uint32_t, float amount) { static_cast<Record*>(record)->score += amount; }
void original_set_score(std::uint32_t, float score) { g_record.score = score; }
void original_set_breaks(std::uint32_t, std::int32_t count) { g_record.breaks = count; }
Record* find_record(std::uint32_t) { return &g_record; }

void VISE_CALL host_log(void*, vise_log_level_t, vise_str_view_t text)
{
    g_log.append(vise::view(text)).append("\n");
}
vise_status_t VISE_CALL host_register_tick(void*, vise_tick_fn fn, void*, vise_handle_t* out)
{
    g_tick = fn;
    out->id = 100;
    return VISE_OK;
}
vise_status_t VISE_CALL host_unregister_tick(void*, vise_handle_t)
{
    g_tick = nullptr;
    return VISE_OK;
}
vise_status_t VISE_CALL host_subscribe(void*, vise_str_view_t name, vise_event_fn fn, void*, vise_handle_t* out)
{
    CHECK(vise::view(name) == "sm.mission_on");
    g_event = fn;
    out->id = 200;
    return VISE_OK;
}
vise_status_t VISE_CALL host_unsubscribe(void*, vise_handle_t handle)
{
    CHECK(handle.id == 200);
    g_event = nullptr;
    return VISE_OK;
}
vise_status_t VISE_CALL host_capability(void*, vise_str_view_t, int32_t* present)
{
    *present = 1;
    return VISE_OK;
}
vise_status_t VISE_CALL host_native(void*, std::uint64_t, vise_native_ctx_v1* call)
{
    CHECK(call->arg_count == 7);
    g_hints.emplace_back(reinterpret_cast<const char*>(call->args[0]));
    return VISE_OK;
}
vise_status_t VISE_CALL host_image(void*, vise_target_image_info_v1* out)
{
    out->base_address = reinterpret_cast<std::uintptr_t>(g_image);
    out->image_size = image_size;
    return VISE_OK;
}
vise_status_t VISE_CALL host_hook(void*, const vise_hook_desc_v1* desc, vise_handle_t* out)
{
    if (desc->expected_len == 0 || std::memcmp(g_image + desc->target_rva, desc->expected, desc->expected_len) != 0)
        return VISE_ERR_NOT_FOUND;
    void* original = nullptr;
    switch (desc->target_rva) {
    case 0x2848910: original = reinterpret_cast<void*>(&original_apply); break;
    case 0x450FB70: original = reinterpret_cast<void*>(&original_set_score); break;
    case 0x450FBE0: original = reinterpret_cast<void*>(&original_set_breaks); break;
    default: return VISE_ERR_INVALID_ARG;
    }
    *desc->original = original;
    g_detours[desc->target_rva] = desc->detour;
    out->id = desc->target_rva;
    return VISE_OK;
}
vise_status_t VISE_CALL host_unhook(void*, vise_handle_t handle)
{
    g_detours.erase(handle.id);
    return VISE_OK;
}

void put(std::uint64_t rva, std::vector<std::uint8_t> bytes) { std::memcpy(g_image + rva, bytes.data(), bytes.size()); }

void build_image()
{
    g_image = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, image_size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    put(0x2848910, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x58,
                    0x01, 0x00, 0x00});
    put(0x450FB70, {0x48, 0x83, 0xEC, 0x38, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x20, 0xC5, 0xF8, 0x28, 0xF1, 0xE8, 0x9D,
                    0x70, 0x62, 0xFD});
    put(0x450FBE0, {0x56, 0x48, 0x83, 0xEC, 0x20, 0x89, 0xD6, 0xE8, 0x34, 0x70, 0x62, 0xFD});
    // The getters run: both call the lookup at 0x1B36C20, then read our record.
    put(0x4516290, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x87, 0x09, 0x62, 0xFD, 0xF3, 0x0F, 0x10, 0x00, 0x48, 0x83, 0xC4,
                    0x28, 0xC3}); // movss xmm0, [rax]
    put(0x45162F0, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x27, 0x09, 0x62, 0xFD, 0x8B, 0x40, 0x04, 0x48, 0x83, 0xC4, 0x28,
                    0xC3}); // mov eax, [rax+4]
    put(0x523C900, {0x8A, 0x05, 0xDA, 0x19, 0x98, 0x05, 0xC3});
    put(0x523C910, {0x0F, 0xB6, 0x05, 0xCA, 0x19, 0x98, 0x05, 0xC3});
    put(0x4F7B6A0, {0x80, 0x3D, 0xD1, 0xAB, 0x4C, 0x02, 0x00, 0x0F, 0x95, 0xC0, 0xC3});
    put(0x4DF8430, {0x48, 0x8D, 0x41, 0x18, 0xC3});
    put(0x1B36C20, {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0}); // jmp find_record
    const auto target = reinterpret_cast<std::uintptr_t>(&find_record);
    std::memcpy(g_image + 0x1B36C22, &target, sizeof(target));
}

template <typename Fn>
Fn load(HMODULE module, const char* name)
{
    const FARPROC found = ::GetProcAddress(module, name);
    Fn fn = nullptr;
    std::memcpy(&fn, &found, sizeof(fn));
    return fn;
}

void change(float amount)
{
    reinterpret_cast<void (*)(void*, std::uint32_t, float)>(g_detours.at(0x2848910))(&g_record, 7, amount);
}
void set_score(float score) { reinterpret_cast<void (*)(std::uint32_t, float)>(g_detours.at(0x450FB70))(1, score); }
void set_breaks(std::int32_t n)
{
    reinterpret_cast<void (*)(std::uint32_t, std::int32_t)>(g_detours.at(0x450FBE0))(1, n);
}
// The HUD manager's table with the pause menu as its second component.
struct Hud {
    std::uint64_t vtable[6] = {};
    std::uint8_t component[0x40] = {};
    std::uint64_t entries[4] = {};
    std::uint8_t manager[0x30] = {};
} g_hud;

void build_hud()
{
    const auto address = [](const void* p) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p)); };
    g_hud.vtable[5] = address(g_image) + 0x4DF8430;
    const std::uint64_t vtable = address(g_hud.vtable);
    std::memcpy(g_hud.component, &vtable, 8);
    g_hud.component[0x34] = 2; // may show
    g_hud.component[0x3A] = 1; // not shown
    g_hud.entries[0] = 0x00000001;
    g_hud.entries[2] = 0x01C46AD2;
    g_hud.entries[3] = address(g_hud.component);
    const std::uint64_t entries = address(g_hud.entries);
    std::memcpy(g_hud.manager + 0x20, &entries, 8);
    g_hud.manager[0x28] = 2;
    const std::uint64_t manager = address(g_hud.manager);
    std::memcpy(g_image + 0x999ABD8, &manager, 8);
}
void show_pause_menu(bool on)
{
    reinterpret_cast<volatile std::uint8_t*>(g_hud.component)[0x3A] = on ? 2 : 1;
    ::Sleep(150);
}

void pause(std::uint64_t rva, bool on)
{
    *reinterpret_cast<volatile std::uint8_t*>(g_image + rva) = on ? 1 : 0;
    ::Sleep(150);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3)
        return 2;
    build_image();
    const HMODULE xinput = ::LoadLibraryA(argv[2]);
    const HMODULE mod = ::LoadLibraryA(argv[1]);
    CHECK(xinput != nullptr);
    CHECK(mod != nullptr);
    if (!xinput || !mod)
        return 1;
    const auto press = load<void (*)(std::uint16_t)>(xinput, "test_press");
    const auto take_buzzes = load<int (*)()>(xinput, "test_take_buzzes");
    const auto init = load<vise_status_t(VISE_CALL*)(const vise_host_api_v1*, vise_plugin_info_v1*)>(mod, "vise_plugin_init");
    const auto shutdown = load<void(VISE_CALL*)(const vise_host_api_v1*)>(mod, "vise_plugin_shutdown");
    CHECK(init && shutdown);

    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.log = &host_log;
    host.register_tick = &host_register_tick;
    host.unregister_tick = &host_unregister_tick;
    host.query_capability = &host_capability;
    host.invoke_native = &host_native;
    host.target_image = &host_image;
    host.register_hook = &host_hook;
    host.unregister_hook = &host_unhook;
    host.subscribe_event = &host_subscribe;
    host.unsubscribe_event = &host_unsubscribe;
    vise_plugin_info_v1 info{};
    info.size = sizeof(info);

    const auto click = [&](std::uint16_t mask) {
        press(mask);
        ::Sleep(150);
        press(0);
        ::Sleep(700); // longer than either buzz
    };

    // Another version of the game: refuse, and leave nothing behind.
    g_image[0x2848910] ^= 0xFF;
    CHECK(init(&host, &info) != VISE_OK);
    CHECK(g_detours.empty() && g_tick == nullptr);
    g_image[0x2848910] ^= 0xFF;
    g_image[0x523C912] ^= 0xFF;
    CHECK(init(&host, &info) != VISE_OK);
    CHECK(g_detours.empty() && g_tick == nullptr);
    g_image[0x523C912] ^= 0xFF;

    CHECK(init(&host, &info) == VISE_OK);
    CHECK(g_detours.size() == 3 && g_tick != nullptr);
    if (g_detours.size() != 3 || !g_tick) {
        std::printf("%s", g_log.c_str());
        return 1;
    }

    // A session starts with penalties on, and the sticks do nothing in play.
    click(0x00C0);
    change(-10.0f);
    CHECK(g_record.score == -10.0f);
    set_breaks(1);
    CHECK(g_record.breaks == 1);

    // A custom mission: penalties are off while it says so, and shortly after.
    const auto mission = [&](std::string_view payload) {
        g_event(nullptr, vise::view(std::string_view("sm.mission_on")), vise::view(payload));
        g_tick(nullptr, 0.03);
    };
    mission(R"({"on":true,"owner":"rico"})");
    change(-10.0f);
    set_score(-50.0f);
    set_breaks(5);
    CHECK(g_record.score == -10.0f && g_record.breaks == 1);
    change(2.0f);
    CHECK(g_record.score == -8.0f);
    mission(R"({"on":false,"owner":"rico"})");
    change(-10.0f);
    CHECK(g_record.score == -8.0f);
    g_tick(nullptr, 3.5);
    CHECK(g_log.find("mission is over (4 penalties ignored)") != std::string::npos);
    change(-2.0f);
    CHECK(g_record.score == -10.0f);
    CHECK(g_hints.empty() && take_buzzes() == 0);

    // One stick while paused does nothing either.
    pause(0xABBE2E1, true);
    click(0x0040);
    CHECK(take_buzzes() == 0);

    // Both: one long buzz, and the hint once play resumes.
    click(0x00C0);
    CHECK(take_buzzes() == 1);
    g_tick(nullptr, 0.03);
    CHECK(g_hints.empty()); // still paused
    pause(0xABBE2E1, false);
    g_tick(nullptr, 0.03);
    g_tick(nullptr, 0.03);
    CHECK(g_hints.size() == 1 && g_hints.back() == "Bible hidden");

    change(-25.0f);
    CHECK(g_record.score == -10.0f);
    change(3.0f); // gains still count
    CHECK(g_record.score == -7.0f);
    set_score(-60.0f);
    CHECK(g_record.score == -7.0f);
    set_score(-2.0f);
    CHECK(g_record.score == -2.0f);
    set_breaks(2);
    CHECK(g_record.breaks == 1);
    set_breaks(0);
    CHECK(g_record.breaks == 0);

    // A pause that toggles twice leaves it as it was, without a hint.
    pause(0xABBE2E0, true);
    click(0x00C0);
    click(0x00C0);
    CHECK(take_buzzes() == 3);
    pause(0xABBE2E0, false);
    g_tick(nullptr, 0.03);
    CHECK(g_hints.size() == 1);
    change(-1.0f);
    CHECK(g_record.score == -2.0f);

    // Off again: two short buzzes, and penalties count.
    pause(0xABBE2E1, true);
    click(0x00C0);
    CHECK(take_buzzes() == 2);
    pause(0xABBE2E1, false);
    g_tick(nullptr, 0.03);
    CHECK(g_hints.size() == 2 && g_hints.back() == "Bible back out");
    CHECK(g_log.find("(4 penalties ignored)") != std::string::npos);
    change(-5.0f);
    CHECK(g_record.score == -7.0f);
    set_breaks(1);
    CHECK(g_record.breaks == 1);

    // The other two signs of a pause work alone too: a filed request, and the
    // pause menu being on screen.
    pause(0x7446278, true);
    click(0x00C0);
    CHECK(take_buzzes() == 1);
    pause(0x7446278, false);
    build_hud();
    click(0x00C0); // the menu exists but isn't shown
    CHECK(take_buzzes() == 0);
    show_pause_menu(true);
    click(0x00C0);
    CHECK(take_buzzes() == 2);
    show_pause_menu(false);
    // A table that points nowhere is not a pause, and not a crash.
    g_hud.entries[3] = 0x10;
    click(0x00C0);
    CHECK(take_buzzes() == 0);
    g_tick(nullptr, 0.03);
    CHECK(g_log.find("saw a pause (signals 15, controllers 2, toggles 6)") != std::string::npos);

    shutdown(&host);
    CHECK(g_detours.empty() && g_tick == nullptr && g_event == nullptr);

    if (g_failures == 0)
        std::puts("plugin: all passed");
    else
        std::printf("%s", g_log.c_str());
    return g_failures != 0;
}
