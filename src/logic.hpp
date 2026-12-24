// The mod's rules, free of Windows and of the game so they can be unit tested.
#pragma once

#include <cstdint>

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

} // namespace bible
