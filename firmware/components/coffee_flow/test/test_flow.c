// SPDX-License-Identifier: MIT
#include "coffee_flow.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static int64_t us;
// Timemore Black Mirror 2 packet (both channels together) + 10 Hz probe tick.
static void bm2_tick(cw_flow_t *f,unsigned epoch,int32_t ch0,int32_t ch1,float celsius) {
    us+=100000;
    cw_scale_weights(f,epoch,ch0,ch1,us);
    cw_probe_message(f,!isnan(celsius),celsius,us+1);
}
static void bm2_ticks(cw_flow_t *f,unsigned epoch,int32_t ch0,int32_t ch1,float celsius,unsigned n) {
    for(unsigned i=0;i<n;i++)bm2_tick(f,epoch,ch0,ch1,celsius);
}
static void ready_brewer(cw_flow_t *f,unsigned brewer,int32_t dose_cg) {
    cw_init(f);
    cw_set_dose(f,dose_cg);
    cw_scale_link(f,true,7);
    assert(f->stage==CW_BREWER);
    cw_choose(f,brewer);
    assert(f->stage==CW_READY&&f->brewer==brewer&&f->dose_cg==dose_cg);
}
static void pour_and_finish(cw_flow_t *f,unsigned total_ch,float celsius) {
    for(int i=1;i<=23;i++) {
        int32_t w0=total_ch==0?250000+i*1000:40000;
        int32_t w1=total_ch==1?250000+i*1000:40000;
        bm2_tick(f,7,w0,w1,isnan(celsius)?NAN:(i<3?20.f:celsius));
    }
    assert(f->stage==CW_BREW&&f->duo.total==total_ch&&cw_brew_water(f)==23000);
    // Steep: quiet never ends the brew.
    bm2_ticks(f,7,total_ch==0?273000:40000,total_ch==1?273000:40000,isnan(celsius)?NAN:85.f,60);
    assert(f->stage==CW_BREW);
    // Drain 190 g into the server.
    for(int i=1;i<=95;i++) {
        int32_t cup=40000+i*200;
        bm2_tick(f,7,total_ch==0?273000:cup,total_ch==1?273000:cup,isnan(celsius)?NAN:82.f);
    }
    bm2_ticks(f,7,total_ch==0?273000:59000,total_ch==1?273000:59000,isnan(celsius)?NAN:80.f,30);
    assert(f->stage==CW_BREW);
    // Lift dripper: total drops >=30 g, server stays steady.
    int64_t lift_us=us+100000;
    bm2_tick(f,7,total_ch==0?228000:59000,total_ch==1?228000:59000,isnan(celsius)?NAN:80.f);
    // Even if the scale sends only once, probe ticks confirm the held low plateau.
    for(int i=1;i<=11;i++)cw_probe_message(f,!isnan(celsius),isnan(celsius)?NAN:80.f,lift_us+i*100000);
    us=lift_us+1100000;
    assert(f->stage==CW_TDS&&f->duo.end_us==lift_us);
}
int main(void) {
    int scenarios=0;
    cw_flow_t f;

    // 1. Default dose, +/-0.5 g adjustment in Ready, clamping, and freeze at pour start.
    ready_brewer(&f,CW_SWITCH,CW_DOSE_DEFAULT_CG);
    assert(f.dose_cg==1500);
    assert(cw_adjust_dose(&f,1)&&f.dose_cg==1550);
    assert(cw_adjust_dose(&f,1)&&f.dose_cg==1600);
    assert(cw_adjust_dose(&f,-2)&&f.dose_cg==1500);
    cw_set_dose(&f,CW_DOSE_MIN_CG);
    assert(!cw_adjust_dose(&f,-1)&&f.dose_cg==CW_DOSE_MIN_CG);
    cw_set_dose(&f,CW_DOSE_MAX_CG);
    assert(!cw_adjust_dose(&f,1)&&f.dose_cg==CW_DOSE_MAX_CG);
    cw_set_dose(&f,1500);
    scenarios++;

    // 2. Full Switch brew with probe: direct Brewer -> Ready -> Brew -> TDS -> Report.
    bm2_ticks(&f,7,250000,40000,20.f,40);
    pour_and_finish(&f,0,90.f);
    assert(f.stage==CW_TDS&&f.beverage_valid&&f.beverage_cg==19000&&f.result.water_cg==23000&&f.result.dose_cg==1500);
    assert(f.result.elapsed_ms>11000&&f.duo.open_valid);
    // Dose adjustment is ignored outside Ready and cannot rewrite a running/settled brew.
    assert(!cw_adjust_dose(&f,1)&&f.dose_cg==1500);
    // Settled result stays frozen on Waiting TDS (late drips / server handling ignored).
    bm2_ticks(&f,7,228000,59500,80.f,5);
    assert(f.beverage_cg==19000&&f.stage==CW_TDS);
    // Explicit Back returns to Brew; re-lifting settles with updated water/beverage.
    cw_back(&f);
    assert(f.stage==CW_BREW&&!f.result_valid);
    bm2_ticks(&f,7,276000,59100,80.f,35);
    bm2_ticks(&f,7,231000,59100,80.f,15);
    assert(f.stage==CW_TDS&&f.result.water_cg==26000&&f.beverage_cg==19100);
    // Scale can power off in Waiting TDS without interrupting RS measurement.
    cw_scale_link(&f,false,7);
    assert(f.stage==CW_TDS&&!f.interrupted);
    rs_event_t r={.kind=RS_MEASUREMENT,.tds_percent=1.4f};
    cw_rs_link(&f,true);
    cw_rs_message(&f,&r,f.wait_tds_us-1);assert(f.stage==CW_TDS);
    r.kind=RS_MEASUREMENT_ERROR;cw_rs_message(&f,&r,us+1);assert(f.stage==CW_TDS);
    r.kind=RS_MEASUREMENT;cw_rs_message(&f,&r,us+2);
    assert(f.stage==CW_REPORT&&fabsf(f.retention-(26000-19100)/1500.f)<.001f);
    // Immersion extraction formula for Switch.
    assert(fabsf(f.extraction-1.4f/98.6f*26000/1500*100)<.001f);
    // Home preserves brewer and watch dose.
    cw_home(&f);
    assert(f.stage==CW_HOME&&f.brewer==CW_SWITCH&&f.dose_cg==1500&&!f.tds_valid&&!f.result_valid);
    scenarios++;

    // 3. Reversed channel order (ch1 = total, ch0 = cup) with V60 beverage extraction.
    ready_brewer(&f,CW_V60,1850);
    bm2_ticks(&f,7,40000,250000,20.f,40);
    pour_and_finish(&f,1,90.f);
    assert(f.stage==CW_TDS&&f.beverage_cg==19000&&f.result.water_cg==23000&&f.result.dose_cg==1850);
    cw_rs_link(&f,true);cw_rs_message(&f,&r,us+1);
    assert(f.stage==CW_REPORT&&fabsf(f.extraction-1.4f*19000/1850)<.001f);
    scenarios++;

    // 4. Weight-only start without a bed probe on either channel (0 and 1).
    for(unsigned total_ch=0;total_ch<2;total_ch++) {
        ready_brewer(&f,CW_SWITCH,1600);
        bm2_ticks(&f,7,total_ch==0?250000:40000,total_ch==1?250000:40000,NAN,30);
        // Single bump then settle does not start.
        bm2_ticks(&f,7,total_ch==0?250100:40000,total_ch==1?250100:40000,NAN,6);
        bm2_ticks(&f,7,total_ch==0?250000:40000,total_ch==1?250000:40000,NAN,20);
        assert(f.stage==CW_READY&&!f.interrupted);
        int64_t onset=us+100000;
        for(int i=1;i<=6;i++) {
            int32_t w0=total_ch==0?250000+i*100:40000;
            int32_t w1=total_ch==1?250000+i*100:40000;
            bm2_tick(&f,7,w0,w1,NAN);
        }
        assert(f.stage==CW_BREW&&f.duo.total==total_ch&&f.onset_us==onset&&f.brew_dose_cg==1600);
        assert(cw_brew_water(&f)==600&&f.duo.out_cg==0);
    }
    scenarios++;

    // 5. Stationary reading before brewer selection seeds Ready zero for change-only scale.
    cw_init(&f);cw_set_dose(&f,1550);cw_scale_link(&f,true,7);
    us+=100000;cw_scale_weights(&f,7,250000,40000,us);
    cw_choose(&f,CW_V60);assert(f.stage==CW_READY);
    us+=3000000;
    // Stale epoch is ignored.
    cw_scale_weights(&f,6,250500,40000,us);assert(f.stage==CW_READY);
    int64_t onset=us;
    cw_scale_weights(&f,7,250050,40000,us);assert(f.stage==CW_READY);
    us+=200000;cw_scale_weights(&f,7,250100,40000,us);assert(f.stage==CW_READY);
    us+=200000;cw_scale_weights(&f,7,250150,40000,us);assert(f.stage==CW_READY);
    us+=200000;cw_scale_weights(&f,7,250200,40000,us);
    assert(f.stage==CW_BREW&&f.onset_us==onset&&f.duo.total==0&&cw_brew_water(&f)==200);
    scenarios++;

    // 6. Brief probe dropout still requires heat; after 2 s missing, sustained flow starts brew.
    ready_brewer(&f,CW_V60,1500);
    bm2_ticks(&f,7,250000,40000,30.f,30);
    for(int i=1;i<=6;i++)bm2_tick(&f,7,250000+i*100,40000,i<=3?30.f:NAN);
    assert(f.stage==CW_READY&&!f.interrupted);
    bm2_ticks(&f,7,250000,40000,NAN,25);
    // Two tiny rises (+0.3 g each) must no longer false-start.
    bm2_tick(&f,7,250030,40000,NAN);
    bm2_tick(&f,7,250060,40000,NAN);
    assert(f.stage==CW_READY);
    bm2_ticks(&f,7,250000,40000,NAN,15);
    for(int i=1;i<=6;i++)bm2_tick(&f,7,250000+i*50,40000,NAN);
    assert(f.stage==CW_BREW&&f.duo.total==0&&cw_brew_water(&f)==300);
    scenarios++;

    // 7. Disconnect before pour returns to carousel; mid-brew interrupts.
    ready_brewer(&f,CW_HOOP,1500);
    cw_scale_link(&f,false,7);
    assert(f.stage==CW_BREWER&&!f.interrupted&&!f.scale_ready);
    cw_scale_link(&f,true,8);cw_choose(&f,CW_HOOP);
    bm2_ticks(&f,8,250000,40000,NAN,25);
    for(int i=1;i<=6;i++)bm2_tick(&f,8,250000+i*50,40000,NAN);
    assert(f.stage==CW_BREW);
    cw_scale_link(&f,false,8);
    assert(f.interrupted&&!strcmp(f.error,"Scale disconnected"));
    // Interrupted brew rejects RS measurement; Home clears error.
    cw_rs_link(&f,true);cw_rs_message(&f,&r,us+1);assert(!f.tds_valid);
    cw_home(&f);assert(!f.interrupted&&f.stage==CW_HOME&&f.brewer==CW_HOOP);
    scenarios++;

    // 8. Back navigation: Ready -> Brewer; Brew -> re-arms Ready; TDS -> Brew (or Home if scale off).
    ready_brewer(&f,CW_AEROPRESS,1750);
    cw_back(&f);assert(f.stage==CW_BREWER);
    cw_choose(&f,CW_AEROPRESS);assert(f.stage==CW_READY);
    bm2_ticks(&f,7,250000,40000,20.f,30);
    for(int i=1;i<=5;i++)bm2_tick(&f,7,250000+i*1000,40000,90.f);
    assert(f.stage==CW_BREW);
    cw_back(&f);assert(f.stage==CW_READY&&!f.result_valid);
    bm2_ticks(&f,7,250000,40000,20.f,30);
    pour_and_finish(&f,0,90.f);
    assert(f.stage==CW_TDS);
    cw_back(&f);assert(f.stage==CW_BREW&&!f.result_valid&&!f.beverage_valid);
    // Return to TDS, turn off scale, then Back goes Home.
    bm2_ticks(&f,7,273000,59000,80.f,20);
    bm2_ticks(&f,7,228000,59000,80.f,15);
    assert(f.stage==CW_TDS);
    cw_scale_link(&f,false,7);
    cw_back(&f);assert(f.stage==CW_HOME);
    scenarios++;

    // 9. Mass rounding and immersion brewer classification.
    assert(cw_mass_cg(19641)==19640&&cw_mass_cg(19645)==19650);
    assert(cw_mass_cg(-19645)==-19650&&cw_mass_cg(-4)==0);
    assert(cw_brewer_immersion(CW_SWITCH)&&cw_brewer_immersion(CW_AEROPRESS));
    assert(!cw_brewer_immersion(CW_V60)&&!cw_brewer_immersion(CW_HOOP));
    scenarios++;

    printf("%d Black Mirror 2 flow scenarios passed\n",scenarios);
    return 0;
}
