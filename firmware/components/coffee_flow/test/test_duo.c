// SPDX-License-Identifier: MIT
#include "duo.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// A stacked stand at 10 Hz per scale: the total scale carries everything, the cup
// scale only the server. Water poured stays on the total scale; the beverage moves
// from the dripper to the server, so it shows on both.
typedef struct {
    cw_duo_t d;unsigned total,cup;double base_total,base_cup;
    double water,out;double bump_total,bump_cup;double temp;bool cup_on_change,sparse_aux;int32_t last_cup;unsigned ticks;
    int64_t us;cw_duo_event_t last;int starts;cw_duo_start_t start;
} rig_t;
static void rig_init(rig_t *r,unsigned total) {
    memset(r,0,sizeof *r);cw_duo_reset(&r->d);cw_duo_rearm(&r->d);r->total=total;r->cup=1-total;
    r->base_total=2500;r->base_cup=400;r->temp=22;r->last_cup=INT32_MIN;
}
static int32_t cg(double g) {return (int32_t)lround(g*10)*10;}
// One 100 ms step: total scale, probe, then cup scale 50 ms later.
static void step(rig_t *r) {
    r->us+=100000;
    int32_t t=cg(r->base_total+r->bump_total+r->water),c=cg(r->base_cup+r->bump_cup+r->out);
    r->ticks++;
    if(!r->sparse_aux||r->total!=1||r->ticks%3==0)cw_duo_weight(&r->d,r->total,r->us,t);
    cw_duo_probe(&r->d,r->us+1,r->temp>25,(float)r->temp);
    if(r->d.phase==CW_DUO_ARMED) {cw_duo_start_t s=cw_duo_check(&r->d,r->us+1);if(s!=CW_DUO_WAIT)r->start=s;if(s==CW_DUO_START)r->starts++;}
    else {cw_duo_event_t e=cw_duo_step(&r->d,r->us+1);if(e)r->last=e;}
    if((!r->cup_on_change||c!=r->last_cup)&&(!r->sparse_aux||r->cup!=1||r->ticks%3==0)) {
        r->last_cup=c;cw_duo_weight(&r->d,r->cup,r->us+50000,c);
        if(r->d.phase==CW_DUO_ARMED) {cw_duo_start_t s=cw_duo_check(&r->d,r->us+50001);if(s!=CW_DUO_WAIT)r->start=s;if(s==CW_DUO_START)r->starts++;}
        else {cw_duo_event_t e=cw_duo_step(&r->d,r->us+50001);if(e)r->last=e;}
    }
}
static double sec(const rig_t *r) {return r->us/1e6;}
static int scenarios;
static void settle_ready(rig_t *r) {for(int i=0;i<100;i++)step(r);assert(r->d.phase==CW_DUO_ARMED);}
// Switch: two pours to 230 g, steep with the valve closed, open at 100 s, drain to 196 g.
static void switch_brew(unsigned total,bool cup_on_change,bool sparse_aux) {
    rig_t r;rig_init(&r,total);r.cup_on_change=cup_on_change;r.sparse_aux=sparse_aux;settle_ready(&r);
    int64_t t0=r.us;
    for(;;) {
        double t=(r.us-t0)/1e6;
        r.water=t<18?120*t/18:t<23?120:t<35?120+110*(t-23)/12:230;
        r.temp=t<1.5?22:91-(t-1.5)*0.06;
        r.out=t<100?0:t<190?196*(1-exp(-(t-100)/20)):196*(1-exp(-90.0/20));
        if(t>=230) {r.bump_total=-450;r.cup_on_change=false;} // fresh cup evidence at removal
        step(&r);
        if(r.last==CW_DUO_LIFTED||t>260)break;
        if(t>195&&t<230)assert(r.d.phase==CW_DUO_BREWING); // quiet never ends it
        if(t>3&&!(r.starts==1&&r.d.total==total)) {fprintf(stderr,"t=%.1f starts=%d total=%u want=%u start=%d phase=%d\n",t,r.starts,r.d.total,total,r.start,r.d.phase);assert(0);}
        if(t>40&&t<100) {assert(r.d.phase==CW_DUO_BREWING&&r.d.water_cg==23000&&r.d.out_cg==0);}
    }
    assert(r.last==CW_DUO_LIFTED&&r.d.phase==CW_DUO_ENDED);
    double end=(r.d.end_us-t0)/1e6,stop=(r.us-t0)/1e6;
    assert(fabs((r.d.onset_us-t0)/1e6)<0.4);
    assert(r.d.end_water==23000&&abs(r.d.end_out-cg(196*(1-exp(-90.0/20))))<=10);
    // Confirmation is later, but the result ends at the first observed lift.
    assert(end>=230&&end<230.5&&stop>=end+1&&stop<end+1.5);
    assert(r.d.open_valid&&fabs((r.d.open_us-t0)/1e6-100)<0.5);
    assert(r.d.peak_cgps>800&&r.d.peak_cgps<1000);
    (void)sec;scenarios++;
}
// V60 pulses: bloom 40 g, two more pours to 250 g; the dripper drains through a bed that
// keeps 30 g. Drips never pause long enough between pours to look drained.
static void v60_brew(void) {
    rig_t r;rig_init(&r,0);settle_ready(&r);int64_t t0=r.us;double in=0,liquid=0;
    for(;;) {
        double t=(r.us-t0)/1e6,pour=0;
        if(t<8)pour=5;else if(t>=45&&t<57)pour=110.0/12;else if(t>=80&&t<91)pour=100.0/11;
        in+=pour*0.1;liquid+=pour*0.1;double drip=liquid>30?0.06*(liquid-30):0;liquid-=drip*0.1;
        r.water=in;r.out+=drip*0.1;r.temp=t<1?22:90;
        if(t>=300)r.bump_total=-450;
        step(&r);
        if(r.last==CW_DUO_LIFTED||t>400)break;
    }
    double end=(r.d.end_us-t0)/1e6;
    assert(r.last==CW_DUO_LIFTED&&r.d.end_water==25000&&end>=300&&end<300.3);
    assert(r.d.end_out>=20000&&r.d.end_out<=22000);
    scenarios++;
}
// A bump at the trigger makes the cup scale rise first; the larger gain corrects it.
static void swap_roles(void) {
    rig_t r;rig_init(&r,1);settle_ready(&r);int64_t t0=r.us;
    for(int i=0;i<4;i++) {r.bump_cup=1.0;r.temp=60;step(&r);} // cup bumped as the probe warms
    assert(r.starts==1&&r.d.total==0);
    for(;;) {double t=(r.us-t0)/1e6;r.bump_cup=1.0;r.water=(t-0.4)*8;step(&r);if(t>4)break;}
    assert(r.d.total==1&&abs(r.d.water_cg-cg(r.water))<=20&&abs(r.d.out_cg-100)<=10);
    scenarios++;
}
// Lifting the dripper ends the brew at the level before the lift.
static void lift(void) {
    rig_t r;rig_init(&r,1);settle_ready(&r);int64_t t0=r.us;
    for(;;) {
        double t=(r.us-t0)/1e6;
        r.water=t<20?10*t:200;r.out=t<10?0:t<60?(t-10)*2:100;r.temp=t<1?22:90;
        if(t>=60)r.water=200-450; // dripper, grounds and retained water leave the stand
        step(&r);if(r.last||t>80)break;
    }
    assert(r.last==CW_DUO_LIFTED&&abs(r.d.end_water-20000)<=20&&r.d.end_out==10000);
    scenarios++;
}
// After the end: settled water and beverage stay frozen; explicit resume returns to brewing.
static void after_end(void) {
    rig_t r;rig_init(&r,1);settle_ready(&r);int64_t t0=r.us;
    for(;;) {double t=(r.us-t0)/1e6;r.water=t<10?20*t:200;r.out=t<15?0:t<60?(t-15)*4:180;r.temp=t<1?22:90;if(t>=70)r.bump_total=-450;step(&r);if(r.last==CW_DUO_LIFTED||t>120)break;}
    assert(r.last==CW_DUO_LIFTED&&r.d.end_water==20000&&r.d.end_out==18000);
    // Late drips and lifting the server after end never alter settled result.
    r.out=180.4;for(int i=0;i<10;i++)step(&r);assert(r.d.end_out==18000&&r.d.phase==CW_DUO_ENDED);
    r.bump_cup=-600;r.bump_total=-600;for(int i=0;i<15;i++)step(&r);
    assert(r.d.end_out==18000&&r.d.end_water==20000&&r.d.phase==CW_DUO_ENDED);
    // Explicit Back/resume returns to brewing without immediately re-triggering.
    r.bump_cup=0;r.bump_total=0;r.water=210;r.out=188;
    cw_duo_resume_brew(&r.d);r.last=CW_DUO_NONE;
    assert(r.d.phase==CW_DUO_BREWING);
    for(int i=0;i<20;i++)step(&r);
    assert(r.d.phase==CW_DUO_BREWING);
    r.bump_total=-450;
    for(int i=0;i<20&&r.last!=CW_DUO_LIFTED;i++)step(&r);
    assert(r.last==CW_DUO_LIFTED&&r.d.end_water==21000&&r.d.end_out==18800);
    (void)t0;scenarios++;
}
// The cup scale moving for the whole 5 s before the trigger leaves it without a zero.
static void no_zero(void) {
    rig_t r;rig_init(&r,1);settle_ready(&r);
    for(int i=0;i<120;i++) {r.bump_cup=(i%2)?1.5:-1.5;r.temp=i<60?22:90;r.water=i<60?0:(i-60)*1.0;step(&r);if(r.start)break;}
    assert(r.start==CW_DUO_NO_ZERO&&r.d.phase==CW_DUO_ARMED);
    scenarios++;
}
// A warm hand on the probe without water never starts.
static void no_water(void) {
    rig_t r;rig_init(&r,0);settle_ready(&r);
    for(int i=0;i<50;i++) {r.temp=40;step(&r);}
    assert(r.starts==0&&r.d.phase==CW_DUO_ARMED);
    scenarios++;
}
static void brewed(rig_t *r,unsigned total) {
    rig_init(r,total);r->sparse_aux=true;settle_ready(r);
    for(int i=0;i<350;i++) {r->water=i<100?i*2:200;r->out=i<120?0:i<300?(i-120):180;r->temp=i<10?22:90;step(r);}
    assert(r->d.phase==CW_DUO_BREWING&&r->d.water_cg==20000);
}
static void slow_drips(void) {
    rig_t r;brewed(&r,0);unsigned before=r.d.slow_drip_seq;
    for(int drop=0;drop<5;drop++) {for(int i=0;i<12;i++)step(&r);r.out+=0.1;for(int i=0;i<3;i++)step(&r);}
    assert(r.d.slow_drip_seq==before+5&&r.d.phase==CW_DUO_BREWING);
    before=r.d.slow_drip_seq;
    for(int i=0;i<30;i++) {r.out+=0.1;step(&r);} // fast flow: no hints
    assert(r.d.slow_drip_seq==before);
    for(int i=0;i<100;i++)step(&r); // silence never beeps or ends
    assert(r.d.slow_drip_seq==before&&r.d.phase==CW_DUO_BREWING);
    for(int i=0;i<100;i++) {r.water+=0.5;if(i%15==0)r.out+=0.1;step(&r);}
    assert(r.d.slow_drip_seq==before); // adding water suppresses slow-drip hints
    scenarios++;
}
static void server_lift_brief_and_early(void) {
    // 1. Brief server nudge (< 1.2 s) during brew must NOT end it.
    rig_t r;brewed(&r,1);
    r.bump_total=-600;r.bump_cup=-600;for(int i=0;i<8;i++)step(&r); // 0.8 s off scale
    assert(r.d.phase==CW_DUO_BREWING&&r.d.total==1);
    // Server returns cup-first; stale low total must not end the brew.
    cw_duo_weight(&r.d,0,r.us+100000,cg(r.base_cup+r.out));
    assert(cw_duo_step(&r.d,r.us+100000)==CW_DUO_NONE&&r.d.phase==CW_DUO_BREWING);
    r.bump_total=r.bump_cup=0;for(int i=0;i<30;i++)step(&r);
    assert(r.d.phase==CW_DUO_BREWING);
    // 2. Lifting server before 15 g beverage (e.g. Switch valve still closed) must NOT end brew.
    rig_t s;rig_init(&s,1);settle_ready(&s);
    for(int i=0;i<120;i++) {s.water=i<80?i*2.5:200;s.out=0;s.temp=i<5?22:90;step(&s);}
    assert(s.d.phase==CW_DUO_BREWING&&s.d.water_cg==20000&&s.d.out_cg==0);
    s.bump_total=-400;s.bump_cup=-400;for(int i=0;i<25;i++)step(&s);
    assert(s.d.phase==CW_DUO_BREWING);
    scenarios++;
}
static void server_lift_switch_press_and_grab(void) {
    // Switch brew: water settled at 200 g, cup settled at 180 g.
    // User presses Switch lever (+90 g impulse on total + slight cup vibration),
    // then grabs server (+2.0 g hand press held 0.2 s) and pulls it off scale.
    rig_t r;brewed(&r,1);r.sparse_aux=false;
    for(int i=0;i<20;i++)step(&r); // 2 s steady at water=200, out=180
    // Press Switch lever down for 0.5 s (+90 g on total, +/-1.2 g vibration on cup).
    int64_t switch_us=r.us+100000;
    r.bump_total=90;r.bump_cup=1.2;step(&r);
    r.bump_total=90;r.bump_cup=-0.5;step(&r);
    r.bump_total=90;r.bump_cup=0;for(int i=0;i<3;i++)step(&r);
    // Release Switch lever (total back to 200 g, not yet 1 s settled!).
    r.bump_total=0;r.bump_cup=0;for(int i=0;i<2;i++)step(&r);
    // Grab server (+2.0 g hand press held 0.2 s), then lift server off (-580 g on both).
    int64_t grab_us=r.us+100000;
    r.bump_total=2.0;r.bump_cup=2.0;step(&r);
    r.bump_total=2.0;r.bump_cup=2.0;step(&r);
    r.bump_total=-580;r.bump_cup=-580;
    for(int i=0;i<20&&r.last!=CW_DUO_LIFTED;i++) {
        // Simulate stray drips onto the empty scale pan while server is away.
        r.bump_cup=-580+(i%3)*0.1;
        step(&r);
    }
    assert(r.last==CW_DUO_LIFTED&&r.d.phase==CW_DUO_ENDED);
    assert(r.d.end_water==20000); // Switch press +90 g never polluted water!
    assert(r.d.end_out==18000);   // Hand grab +2.0 g and vibration stripped cleanly!
    // End timestamp backdates to the start of the Switch-close / server-lift disturbance.
    assert(r.d.end_us>=switch_us&&r.d.end_us<=grab_us+200000);
    scenarios++;
}
static void server_lift_mid_drawdown_cut(void) {
    // V60 cutting the drawdown tail: cup is still dripping smoothly at 0.5 g/s right up
    // until the server is pulled cleanly off the scale (no grab spike -> 0 lookback loss).
    rig_t r;brewed(&r,1);r.sparse_aux=false;
    for(int i=0;i<20;i++) {r.out+=0.05;step(&r);} // smooth 0.5 g/s -> 181.0 g
    int32_t expected_out=cg(r.out);
    int64_t lift_us=r.us+100000;
    r.bump_total=-580;r.bump_cup=-580;
    for(int i=0;i<20&&r.last!=CW_DUO_LIFTED;i++)step(&r);
    assert(r.last==CW_DUO_LIFTED&&r.d.phase==CW_DUO_ENDED);
    assert(r.d.end_water==20000);
    assert(abs(r.d.end_out-expected_out)<=10);
    assert(r.d.end_us>=lift_us&&r.d.end_us<=lift_us+100000);
    scenarios++;
}
static void held_lift(void) {
    rig_t r;brewed(&r,1);int64_t lift_us=r.us+100000;
    cw_duo_weight(&r.d,1,lift_us,cg(r.base_total+r.water-450));
    assert(cw_duo_step(&r.d,lift_us)==CW_DUO_NONE);
    cw_duo_weight(&r.d,0,lift_us+100000,cg(r.base_cup+r.out));
    // Total channel sends the new low value just once, then is silent.
    assert(cw_duo_step(&r.d,lift_us+1000001)==CW_DUO_LIFTED);
    assert(r.d.end_us==lift_us&&r.d.end_water==20000);
    scenarios++;
}
static void stale_cup_lift(void) {
    rig_t r;brewed(&r,1);int64_t u=r.us+100000;
    cw_duo_weight(&r.d,1,u,cg(r.base_total+r.water-600));cw_duo_step(&r.d,u);
    assert(cw_duo_step(&r.d,u+1000001)==CW_DUO_NONE&&r.d.phase==CW_DUO_BREWING);
    cw_duo_weight(&r.d,0,u+1100000,cg(r.base_cup+r.out-600));
    assert(cw_duo_step(&r.d,u+1100000)==CW_DUO_NONE); // late server-removal packet
    scenarios++;
}
static void lift_threshold_jitter(void) {
    rig_t r;brewed(&r,1);int64_t u=r.us+100000;
    cw_duo_weight(&r.d,1,u,cg(r.base_total+169.9));cw_duo_step(&r.d,u);
    cw_duo_weight(&r.d,1,u+300000,cg(r.base_total+170.1));cw_duo_step(&r.d,u+300000);
    cw_duo_weight(&r.d,0,u+500000,cg(r.base_cup+r.out));
    assert(cw_duo_step(&r.d,u+1000001)==CW_DUO_NONE);
    assert(r.d.phase==CW_DUO_BREWING&&r.d.end_us==0);
    scenarios++;
}
static void synchronized_bm2_packets(void) {
    // Both channels arrive in one 5 Hz (200 ms >= CW_DUO_HOLD_US) packet at the same timestamp.
    cw_duo_t d;cw_duo_reset(&d);cw_duo_rearm(&d);
    int64_t t=1000000;
    for(int i=0;i<15;i++,t+=200000)assert(cw_duo_ready_weights(&d,t,250000,40000,true)==CW_DUO_WAIT);
    // Single 0.5 g bump then back to steady must not start.
    assert(cw_duo_ready_weights(&d,t,250050,40000,true)==CW_DUO_WAIT);t+=200000;
    assert(cw_duo_ready_weights(&d,t,250000,40000,true)==CW_DUO_WAIT);t+=200000;
    for(int i=0;i<8;i++,t+=200000)assert(cw_duo_ready_weights(&d,t,250000,40000,true)==CW_DUO_WAIT);
    // Two small rises (+0.4 g, +0.6 g) followed by a stall must not start.
    assert(cw_duo_ready_weights(&d,t,250040,40000,true)==CW_DUO_WAIT);t+=200000;
    assert(cw_duo_ready_weights(&d,t,250100,40000,true)==CW_DUO_WAIT);t+=200000;
    for(int i=0;i<8;i++,t+=200000)assert(cw_duo_ready_weights(&d,t,250100,40000,true)==CW_DUO_WAIT);
    // Sustained 5 Hz pour (3 g/s: +0.6 g per 200 ms for 4 frames / 0.6 s, +2.4 g) starts and backdates onset.
    int64_t onset=t;
    assert(cw_duo_ready_weights(&d,t,250160,40000,true)==CW_DUO_WAIT);t+=200000;
    assert(cw_duo_ready_weights(&d,t,250220,40000,true)==CW_DUO_WAIT);t+=200000;
    assert(cw_duo_ready_weights(&d,t,250280,40000,true)==CW_DUO_WAIT);t+=200000;
    assert(cw_duo_ready_weights(&d,t,250340,40000,true)==CW_DUO_START);
    assert(d.phase==CW_DUO_BREWING&&d.total==0&&d.onset_us==onset&&d.water_cg==240&&d.out_cg==0);
    t+=200000;
    // Pour to 220 g, drain to 190 g, then lift dripper (only channel 0 drops).
    for(int i=1;i<=11;i++,t+=200000) {cw_duo_weights(&d,t,250100+i*2000,40000);assert(cw_duo_step(&d,t)==CW_DUO_NONE);}
    for(int i=1;i<=19;i++,t+=200000) {cw_duo_weights(&d,t,272100,40000+i*1000);assert(cw_duo_step(&d,t)==CW_DUO_NONE);}
    for(int i=0;i<10;i++,t+=200000) {cw_duo_weights(&d,t,272100,59000);assert(cw_duo_step(&d,t)==CW_DUO_NONE);}
    // Slow drip: 0.1 g rise after >=1 s while water is quiet produces one hint.
    unsigned before=d.slow_drip_seq;
    cw_duo_weights(&d,t,272100,59010);assert(cw_duo_step(&d,t)==CW_DUO_NONE);
    assert(d.slow_drip_seq==before+1);t+=200000;
    int64_t lift_us=t;cw_duo_event_t ev=CW_DUO_NONE;
    for(int i=0;i<8&&ev==CW_DUO_NONE;i++,t+=200000) {cw_duo_weights(&d,t,230100,59010);ev=cw_duo_step(&d,t);}
    assert(ev==CW_DUO_LIFTED&&d.end_us==lift_us&&d.end_water==22000&&d.end_out==19010);
    scenarios++;
}
static void probeless_flow_bandpass(void) {
    cw_duo_t d;cw_duo_reset(&d);cw_duo_rearm(&d);
    int64_t t=1000000;
    // 10 Hz steady plateau.
    for(int i=0;i<20;i++,t+=100000)assert(cw_duo_ready_weights(&d,t,250000,40000,true)==CW_DUO_WAIT);
    // Placing a dripper/object: >40 g/s impact (+50 g/s = +5 g per 100 ms) must never start.
    for(int i=1;i<=6;i++,t+=100000)assert(cw_duo_ready_weights(&d,t,250000+i*500,40000,true)==CW_DUO_WAIT);
    assert(d.phase==CW_DUO_ARMED);
    // Re-settle at new plateau 253000 (2530 g).
    for(int i=0;i<15;i++,t+=100000)assert(cw_duo_ready_weights(&d,t,253000,40000,true)==CW_DUO_WAIT);
    // Placing a filter paper (+1.2 g over 200 ms then flat) must not start.
    assert(cw_duo_ready_weights(&d,t,253070,40000,true)==CW_DUO_WAIT);t+=100000;
    assert(cw_duo_ready_weights(&d,t,253120,40000,true)==CW_DUO_WAIT);t+=100000;
    for(int i=0;i<15;i++,t+=100000)assert(cw_duo_ready_weights(&d,t,253120,40000,true)==CW_DUO_WAIT);
    assert(d.phase==CW_DUO_ARMED);
    // Drift below 0.3 g/s (+0.1 g every 500 ms = 0.2 g/s) must not start.
    int32_t drift=253120;
    for(int i=0;i<40;i++,t+=100000) {
        if(i>0&&i%5==0)drift+=10;
        assert(cw_duo_ready_weights(&d,t,drift,40000,true)==CW_DUO_WAIT);
    }
    assert(d.phase==CW_DUO_ARMED);
    // Re-settle and test slow quantized pour (~0.5 g/s: +0.1 g every 200 ms with flat 100 ms ticks).
    for(int i=0;i<15;i++,t+=100000)assert(cw_duo_ready_weights(&d,t,drift,40000,true)==CW_DUO_WAIT);
    int32_t base=drift;
    int64_t expected_onset=0;
    cw_duo_start_t res=CW_DUO_WAIT;
    for(int i=1;i<=40&&res==CW_DUO_WAIT;i++,t+=100000) {
        int32_t w=base+(i/2)*10;
        if(!expected_onset&&w-base>=CW_POUR_ONSET_CG)expected_onset=t;
        res=cw_duo_ready_weights(&d,t,w,40000,true);
    }
    assert(res==CW_DUO_START&&d.phase==CW_DUO_BREWING&&d.onset_us==expected_onset&&d.water_cg>=CW_DUO_START_GAIN_CG);
    scenarios++;
}
int main(void) {
    switch_brew(1,false,false);switch_brew(0,false,false);switch_brew(1,true,false);
    switch_brew(1,false,true);switch_brew(0,false,true);
    v60_brew();swap_roles();lift();after_end();no_zero();no_water();
    slow_drips();server_lift_brief_and_early();server_lift_switch_press_and_grab();
    server_lift_mid_drawdown_cut();held_lift();stale_cup_lift();lift_threshold_jitter();
    synchronized_bm2_packets();probeless_flow_bandpass();
    printf("%d duo scenarios passed\n",scenarios);
    return 0;
}
