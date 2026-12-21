#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

class daytona_panel_pedals {
    const bool legacy = [] {
        const char *mode = std::getenv("DAYTONA_PANEL_PEDALS");
        return mode && std::strcmp(mode, "legacy") == 0;
    }();
    const float step;
    const float throttle_decay;
    const float brake_decay;
    float throttle = 56.0f;
    float brake = 56.0f;

    static int adc(float value, float span)
    {
        return 0x20 + int(std::lround(std::clamp((value - 56.0f) / span, 0.0f, 1.0f) * 192.0f));
    }

public:
    explicit daytona_panel_pedals(float tick_seconds)
        : step(20.0f * tick_seconds),
          throttle_decay(std::pow(15.0f / 16.0f, step)),
          brake_decay(std::pow(0.5f, step)) {}

    void update(int &accelerator_adc, int &brake_adc, bool gas, bool braking, bool cabinet_race)
    {
        if (!cabinet_race || legacy) {
            throttle = brake = 56.0f;
            accelerator_adc = std::clamp(accelerator_adc + (gas ? 18 : -24), 0x20, 0xe0);
            brake_adc = std::clamp(brake_adc + (braking ? 18 : -24), 0x20, 0xe0);
            return;
        }

        // Saturn '95 digital input, f_0602fda4/race_pedals, normalized as in f_0602eff0.
        // https://github.com/danisandoval/Hornet/blob/8073a5e324ad006b8967e2b999986914c4092212/src/game/code_0602f.cpp
        if (gas) {
            throttle += 10.0f * step;
            if (throttle >= 160.0f) throttle = 184.0f;
        } else {
            throttle = throttle >= 176.0f ? throttle - step : throttle * throttle_decay;
            if (throttle < 111.0f) throttle = 56.0f;
        }
        brake = braking ? std::min(216.0f, brake + 40.0f * step)
                        : std::max(56.0f, brake * brake_decay);
        accelerator_adc = adc(throttle, 128.0f);
        brake_adc = adc(brake, 96.0f);
    }
};
