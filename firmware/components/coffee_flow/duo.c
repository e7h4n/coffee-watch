// SPDX-License-Identifier: MIT
#include "duo.h"
#include <string.h>
void cw_duo_reset(cw_duo_t *d) {memset(d,0,sizeof *d);}
void cw_duo_rearm(cw_duo_t *d) {
    for(unsigned i=0;i<CW_DUO_SCALES;i++) {cw_pour_rearm(&d->pour[i]);memset(&d->gain[i],0,sizeof d->gain[i]);}
    memset(d->rise,0,sizeof d->rise);
    d->phase=CW_DUO_ARMED;
}
void cw_duo_resume_brew(cw_duo_t *d) {
    if(d->phase!=CW_DUO_ENDED)return;
    d->phase=CW_DUO_BREWING;
    d->level_valid=false;d->settling=false;d->settle_impulse=false;
    d->lift_since=0;d->lift_server=false;d->cup_lift_since=0;d->cup_flat_since=0;
    d->total_prev_valid=false;d->cup_prev_valid=false;
    d->cup_high_cg=d->out_cg>0?d->out_cg:0;
}
static const cw_duo_sample_t *at(const cw_duo_ring_t *r,unsigned k) {return &r->s[(r->next+CW_DUO_HISTORY-1-k)%CW_DUO_HISTORY];}
static void push(cw_duo_ring_t *r,int64_t us,int32_t cg) {
    r->s[r->next]=(cw_duo_sample_t){us,cg};r->next=(r->next+1)%CW_DUO_HISTORY;if(r->count<CW_DUO_HISTORY)r->count++;
}
// Range over [now-span, now], including the value carried in from before the window;
// a scale that notifies only on change is steady between notifications. False until
// the history reaches back to the start of the window.
static bool range(const cw_duo_ring_t *r,int64_t now,int64_t span,int32_t *spread) {
    if(!r->count)return false;
    int32_t lo=at(r,0)->cg,hi=lo;
    for(unsigned k=0;k<r->count;k++) {
        const cw_duo_sample_t *s=at(r,k);
        if(s->cg<lo)lo=s->cg;
        if(s->cg>hi)hi=s->cg;
        if(s->us<=now-span) {*spread=hi-lo;return true;}
    }
    return false;
}
static void settle(cw_duo_t *d,int32_t v,int64_t us) {
    // Flag >40 g/s upward impulses (e.g. pressing a Switch valve lever) so transient
    // mechanical presses cannot pollute level_cg; genuine water plateaus still settle.
    if(d->total_prev_valid&&us>d->total_prev_us) {
        int64_t dg=(int64_t)v-d->total_prev_cg,dt=us-d->total_prev_us;
        if(dg>CW_DUO_SETTLE_CG&&dg*1000000/dt>CW_DUO_START_FLOW_MAX_CGPS)d->settle_impulse=true;
    }
    d->total_prev_valid=true;d->total_prev_cg=v;d->total_prev_us=us;
    if(d->settle_impulse&&d->level_valid&&v<=d->level_cg+CW_DUO_SERVER_DROP_CG)d->settle_impulse=false;
    int32_t lo=v<d->settle_min?v:d->settle_min,hi=v>d->settle_max?v:d->settle_max;
    if(!d->settling||hi-lo>CW_DUO_SETTLE_CG) {
        d->settling=true;d->settle_min=d->settle_max=v;d->settle_first=d->settle_last=us;return;
    }
    d->settle_min=lo;d->settle_max=hi;d->settle_last=us;
}
static bool settled(const cw_duo_t *d,int64_t now) {
    int64_t req=d->settle_impulse?CW_DUO_IMPULSE_SETTLE_US:CW_DUO_SETTLE_US;
    return d->settling&&now-d->settle_first>=req;
}
static void track_cup_high(cw_duo_t *d,int32_t g_cup,int64_t us) {
    bool smooth=true;
    if(d->cup_prev_valid&&us>d->cup_prev_us) {
        int64_t dg=(int64_t)g_cup-d->cup_prev_cg,dt=us-d->cup_prev_us;
        if(dg>CW_DUO_SETTLE_CG&&dg*1000000/dt>CW_DUO_CUP_MAX_CGPS)smooth=false;
        if(dg>=-CW_DUO_SETTLE_CG&&dg<=CW_DUO_SETTLE_CG) {
            if(!d->cup_flat_since)d->cup_flat_since=d->cup_prev_us;
        } else d->cup_flat_since=0;
    } else d->cup_flat_since=0;
    d->cup_prev_valid=true;d->cup_prev_cg=g_cup;d->cup_prev_us=us;
    bool settled_cup=d->cup_flat_since&&us-d->cup_flat_since>=500000;
    if((smooth||settled_cup)&&g_cup>d->cup_high_cg)d->cup_high_cg=g_cup;
}
// The value a scale showed at time t: its last notification at or before t.
static int32_t value_at(const cw_duo_ring_t *r,int64_t t) {
    for(unsigned k=0;k<r->count;k++)if(at(r,k)->us<=t)return at(r,k)->cg;
    return r->count?at(r,r->count-1)->cg:0;
}
#define CW_DUO_HOLD_US 150000
void cw_duo_weight(cw_duo_t *d,unsigned scale,int64_t us,int32_t cg) {
    if(scale>=CW_DUO_SCALES)return;
    d->raw[scale]=cg;d->raw_valid[scale]=true;d->raw_us[scale]=us;
    if(d->phase==CW_DUO_ARMED) {
        cw_pour_weight(&d->pour[scale],us,cg);
        // A scale that notifies only on change is steady meanwhile: hold its value so a
        // still scale still shows the plateau its zero comes from.
        unsigned o=1-scale;
        if(d->raw_valid[o]&&us-d->raw_us[o]>=CW_DUO_HOLD_US)cw_pour_weight(&d->pour[o],us,d->raw[o]);
        return;
    }
    push(&d->gain[scale],us,cg-d->zero[scale]);
    unsigned cup=1-d->total;
    // Roles: the larger gain is the total scale; a sustained lead of the other swaps them.
    int32_t g_total=d->raw[d->total]-d->zero[d->total],g_cup=d->raw[cup]-d->zero[cup];
    if(!d->lift_since&&g_cup>g_total+CW_DUO_SWAP_CG) {
        if(!d->swap_since)d->swap_since=us;
        else if(us-d->swap_since>=CW_DUO_SWAP_US) {
            d->total=cup;cup=1-d->total;d->swap_since=0;d->settling=false;d->settle_impulse=false;
            d->level_valid=false;d->lift_since=0;d->lift_server=false;d->cup_lift_since=0;
            d->total_prev_valid=false;d->cup_prev_valid=false;
            d->out_high=g_total;d->out_rise_us=us;d->cup_high_cg=g_total>0?g_total:0;
            int32_t t=g_total;g_total=g_cup;g_cup=t;
        }
    } else d->swap_since=0;
    d->water_cg=g_total;d->out_cg=g_cup;
    if(scale==d->total)settle(d,g_total,us);
    else track_cup_high(d,g_cup,us);
    if(g_cup>=d->out_high+CW_DUO_RISE_CG) {
        int32_t spread;
        // Only real cup notifications can produce a hint. With 0.1 g scales this
        // is a newly observed mass step, never a promise to resolve each droplet.
        if(d->phase==CW_DUO_BREWING&&scale==cup&&g_cup>=CW_DUO_MIN_OUT_CG&&
           g_cup-d->out_high<=CW_DUO_DRIP_MAX_CG&&us-d->out_rise_us>=CW_DUO_SLOW_DRIP_US&&
           range(&d->gain[d->total],us,CW_DUO_FLOW_US,&spread)&&spread<CW_DUO_POUR_QUIET_CG)
            d->slow_drip_seq++;
        d->out_high=g_cup;d->out_rise_us=us;
    }
}
void cw_duo_weights(cw_duo_t *d,int64_t us,int32_t cg0,int32_t cg1) {
    if((d->raw_valid[0]&&us<=d->raw_us[0])||(d->raw_valid[1]&&us<=d->raw_us[1]))return;
    int32_t prev_cup=d->raw_valid[1-d->total]?d->raw[1-d->total]:INT32_MIN;
    d->raw[0]=cg0;d->raw_valid[0]=true;d->raw_us[0]=us;
    d->raw[1]=cg1;d->raw_valid[1]=true;d->raw_us[1]=us;
    if(d->phase==CW_DUO_ARMED) {
        cw_pour_weight(&d->pour[0],us,cg0);
        cw_pour_weight(&d->pour[1],us,cg1);
        return;
    }
    push(&d->gain[0],us,cg0-d->zero[0]);
    push(&d->gain[1],us,cg1-d->zero[1]);
    unsigned cup=1-d->total;
    int32_t g_total=d->raw[d->total]-d->zero[d->total],g_cup=d->raw[cup]-d->zero[cup];
    bool swapped=false;
    if(!d->lift_since&&g_cup>g_total+CW_DUO_SWAP_CG) {
        if(!d->swap_since)d->swap_since=us;
        else if(us-d->swap_since>=CW_DUO_SWAP_US) {
            d->total=cup;cup=1-d->total;d->swap_since=0;d->settling=false;d->settle_impulse=false;
            d->level_valid=false;d->lift_since=0;d->lift_server=false;d->cup_lift_since=0;
            d->total_prev_valid=false;d->cup_prev_valid=false;
            d->out_high=g_total;d->out_rise_us=us;d->cup_high_cg=g_total>0?g_total:0;
            int32_t t=g_total;g_total=g_cup;g_cup=t;
            swapped=true;
        }
    } else d->swap_since=0;
    d->water_cg=g_total;d->out_cg=g_cup;
    settle(d,g_total,us);
    track_cup_high(d,g_cup,us);
    if(g_cup>=d->out_high+CW_DUO_RISE_CG) {
        int32_t spread;
        bool cup_changed=!swapped&&d->raw[cup]!=prev_cup;
        if(d->phase==CW_DUO_BREWING&&cup_changed&&g_cup>=CW_DUO_MIN_OUT_CG&&
           g_cup-d->out_high<=CW_DUO_DRIP_MAX_CG&&us-d->out_rise_us>=CW_DUO_SLOW_DRIP_US&&
           range(&d->gain[d->total],us,CW_DUO_FLOW_US,&spread)&&spread<CW_DUO_POUR_QUIET_CG)
            d->slow_drip_seq++;
        d->out_high=g_cup;d->out_rise_us=us;
    }
}
// Out flow over the last 2 s, with each scale's last value held between notifications.
static void out_flow(cw_duo_t *d,int64_t now) {
    const cw_duo_ring_t *r=&d->gain[1-d->total];
    if(!r->count)return;
    int32_t old=value_at(r,now-CW_DUO_FLOW_US);
    int64_t rate=(int64_t)(d->out_cg-old)*1000000/CW_DUO_FLOW_US;
    d->out_cgps=rate>0?(int32_t)rate:0;
    if(d->out_cgps>d->peak_cgps)d->peak_cgps=d->out_cgps;
    // The drain began at the first sample 0.3 g above the start of the window.
    if(!d->open_valid&&d->out_cgps>=CW_DUO_OPEN_CGPS)
        for(unsigned k=r->count;k-->0;) {
            const cw_duo_sample_t *s=at(r,k);
            if(s->us>now-CW_DUO_FLOW_US&&s->cg>=old+30) {d->open_valid=true;d->open_us=s->us;break;}
        }
}
void cw_duo_probe(cw_duo_t *d,int64_t us,bool valid,float celsius) {
    if(d->phase!=CW_DUO_ARMED)return;
    for(unsigned i=0;i<CW_DUO_SCALES;i++) {
        // If a change-only scale is silent while stationary, hold its last reading
        // on the probe clock so a probe-triggered pour still has a plateau.
        if(d->raw_valid[i]&&us-d->raw_us[i]>=CW_DUO_HOLD_US)cw_pour_weight(&d->pour[i],us,d->raw[i]);
        cw_pour_probe(&d->pour[i],us,valid,celsius);
    }
}
static cw_duo_start_t start_brew(cw_duo_t *d, unsigned total, const int32_t zero[CW_DUO_SCALES],
                                 int64_t onset, int64_t now) {
    memcpy(d->zero, zero, sizeof d->zero);
    d->total = total;
    d->onset_us = onset;
    d->phase = CW_DUO_BREWING;
    d->swap_since=0;d->out_high=0;d->out_rise_us=onset;d->out_cgps=d->peak_cgps=0;d->open_valid=false;
    d->level_valid=false;d->settling=false;d->settle_impulse=false;d->lift_since=0;d->lift_server=false;
    d->slow_drip_seq=0;d->total_prev_valid=false;d->cup_prev_valid=false;d->cup_high_cg=0;d->cup_lift_since=0;d->cup_flat_since=0;
    for (unsigned k = 0; k < CW_DUO_SCALES; k++) {
        memset(&d->gain[k], 0, sizeof d->gain[k]);
        push(&d->gain[k], now, d->raw[k] - zero[k]);
    }
    d->water_cg = d->raw[total] - zero[total];
    d->out_cg = d->raw[1-total] - zero[1-total];
    return CW_DUO_START;
}
cw_duo_start_t cw_duo_check(cw_duo_t *d,int64_t now) {
    if(d->phase!=CW_DUO_ARMED)return CW_DUO_WAIT;
    for(unsigned i=0;i<CW_DUO_SCALES;i++) {
        int32_t zero[CW_DUO_SCALES];int64_t onset;
        cw_pour_result_t r=cw_pour_check(&d->pour[i],now,&zero[i],&onset);
        if(r==CW_POUR_NO_ZERO)return CW_DUO_NO_ZERO;
        if(r!=CW_POUR_START)continue;
        // The other scale's zero is its own plateau before the same trigger.
        unsigned o=1-i;
        if(!cw_pour_zero(&d->pour[o],d->pour[i].trigger_us,&zero[o],NULL))return CW_DUO_NO_ZERO;
        return start_brew(d,i,zero,onset,now);
    }
    return CW_DUO_WAIT;
}
// A connected change-only scale holds its last real reading until the next
// notification. Take its plateau before ingesting the new, possibly rising value.
static bool weight_zero(const cw_duo_t *d, unsigned scale, int64_t us, int32_t *zero) {
    if (!d->raw_valid[scale]) return false;
    if (us - d->raw_us[scale] >= CW_POUR_PLATEAU_US) {
        *zero = d->raw[scale];
        return true;
    }
    return cw_pour_zero(&d->pour[scale], us, zero, NULL);
}
static bool in_start_band(int64_t dg, int64_t dt) {
    if (dg <= 0 || dt <= 0) return false;
    int64_t flow = dg * 1000000 / dt;
    return flow >= CW_DUO_START_FLOW_MIN_CGPS && flow <= CW_DUO_START_FLOW_MAX_CGPS;
}
static bool weight_confirms_pour(cw_duo_t *d, unsigned scale, int64_t us, int32_t cg) {
    cw_duo_rise_t *rise = &d->rise[scale];
    if (!d->raw_valid[scale]) return false;

    if (rise->frames) {
        int64_t dt = us - rise->last_us;
        int64_t dg = (int64_t)cg - rise->last_cg;
        if (dt <= 0) return false;
        if (dg == 0) {
            if (dt >= CW_DUO_START_STALL_US) rise->frames = 0;
            return false;
        }
        if (dt <= CW_POUR_GAP_US && in_start_band(dg, dt)) {
            rise->last_us = us;
            rise->last_cg = cg;
            rise->frames++;
            return rise->frames >= CW_DUO_START_FRAMES &&
                   us - rise->onset_us >= CW_DUO_START_US &&
                   (int64_t)cg - rise->zero[scale] >= CW_DUO_START_GAIN_CG;
        }
        // Any out-of-band step (drop, >40 g/s impact, <0.3 g/s drift, or >1 s gap) resets.
        rise->frames = 0;
        if (dt <= CW_POUR_GAP_US) return false;
    }

    // Freeze both zeros at the first in-band rise above the pre-pour plateau.
    int64_t step_dg = (int64_t)cg - d->raw[scale];
    int64_t step_dt = us - d->raw_us[scale];
    if (step_dg <= 0 || step_dt <= 0) return false;
    if (step_dt <= CW_POUR_GAP_US) {
        if (!in_start_band(step_dg, step_dt)) return false;
    } else if (step_dg > CW_DUO_START_ONSET_MAX_CG) {
        return false;
    }

    unsigned other = 1 - scale;
    if (!weight_zero(d, scale, us, &rise->zero[scale])) return false;
    int64_t previous = (int64_t)d->raw[scale] - rise->zero[scale];
    int64_t delta = (int64_t)cg - rise->zero[scale];
    if (previous >= -CW_POUR_SPREAD_CG && previous <= CW_POUR_SPREAD_CG &&
        delta >= CW_POUR_ONSET_CG &&
        weight_zero(d, other, us, &rise->zero[other])) {
        rise->onset_us = us;
        rise->last_us = us;
        rise->last_cg = cg;
        rise->frames = 1;
    }
    return false;
}
cw_duo_start_t cw_duo_ready_weight(cw_duo_t *d, unsigned scale, int64_t us, int32_t cg, bool probe_missing) {
    if (scale >= CW_DUO_SCALES || d->phase != CW_DUO_ARMED) return CW_DUO_WAIT;
    if (d->raw_valid[scale] && us <= d->raw_us[scale]) return CW_DUO_WAIT;
    bool pouring = probe_missing && weight_confirms_pour(d, scale, us, cg);
    cw_duo_weight(d, scale, us, cg);
    cw_duo_start_t result = cw_duo_check(d, us);
    if (!pouring || result != CW_DUO_WAIT) return result;
    return start_brew(d, scale, d->rise[scale].zero, d->rise[scale].onset_us, us);
}
cw_duo_start_t cw_duo_ready_weights(cw_duo_t *d, int64_t us, int32_t cg0, int32_t cg1, bool probe_missing) {
    if (d->phase != CW_DUO_ARMED) return CW_DUO_WAIT;
    if ((d->raw_valid[0] && us <= d->raw_us[0]) || (d->raw_valid[1] && us <= d->raw_us[1])) return CW_DUO_WAIT;
    bool p0 = probe_missing && weight_confirms_pour(d, 0, us, cg0);
    bool p1 = probe_missing && weight_confirms_pour(d, 1, us, cg1);
    cw_duo_weights(d, us, cg0, cg1);
    cw_duo_start_t result = cw_duo_check(d, us);
    if (result != CW_DUO_WAIT) return result;
    if (!p0 && !p1) return CW_DUO_WAIT;
    unsigned total = p0 && p1
        ? ((int64_t)cg1 - d->rise[1].zero[1] > (int64_t)cg0 - d->rise[0].zero[0] ? 1 : 0)
        : (p0 ? 0 : 1);
    return start_brew(d, total, d->rise[total].zero, d->rise[total].onset_us, us);
}
static int32_t prior_cup_rate(const cw_duo_ring_t *r, unsigned prev_k) {
    const cw_duo_sample_t *prev = at(r, prev_k);
    const cw_duo_sample_t *old = prev;
    for (unsigned j = prev_k + 1; j < r->count; j++) {
        old = at(r, j);
        if (prev->us - old->us >= CW_DUO_CUP_BASE_US) break;
    }
    int64_t span = prev->us - old->us;
    if (span < 400000) return 0;
    int64_t rate = ((int64_t)prev->cg - old->cg) * 1000000 / span;
    return rate > 0 ? (int32_t)rate : 0;
}
// Walk backward from lift_us along the cup curve, stripping any trailing grab/press
// spikes or vibration without using a fixed time offset. Stops once 0.6 s of
// contiguous smooth/flat readings is seen before the lift or disturbance.
static bool clean_cup_before(const cw_duo_ring_t *r, int64_t lift_us, int32_t *out_cg, int64_t *end_us) {
    unsigned pre = r->count;
    for (unsigned k = 0; k < r->count; k++) {
        if (at(r, k)->us < lift_us) { pre = k; break; }
    }
    if (pre >= r->count) return false;
    unsigned clean = pre;
    int64_t clean_span_end = at(r, pre)->us;
    for (unsigned k = pre; k + 1 < r->count; k++) {
        const cw_duo_sample_t *cur = at(r, k);
        const cw_duo_sample_t *prev = at(r, k + 1);
        if (lift_us - cur->us > CW_DUO_CUP_LOOKBACK_US) break;
        int64_t dt = cur->us - prev->us;
        int64_t dg = (int64_t)cur->cg - prev->cg;
        bool anomaly = false;
        if (dt > 0) {
            int64_t rate = dg * 1000000 / dt;
            int32_t base = prior_cup_rate(r, k + 1);
            int64_t spike_lim = (int64_t)base * 3;
            if (spike_lim < CW_DUO_CUP_SPIKE_MIN_CGPS) spike_lim = CW_DUO_CUP_SPIKE_MIN_CGPS;
            if (rate > CW_DUO_CUP_MAX_CGPS || rate < CW_DUO_CUP_MIN_CGPS || dg < -CW_DUO_SETTLE_CG ||
                (dg > CW_DUO_SETTLE_CG && rate > spike_lim)) {
                anomaly = true;
            }
        }
        if (anomaly) {
            clean = k + 1;
            clean_span_end = prev->us;
        } else if (clean_span_end - prev->us >= CW_DUO_CUP_CLEAN_US) {
            break;
        }
    }
    *out_cg = at(r, clean)->cg;
    int64_t start_us = clean > 0 ? at(r, clean - 1)->us : lift_us;
    *end_us = start_us < lift_us ? start_us : lift_us;
    return true;
}
cw_duo_event_t cw_duo_step(cw_duo_t *d,int64_t now) {
    if(d->phase!=CW_DUO_BREWING)return CW_DUO_NONE;
    out_flow(d,now);
    unsigned cup=1-d->total;
    // Path B: lifting the server (or whole setup) after >= 15 g beverage ends the brew
    // once the cup stays >= 30 g below its clean high for 1.2 s.
    if(d->cup_high_cg>=CW_DUO_CUP_LIFT_MIN_CG&&d->out_cg<=d->cup_high_cg-CW_DUO_LIFT_CG) {
        if(!d->cup_lift_since)d->cup_lift_since=d->raw_us[cup];
        else if(now-d->cup_lift_since>=CW_DUO_CUP_LIFT_US) {
            int32_t clean_out=d->cup_high_cg;
            int64_t end_us=d->cup_lift_since;
            clean_cup_before(&d->gain[cup],d->cup_lift_since,&clean_out,&end_us);
            int32_t end_water=d->level_valid?d->level_cg:value_at(&d->gain[d->total],end_us);
            d->phase=CW_DUO_ENDED;d->end_us=end_us;d->end_water=end_water;d->end_out=clean_out;
            return CW_DUO_LIFTED;
        }
    } else d->cup_lift_since=0;
    // Path A: lifting the dripper only (total drops >= 30 g and settles for 1 s while
    // the server remains on the cup scale).
    if(d->level_valid&&d->water_cg<=d->level_cg-CW_DUO_LIFT_CG) {
        if(!d->lift_since) {d->lift_since=d->raw_us[d->total];d->lift_out_cg=value_at(&d->gain[cup],d->lift_since-1000000);d->lift_server=false;}
        // Latch a correlated server fall until the total mass recovers; server removal
        // settles via Path B above rather than ending with a negative cup reading.
        if(d->out_cg<d->lift_out_cg-CW_DUO_SERVER_DROP_CG)d->lift_server=true;
    } else {d->lift_since=0;d->lift_server=false;}
    if(settled(d,now)) {
        int32_t v=(d->settle_min+d->settle_max)/2;
        if(d->level_valid&&d->lift_since&&v<=d->level_cg-CW_DUO_LIFT_CG) {
            // A fresh cup reading distinguishes a dripper lift from a server
            // removal whose cup-scale notification has not arrived yet.
            if(d->raw_us[cup]<d->lift_since)return CW_DUO_NONE;
            if(d->lift_server)return CW_DUO_NONE;
            d->phase=CW_DUO_ENDED;d->end_us=d->lift_since;d->end_water=d->level_cg;d->end_out=d->out_cg;
            return CW_DUO_LIFTED;
        }
        if(!d->level_valid||v>d->level_cg-CW_DUO_LIFT_CG) {
            d->level_cg=v;d->level_us=d->settle_last;d->level_valid=true;d->settle_impulse=false;
        }
    }
    return CW_DUO_NONE;
}
