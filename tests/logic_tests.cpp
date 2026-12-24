#include "check.hpp"
#include "logic.hpp"

#include <cmath>

using namespace bible;

int main()
{
    PausedChord chord;
    CHECK(!chord.update(false, both_sticks)); // not paused: nothing
    CHECK(!chord.update(true, both_sticks));  // held into the pause: nothing
    CHECK(!chord.update(true, 0));
    CHECK(!chord.update(true, left_stick_click)); // one stick, then the other
    CHECK(chord.update(true, both_sticks));
    CHECK(!chord.update(true, both_sticks));      // held: once only
    CHECK(!chord.update(true, right_stick_click)); // one let go and pressed again: not yet
    CHECK(!chord.update(true, both_sticks));
    CHECK(!chord.update(true, 0));
    CHECK(chord.update(true, both_sticks | 0x1000)); // other buttons don't matter
    CHECK(!chord.update(false, 0));
    CHECK(!chord.update(true, 0));
    CHECK(chord.update(true, both_sticks)); // a later pause

    CHECK(!blocks_change(false, -5.0f));
    CHECK(blocks_change(true, -5.0f));
    CHECK(!blocks_change(true, 0.0f));
    CHECK(!blocks_change(true, 5.0f));
    CHECK(!blocks_change(true, std::nanf("")));

    CHECK(!blocks_score(false, 0.0f, -50.0f));
    CHECK(blocks_score(true, 0.0f, -50.0f));
    CHECK(!blocks_score(true, -50.0f, -50.0f));
    CHECK(!blocks_score(true, -50.0f, 0.0f));

    CHECK(!blocks_breaking_points(false, 0, 1));
    CHECK(blocks_breaking_points(true, 0, 1));
    CHECK(!blocks_breaking_points(true, 2, 2));
    CHECK(!blocks_breaking_points(true, 2, 0));

    if (g_failures == 0)
        std::puts("logic: all passed");
    return g_failures != 0;
}
