// The mod's rules, free of Windows and of the game so they can be unit tested.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace bible {

inline constexpr std::uint16_t left_stick_click = 0x0040;  // XINPUT_GAMEPAD_LEFT_THUMB
inline constexpr std::uint16_t right_stick_click = 0x0080; // XINPUT_GAMEPAD_RIGHT_THUMB
inline constexpr std::uint16_t both_sticks = left_stick_click | right_stick_click;

// Fires once each time both sticks become pressed together while paused.
// A chord already held when the pause starts does not count, and the sticks
// must be let go before it can fire again.
class PausedChord {
public:
    // `buttons` is one controller's XInput button mask.
    constexpr bool update(bool paused, std::uint16_t buttons) noexcept
    {
        if (!paused) {
            armed_ = false;
            return false;
        }
        if ((buttons & both_sticks) == 0u) {
            armed_ = true;
            return false;
        }
        if (armed_ && (buttons & both_sticks) == both_sticks) {
            armed_ = false;
            return true;
        }
        return false;
    }

private:
    bool armed_ = false;
};

// A negative change is a penalty. Zero, gains and NaN go to the game as they are.
constexpr bool blocks_change(bool hidden, float amount) noexcept
{
    return hidden && amount < 0.0f;
}

// Scripts can also write the score outright: only a lower one is a penalty.
constexpr bool blocks_score(bool hidden, float current, float next) noexcept
{
    return hidden && next < current;
}

// Breaking points count up towards the profile that can't be redeemed.
constexpr bool blocks_breaking_points(bool hidden, std::int32_t current, std::int32_t next) noexcept
{
    return hidden && next > current;
}

// Custom missions of script mods say about once a second that one is on. The
// time is counted in script ticks, so a pause does not use it up. It runs out
// by itself if the script that said so is gone.
class MissionWatch {
public:
    static constexpr double lease = 4.0;  // seconds without word until it is over
    static constexpr double after = 3.0;  // what the last seconds cost arrives late

    // `payload` is JSON: {"owner":"name","on":true}, in any order.
    void hear(std::string_view payload)
    {
        const std::string_view who = owner(payload);
        if (says(payload, "true")) {
            owner_ = who;
            left_ = lease;
        } else if (says(payload, "false") && who == owner_ && left_ > after) {
            left_ = after; // others say "off" too, as they start
        }
    }
    void tick(double dt) noexcept
    {
        if (left_ > 0.0 && dt > 0.0)
            left_ -= dt;
    }
    [[nodiscard]] bool on() const noexcept { return left_ > 0.0; }

private:
    static bool blank(char c) noexcept { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    static std::string_view value(std::string_view text, std::string_view key)
    {
        const auto at = text.find(key);
        if (at == std::string_view::npos)
            return {};
        text.remove_prefix(at + key.size());
        while (!text.empty() && (blank(text.front()) || text.front() == ':'))
            text.remove_prefix(1);
        return text;
    }
    static bool says(std::string_view text, std::string_view what) { return value(text, "\"on\"").starts_with(what); }
    static std::string_view owner(std::string_view text)
    {
        text = value(text, "\"owner\"");
        if (text.empty() || text.front() != '"')
            return {};
        text.remove_prefix(1);
        return text.substr(0, text.find('"'));
    }

    std::string owner_;
    double left_ = 0.0;
};

} // namespace bible
