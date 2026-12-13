// SPDX-License-Identifier: MIT
#pragma once
#include "pour.h"
// Two-scale brewing in a stacked stand. Neither scale has an assigned place: the
// total scale carries everything (stand, cup scale, server, dripper, water), the cup
// scale only the server, so the total's gain since the pour is never smaller than
// the cup's. Water = total gain; beverage = cup gain; no empty server, no tare.
#define CW_DUO_SCALES 2
#define CW_DUO_HISTORY 128
#define CW_DUO_SWAP_CG 200            // the other scale gaining 2 g more...
#define CW_DUO_SWAP_US 2000000        // ...for 2 s swaps the roles
#define CW_DUO_POUR_QUIET_CG 50       // water within 0.5 g over the flow window: not pouring
#define CW_DUO_MIN_OUT_CG 500         // slow-drip hints start after 5 g of beverage
#define CW_DUO_SLOW_DRIP_US 1000000   // at least 1 s between observed 0.1 g rises
#define CW_DUO_DRIP_MAX_CG 20         // a larger step is flow/handling, not a slow drip
#define CW_DUO_FLOW_US 2000000        // out flow: beverage change over the last 2 s
#define CW_DUO_OPEN_CGPS 100          // drain start (valve open, press): out flow >= 1 g/s
#define CW_DUO_RISE_CG 10             // beverage rising: 0.1 g above its high-water mark
#define CW_DUO_SERVER_DROP_CG 500     // 5 g beverage drop tags a total drop as server handling
#define CW_DUO_LIFT_CG 3000           // 30 g drop: dripper lift (total) or server lift (cup)
#define CW_DUO_SETTLE_US 1000000      // settled: 1 s within 0.2 g
#define CW_DUO_IMPULSE_SETTLE_US 3000000 // >40 g/s upward impulse (e.g. Switch press) needs 3 s flat
#define CW_DUO_SETTLE_CG 20
#define CW_DUO_CUP_LIFT_MIN_CG 1500   // >= 15 g beverage before server lift can end brew
#define CW_DUO_CUP_LIFT_US 1200000    // server must stay off scale >= 1.2 s to confirm end
#define CW_DUO_CUP_MAX_CGPS 2500      // max physical cup flow: 25 g/s (covers AeroPress press)
#define CW_DUO_CUP_MIN_CGPS (-200)    // downward slope < -2 g/s is disturbance / lift start
#define CW_DUO_CUP_SPIKE_MIN_CGPS 300 // minimum jump (3 g/s) above 3x prior drip rate
#define CW_DUO_CUP_BASE_US 1500000    // prior drip-rate baseline window: 1.5 s
#define CW_DUO_CUP_CLEAN_US 600000    // 0.6 s of contiguous clean curve stops anomaly walk
#define CW_DUO_CUP_LOOKBACK_US 2000000 // max 2 s backward disturbance window before lift
#define CW_DUO_START_FLOW_MIN_CGPS 30    // probe-less start bandpass lower bound: 0.3 g/s (blocks drift)
#define CW_DUO_START_FLOW_MAX_CGPS 4000  // probe-less start bandpass upper bound: 40.0 g/s (blocks bumps/placement)
#define CW_DUO_START_FRAMES 4            // minimum consecutive in-band rising frames (including onset)
#define CW_DUO_START_US 500000           // minimum sustained flow duration: 0.5 s from onset
#define CW_DUO_START_GAIN_CG 150         // minimum cumulative water gain: 1.5 g above zero
#define CW_DUO_START_STALL_US 300000     // flat reading >= 0.3 s resets start candidate
#define CW_DUO_START_ONSET_MAX_CG 1500   // max single onset jump after >1 s quiet gap: 15.0 g
typedef struct {int64_t us;int32_t cg;} cw_duo_sample_t;
typedef struct {cw_duo_sample_t s[CW_DUO_HISTORY];unsigned count,next;} cw_duo_ring_t;
typedef struct {int64_t onset_us,last_us;int32_t last_cg,zero[CW_DUO_SCALES];unsigned frames;} cw_duo_rise_t;
typedef enum {CW_DUO_ARMED,CW_DUO_BREWING,CW_DUO_ENDED} cw_duo_phase_t;
typedef enum {CW_DUO_WAIT,CW_DUO_START,CW_DUO_NO_ZERO} cw_duo_start_t;
typedef enum {CW_DUO_NONE,CW_DUO_LIFTED} cw_duo_event_t;
typedef struct {
    cw_pour_t pour[CW_DUO_SCALES];
    cw_duo_rise_t rise[CW_DUO_SCALES];
    int32_t raw[CW_DUO_SCALES];bool raw_valid[CW_DUO_SCALES];int64_t raw_us[CW_DUO_SCALES];
    cw_duo_phase_t phase;
    int32_t zero[CW_DUO_SCALES];int64_t onset_us;
    unsigned total;int64_t swap_since;
    cw_duo_ring_t gain[CW_DUO_SCALES];
    int32_t water_cg,out_cg;
    int32_t out_high;int64_t out_rise_us;
    unsigned slow_drip_seq; // observed weight steps, not a count of physical droplets
    int32_t out_cgps,peak_cgps;
    bool open_valid;int64_t open_us;
    bool level_valid,lift_server;int32_t level_cg,lift_out_cg;int64_t level_us,lift_since;
    bool settling,settle_impulse;int32_t settle_min,settle_max;int64_t settle_first,settle_last;
    bool total_prev_valid,cup_prev_valid;int32_t total_prev_cg,cup_prev_cg;int64_t total_prev_us,cup_prev_us;
    int32_t cup_high_cg;int64_t cup_lift_since,cup_flat_since;
    int64_t end_us;int32_t end_water,end_out;
} cw_duo_t;
void cw_duo_reset(cw_duo_t *d);
// Arming forgets probe triggers and the temperature baseline, keeping weight history.
void cw_duo_rearm(cw_duo_t *d);
// Return from an ended brew to active brewing (user pressed Back on Waiting TDS).
void cw_duo_resume_brew(cw_duo_t *d);
// Product-rounded weight from channel 0 or 1. A scale may notify only when its
// reading changes, so its last value holds until the next one.
void cw_duo_weight(cw_duo_t *d,unsigned scale,int64_t us,int32_t cg);
// Synchronized pair from a dual-sensor scale (Timemore Black Mirror 2) carrying
// both channels in one notification at the same timestamp.
void cw_duo_weights(cw_duo_t *d,int64_t us,int32_t cg0,int32_t cg1);
// Feed one real Ready weight. Without a recent bed reading, successive gains on
// this scale can confirm the pour against both scales' pre-pour plateaus.
cw_duo_start_t cw_duo_ready_weight(cw_duo_t *d,unsigned scale,int64_t us,int32_t cg,bool probe_missing);
// Synchronized dual-sensor Ready packet.
cw_duo_start_t cw_duo_ready_weights(cw_duo_t *d,int64_t us,int32_t cg0,int32_t cg1,bool probe_missing);
void cw_duo_probe(cw_duo_t *d,int64_t us,bool valid,float celsius);
// Armed: the probe trigger plus either scale rising 0.5 g above its own plateau starts
// the brew; the rising scale is the total scale. NO_ZERO: a scale had no plateau.
cw_duo_start_t cw_duo_check(cw_duo_t *d,int64_t now);
// Brewing or ended: evaluated after weights and on the probe clock (held readings
// remain valid). Only LIFTED ends the brew; quiet/slow dripping is advisory only.
// RESUMED returns an ended brew to brewing when water is poured again.
cw_duo_event_t cw_duo_step(cw_duo_t *d,int64_t now);
