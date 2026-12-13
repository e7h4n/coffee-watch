// SPDX-License-Identifier: MIT
#pragma once
#include "difluid_rs.h"
#include "duo.h"
typedef enum {CW_HOME,CW_BREWER,CW_READY,CW_BREW,CW_TDS,CW_REPORT} cw_stage_t;
// Carousel order; record and UI names use the same indices.
typedef enum {CW_V60,CW_SWITCH,CW_AEROPRESS,CW_HOOP} cw_brewer_t;
// Watch-owned dry coffee dose, adjusted in 0.5 g steps while Ready and persisted
// by the host when pouring starts.
#define CW_DOSE_DEFAULT_CG 1500
#define CW_DOSE_STEP_CG 50
#define CW_DOSE_MIN_CG 100
#define CW_DOSE_MAX_CG 10000
typedef struct {uint32_t elapsed_ms;int32_t dose_cg,water_cg;bool dose_valid,water_valid;} cw_result_t;
typedef struct {
    cw_stage_t stage;
    unsigned generation,brewer,scale_epoch;
    bool scale_ready,rs_ready,interrupted,live_valid;
    int32_t live_cg[CW_DUO_SCALES];
    int64_t live_us;
    int32_t dose_cg,brew_dose_cg,beverage_cg;
    bool brew_dose_valid,result_valid,beverage_valid,tds_valid;
    int64_t onset_us,wait_tds_us;
    cw_result_t result;
    float tds,temperature,refraction,extraction,retention,ratio;
    char error[64];
    bool probe_observed,probe_valid;
    int64_t probe_last_valid_us,probe_us;
    cw_duo_t duo;
} cw_flow_t;
// Centigrams rounded half away from zero to the product precision, 0.1 g.
int32_t cw_mass_cg(int32_t value);
// Switch (valve-closed steep, then a full drain) and AeroPress (inverted or
// outlet-closed steep, one full press, no bypass dilution) leave brew at cup
// strength in the grounds, so extraction counts all added water (immersion
// formula). V60 and Hoop use the measured beverage mass.
bool cw_brewer_immersion(unsigned brewer);
void cw_init(cw_flow_t *s);
// Home keeps the brewer carousel position and saved watch dose for the next brew.
void cw_home(cw_flow_t *s);
// Load or set the watch dose (clamped to [CW_DOSE_MIN_CG, CW_DOSE_MAX_CG]).
void cw_set_dose(cw_flow_t *s,int32_t dose_cg);
// Adjust the watch dose in 0.5 g steps while Ready. Returns true when changed.
bool cw_adjust_dose(cw_flow_t *s,int delta_steps);
void cw_scale_link(cw_flow_t *s,bool connected,unsigned epoch);
void cw_rs_link(cw_flow_t *s,bool connected);
// Confirming a brewer arms dual-scale pour detection immediately (CW_READY).
void cw_choose(cw_flow_t *s,unsigned brewer);
// Dual-sensor weight notification (Timemore Black Mirror 2) for the active connection.
void cw_scale_weights(cw_flow_t *s,unsigned epoch,int32_t ch0_cg,int32_t ch1_cg,int64_t us);
// Bed-probe reading (10 Hz). Confirms a pour with a temperature rise; without a
// recent reading, successive weight gains on either sensor start the brew.
void cw_probe_message(cw_flow_t *s,bool valid,float celsius,int64_t us);
void cw_rs_message(cw_flow_t *s,const rs_event_t *e,int64_t us);
void cw_back(cw_flow_t *s);
// Added water while brewing (total sensor gain since the pour).
int32_t cw_brew_water(const cw_flow_t *s);
