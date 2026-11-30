#include "t90b.h"
#include <assert.h>

static uint8_t output;
void board_set_heater_pwm(uint8_t duty) { output = duty; }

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
            /* Coast ceiling: the 400 C hold estimate plus 8% per degree left. */
            assert(output <= 45 + (4000 - ui.tip_temp_dc) * 8 / 10);
        }
    }
    /* The spike was rejected: the held reading still drives control. */
    assert(ctrl.armed && ui.heat_error == HEAT_ERR_NONE);
    assert(ui.tip_temp_dc == 3963 && output > 0 && output <= 45 + 37 * 8 / 10);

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

    /* No-stall: a small steady error must still command near-hold power.
     * The hold estimate is 20% at 400 C, the slope adds 3% per degree left. */
    ui.faults = FAULT_NONE;
    ui.screen = UI_SCREEN_STANDBY;
    ui.tip_temp_dc = 3960;
    heater_ui_step(&ctrl, &ui, 5300U, BTN_SHORT, BTN_NONE);
    assert(ctrl.armed);
    for (unsigned i = 0; i < 10U; ++i) {
        ui.tip_temp_dc = 3960;
        heater_ui_step(&ctrl, &ui, 5570U + i * 270U, BTN_NONE, BTN_NONE);
        assert(ctrl.armed && ui.heat_error == HEAT_ERR_NONE);
        assert(output >= 25 && output <= 20 + 40 * 8 / 10);
    }
    return 0;
}
