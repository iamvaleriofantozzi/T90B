#include "t90b.h"
#include <assert.h>

static uint8_t output;
void board_set_heater_pwm(uint8_t duty) { output = duty; }

static uint8_t steady_duty_at(int16_t tip_dc) {
    heater_ctrl_t ctrl;
    heater_init(&ctrl);
    assert(heater_rearm(&ctrl, FAULT_NONE, true, 0U));
    for (uint32_t ms = 0U; ms <= 1350U; ms += 270U) {
        heater_record_sample(&ctrl, FAULT_NONE, ms);
        heater_step(&ctrl, true, 300, tip_dc, FAULT_NONE, ms);
    }
    return output;
}

int main(void) {
    heater_ctrl_t ctrl;
    t90b_state_t ui;
    heater_init(&ctrl);
    ui_init(&ui, T90B_PREFS_MAGIC_OK, 0);
    ui.screen = UI_SCREEN_STANDBY;
    ui.preset_c = 400;
    ui.tip_temp_dc = 3917;
    heater_ui_step(&ctrl, &ui, 0, BTN_SHORT, BTN_NONE);
    assert(ctrl.armed);

    /* Replay the recorded approach measurements with their actual, sparse
     * timestamps. The final 4148 reading is a lone conversion spike
     * (+18.5 C in 329 ms, physically impossible) and must be rejected
     * instead of tripping the heater. */
    static const struct { uint16_t before_ms; int16_t tip_dc; } trace[] = {
        {3837,3937}, {3567,3934}, {3297,3929}, {3027,3939}, {2757,3962},
        {2489,3952}, {2219,3938}, {1949,3952}, {1679,3953}, {1409,3949},
        {1139,3954}, {869,3952}, {599,3951}, {329,3963}, {0,4148}
    };
    for (unsigned i = 0; i < sizeof(trace) / sizeof(trace[0]); ++i) {
        ui.tip_temp_dc = trace[i].tip_dc;
        heater_ui_step(&ctrl, &ui, 4166U - trace[i].before_ms, BTN_NONE, BTN_NONE);
        if (trace[i].before_ms) {
            assert(ctrl.armed);
            assert(ui.heat_error == HEAT_ERR_NONE);
            /* Even during the transition, the ceiling stays below the
             * 400 C hold estimate plus 8 percentage points per degree left. */
            assert(output <= 20 + (4000 - ui.tip_temp_dc) * 8 / 10);
        }
    }
    /* The spike was rejected: the held reading still drives control. */
    assert(ctrl.armed && ui.heat_error == HEAT_ERR_NONE);
    assert(ui.tip_temp_dc == 3963 && output > 0 && output <= 20 + 37 * 3 / 10);

    /* A confirming second sample accepts the shift and trips overtemp. */
    ui.tip_temp_dc = 4160;
    heater_ui_step(&ctrl, &ui, 4436U, BTN_NONE, BTN_NONE);
    assert(ui.heat_error == HEAT_ERR_OVERTEMP && output == 0 && ctrl.tripped);
    assert(ui.heat_error_reference_dc == 4100 && ui.heat_error_tip_dc == 4160);
    assert(ctrl.trip_reason & FAULT_THERMAL);

    /* Acknowledge, then record the first valid sample after the trip. The tip
     * cools gradually, so readings return without triggering the spike filter. */
    ui.faults = FAULT_NONE;
    ui.tip_temp_dc = 4100;
    heater_ui_step(&ctrl, &ui, 4571U, BTN_NONE, BTN_NONE);
    assert(output == 0 && !ctrl.armed);
    unsigned last = (ui.heat_trace_next + HEAT_TRACE_COUNT - 1) % HEAT_TRACE_COUNT;
    assert(!ui.heat_after_pending && ui.heat_trace[last].ms - ui.heat_trip_ms == 135);
    assert(ui.heat_trace[last].tip_dc == 4100 && ui.heat_trace[last].duty_pct == 0);
    ui.tip_temp_dc = 3960;
    heater_ui_step(&ctrl, &ui, 4841U, BTN_NONE, BTN_NONE);
    ui.faults = FAULT_NONE;
    heater_ui_step(&ctrl, &ui, 5111U, BTN_SHORT, BTN_NONE);
    assert(output == 0 && !ctrl.armed && ui.heat_error == HEAT_ERR_NONE);

    /* A hot start ramps up gently, then still commands near-hold power. */
    ui.faults = FAULT_NONE;
    ui.screen = UI_SCREEN_STANDBY;
    ui.tip_temp_dc = 3960;
    heater_ui_step(&ctrl, &ui, 5300U, BTN_SHORT, BTN_NONE);
    assert(ctrl.armed);
    for (unsigned i = 0; i < 10U; ++i) {
        ui.tip_temp_dc = 3960;
        heater_ui_step(&ctrl, &ui, 5570U + i * 270U, BTN_NONE, BTN_NONE);
        assert(ctrl.armed && ui.heat_error == HEAT_ERR_NONE);
        assert(output <= 32);
        if (i >= 6U) {
            assert(output >= 25);
        }
    }

    /* Enter at 285 C and require two samples at or below 280 C to recover.
     * An intervening sample in the hysteresis band clears the pending count. */
    heater_init(&ctrl);
    ui.screen = UI_SCREEN_STANDBY;
    ui.tip_temp_dc = 2840;
    ui.preset_c = 300;
    heater_ui_step(&ctrl, &ui, 8540U, BTN_SHORT, BTN_NONE);
    assert(ctrl.armed && !ctrl.pid_maintaining);
    static const int16_t recovery_trace[] = {2850, 2820, 2800, 2810, 2800, 2800};
    for (unsigned i = 0; i < sizeof(recovery_trace) / sizeof(recovery_trace[0]); ++i) {
        ui.tip_temp_dc = recovery_trace[i];
        heater_ui_step(&ctrl, &ui, 8810U + i * 270U, BTN_NONE, BTN_NONE);
        assert(ctrl.armed && ctrl.pid_maintaining == (i < 5U));
    }

    /* The fine PID remains active on either side of the preset. */
    const uint8_t below = steady_duty_at(2990);
    const uint8_t at_target = steady_duty_at(3000);
    const uint8_t above = steady_duty_at(3010);
    assert(below > at_target && below <= 17U);
    assert(at_target == 14U);
    assert(above > 0U && above < at_target);
    return 0;
}
