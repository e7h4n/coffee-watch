// SPDX-License-Identifier: MIT
#include "coffee_flow.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
int32_t cw_mass_cg(int32_t v) {return (int32_t)((v>=0?((int64_t)v+5)/10:-((-(int64_t)v+5)/10))*10);}
bool cw_brewer_immersion(unsigned brewer) {return brewer==CW_SWITCH||brewer==CW_AEROPRESS;}
static int32_t clamp_dose(int32_t cg) {
    cg=cw_mass_cg(cg);
    if(cg<CW_DOSE_MIN_CG)return CW_DOSE_MIN_CG;
    if(cg>CW_DOSE_MAX_CG)return CW_DOSE_MAX_CG;
    return cg;
}
static void change(cw_flow_t *s,cw_stage_t stage) {s->stage=stage;s->generation++;s->error[0]=0;}
void cw_init(cw_flow_t *s) {memset(s,0,sizeof *s);s->stage=CW_HOME;s->dose_cg=CW_DOSE_DEFAULT_CG;}
void cw_home(cw_flow_t *s) {
    bool connected=s->scale_ready,rs=s->rs_ready,live=s->live_valid;
    unsigned generation=s->generation+1,brewer=s->brewer,epoch=s->scale_epoch;
    int32_t dose=s->dose_cg,ch0=s->live_cg[0],ch1=s->live_cg[1];
    int64_t live_us=s->live_us;
    bool observed=s->probe_observed,valid=s->probe_valid;
    int64_t last_probe=s->probe_last_valid_us,probe_us=s->probe_us;
    cw_init(s);
    s->generation=generation;s->rs_ready=rs;s->brewer=brewer;s->dose_cg=clamp_dose(dose);
    s->probe_observed=observed;s->probe_valid=valid;s->probe_last_valid_us=last_probe;s->probe_us=probe_us;
    if(connected) {
        s->scale_ready=true;s->scale_epoch=epoch;s->live_valid=live;s->live_cg[0]=ch0;s->live_cg[1]=ch1;s->live_us=live_us;
        s->stage=CW_BREWER;
    }
}
void cw_set_dose(cw_flow_t *s,int32_t dose_cg) {if(s)s->dose_cg=clamp_dose(dose_cg);}
bool cw_adjust_dose(cw_flow_t *s,int delta_steps) {
    if(!s||s->stage!=CW_READY||s->interrupted||!delta_steps)return false;
    int64_t candidate=(int64_t)s->dose_cg+(int64_t)delta_steps*CW_DOSE_STEP_CG;
    int32_t next=candidate<CW_DOSE_MIN_CG?CW_DOSE_MIN_CG:candidate>CW_DOSE_MAX_CG?CW_DOSE_MAX_CG:(int32_t)candidate;
    if(next==s->dose_cg)return false;
    s->dose_cg=next;
    return true;
}
void cw_scale_link(cw_flow_t *s,bool connected,unsigned epoch) {
    s->scale_ready=connected;s->live_valid=false;s->live_us=0;
    if(connected) {
        s->scale_epoch=epoch;
        if(s->stage==CW_HOME&&!s->interrupted)change(s,CW_BREWER);
        return;
    }
    if(s->stage==CW_READY&&!s->interrupted) {change(s,CW_BREWER);return;}
    if(s->stage==CW_BREW&&!s->interrupted) {
        s->interrupted=true;
        snprintf(s->error,sizeof s->error,"Scale disconnected");
    }
}
void cw_rs_link(cw_flow_t *s,bool connected) {s->rs_ready=connected;}
void cw_choose(cw_flow_t *s,unsigned brewer) {
    if(s->stage!=CW_BREWER||!s->scale_ready||s->interrupted)return;
    s->brewer=brewer%4;
    cw_duo_reset(&s->duo);cw_duo_rearm(&s->duo);
    // Preserve a stationary reading received before brewer confirmation.
    if(s->live_valid&&s->live_us)cw_duo_weights(&s->duo,s->live_us,s->live_cg[0],s->live_cg[1]);
    change(s,CW_READY);
}
static void dual_result(cw_flow_t *s,int64_t us) {
    const cw_duo_t *d=&s->duo;
    int32_t water=cw_mass_cg(d->end_water),beverage=cw_mass_cg(d->end_out);
    s->result=(cw_result_t){.elapsed_ms=d->end_us>s->onset_us?(uint32_t)((d->end_us-s->onset_us)/1000):0,
        .dose_cg=s->brew_dose_cg,.water_cg=water,.dose_valid=s->brew_dose_valid&&s->brew_dose_cg>0,.water_valid=water>0};
    s->result_valid=true;
    if(!s->result.water_valid||!s->result.dose_valid||beverage<=0) {
        s->interrupted=true;snprintf(s->error,sizeof s->error,"Invalid brew result");return;
    }
    s->ratio=(float)water/s->brew_dose_cg;s->beverage_cg=beverage;s->beverage_valid=true;
    change(s,CW_TDS);s->wait_tds_us=us;
}
static void dual_step(cw_flow_t *s,int64_t us,cw_duo_start_t start) {
    if(s->stage==CW_READY) {
        if(start==CW_DUO_NO_ZERO) {s->interrupted=true;snprintf(s->error,sizeof s->error,"No stable weight before pour");return;}
        if(start!=CW_DUO_START)return;
        s->onset_us=s->duo.onset_us;s->brew_dose_cg=s->dose_cg;s->brew_dose_valid=true;
        s->result_valid=false;s->beverage_valid=false;change(s,CW_BREW);return;
    }
    if(s->stage!=CW_BREW&&s->stage!=CW_TDS)return;
    cw_duo_event_t e=cw_duo_step(&s->duo,us);
    if(s->stage==CW_BREW&&e==CW_DUO_LIFTED) {dual_result(s,us);return;}
    if(s->stage!=CW_TDS)return;
    if(e==CW_DUO_RESUMED) {s->result_valid=false;s->beverage_valid=false;change(s,CW_BREW);return;}
    // Late drips until TDS arrives, unless the server was lifted.
    int32_t beverage=cw_mass_cg(s->duo.end_out);
    if(beverage>s->beverage_cg)s->beverage_cg=beverage;
}
static bool no_recent_probe(const cw_flow_t *s,int64_t us) {
    return !s->probe_last_valid_us||us-s->probe_last_valid_us>=2000000;
}
int32_t cw_brew_water(const cw_flow_t *s) {return cw_mass_cg(s->duo.water_cg);}
void cw_scale_weights(cw_flow_t *s,unsigned epoch,int32_t ch0_cg,int32_t ch1_cg,int64_t us) {
    if(!s->scale_ready||epoch!=s->scale_epoch)return;
    s->live_cg[0]=cw_mass_cg(ch0_cg);s->live_cg[1]=cw_mass_cg(ch1_cg);s->live_valid=true;s->live_us=us;
    if(s->interrupted)return;
    cw_duo_start_t start=CW_DUO_WAIT;
    if(s->stage==CW_READY)start=cw_duo_ready_weights(&s->duo,us,s->live_cg[0],s->live_cg[1],no_recent_probe(s,us));
    else if(s->stage==CW_BREW||s->stage==CW_TDS)cw_duo_weights(&s->duo,us,s->live_cg[0],s->live_cg[1]);
    else return;
    dual_step(s,us,start);
}
void cw_probe_message(cw_flow_t *s,bool valid,float celsius,int64_t us) {
    s->probe_observed=true;s->probe_valid=valid&&isfinite(celsius);s->probe_us=us;
    if(s->probe_valid)s->probe_last_valid_us=us;
    if(s->interrupted||!s->scale_ready)return;
    if(s->stage==CW_READY||s->stage==CW_BREW||s->stage==CW_TDS) {
        cw_duo_probe(&s->duo,us,valid,celsius);
        dual_step(s,us,s->stage==CW_READY?cw_duo_check(&s->duo,us):CW_DUO_WAIT);
    }
}
void cw_rs_message(cw_flow_t *s,const rs_event_t *e,int64_t us) {
    if(s->stage!=CW_TDS||!s->rs_ready||us<=s->wait_tds_us||!s->beverage_valid||!s->result_valid||s->interrupted)return;
    if(e->kind==RS_MEASUREMENT_ERROR) {snprintf(s->error,sizeof s->error,"Measurement error %u",e->error_code);return;}
    if(e->kind!=RS_MEASUREMENT||!isfinite(e->tds_percent)||e->tds_percent<0||e->tds_percent>=100)return;
    if(!s->result.dose_valid||s->result.dose_cg<=0)return;
    s->tds=e->tds_percent;s->temperature=e->temperature_c;s->refraction=e->refraction;
    s->extraction=cw_brewer_immersion(s->brewer)
        ?s->tds/(100-s->tds)*s->result.water_cg/s->result.dose_cg*100
        :s->tds*s->beverage_cg/s->result.dose_cg;
    s->retention=(float)(s->result.water_cg-s->beverage_cg)/s->result.dose_cg;
    s->tds_valid=true;change(s,CW_REPORT);
}
void cw_back(cw_flow_t *s) {
    if(s->stage==CW_REPORT||s->stage==CW_BREWER||s->interrupted) {cw_home(s);return;}
    if(s->stage==CW_READY) {change(s,CW_BREWER);return;}
    if(s->stage==CW_BREW) {s->result_valid=false;cw_duo_rearm(&s->duo);change(s,CW_READY);return;}
    if(s->stage==CW_TDS) {
        if(!s->scale_ready) {cw_home(s);return;}
        s->duo.phase=CW_DUO_BREWING;s->result_valid=false;s->beverage_valid=false;change(s,CW_BREW);
    }
}
