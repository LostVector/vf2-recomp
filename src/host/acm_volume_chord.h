#pragma once

// Defer Select's credit until release so a chord cannot also insert a coin.
class acm_volume_chord {
    bool select_held = false;
    bool select_used = false;
    bool claimed[2]{};
    bool suppressed[2]{};

public:
    bool credit = false;
    int steps = 0;

    void begin_poll()
    {
        credit = false;
        steps = 0;
        for (unsigned side = 0; side < 2; ++side)
            suppressed[side] = claimed[side];
    }

    void select(int value)
    {
        if (value == 1 && !select_held) {
            select_held = true;
            select_used = false;
        } else if (value == 0 && select_held) {
            select_held = false;
            credit |= !select_used;
        }
    }

    void button(bool lower, int value)
    {
        if (value == 1) {
            claimed[lower] = suppressed[lower] = select_held;
            if (select_held) {
                select_used = true;
                steps += lower ? -1 : 1;
            }
        } else if (value == 0) {
            claimed[lower] = false;
        }
    }

    bool suppress(bool lower) const { return suppressed[lower]; }
};
