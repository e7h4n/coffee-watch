// SPDX-License-Identifier: MIT
#include "brew_record.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
int main(void) {
    cw_record_tracker_t t;cw_record_init(&t,"device-session");cw_flow_t f={0};cw_brew_record_t draft,final,again;
    f.stage=CW_BREW;assert(!cw_record_event(&t,CW_READY,&f,100,NULL));
    f.stage=CW_TDS;f.beverage_valid=true;f.result_valid=true;f.result.dose_valid=true;f.result.water_valid=true;
    f.result.dose_cg=1504;f.result.water_cg=22504;f.beverage_cg=19645;f.result.elapsed_ms=180000;f.brewer=CW_SWITCH;
    f.onset_us=1000000;f.duo.open_valid=true;f.duo.open_us=101000000;f.duo.peak_cgps=912;
    assert(cw_record_event(&t,CW_BREW,&f,200,&draft));
    assert(!draft.complete&&draft.revision==1&&draft.beverage_cg==19650&&draft.empty_cg==0&&draft.scales==2);
    assert(draft.drain_valid&&draft.drain_start_ms==100000&&draft.peak_out_cgps==912);
    assert(!cw_record_event(&t,CW_TDS,&f,300,&again));
    char json[1536];assert(cw_record_json(&draft,"2026-11-02T08:00:00Z",json,sizeof json)>0);
    assert(strstr(json,"\"beverage_g\":196.5"));assert(strstr(json,"\"dose_g\":15.0"));assert(strstr(json,"\"tds_percent\":null"));assert(strstr(json,"\"status\":\"awaiting_tds\""));
    assert(strstr(json,"\"schema_version\":4"));assert(strstr(json,"\"scales\":2,\"drain_start_ms\":100000,\"peak_out_flow_gps\":9.1,\"probe_trace\""));assert(strstr(json,"\"extraction_formula\":\"immersion\""));assert(strstr(json,"\"probe_trace\":null}"));
    draft.trace_samples=1800;snprintf(draft.trace_path,sizeof draft.trace_path,"/brew-%s-trace.csv",draft.id);
    assert(cw_record_json(&draft,"2026-11-02T08:00:00Z",json,sizeof json)>0);puts(json);
    f.stage=CW_REPORT;f.tds_valid=true;f.tds=.9f;f.temperature=22.8f;f.refraction=1.333f;f.extraction=11.79f;
    assert(cw_record_event(&t,CW_TDS,&f,400,&final));final.trace_samples=draft.trace_samples;snprintf(final.trace_path,sizeof final.trace_path,"%s",draft.trace_path);
    assert(final.complete&&final.revision==2&&!strcmp(final.id,draft.id)&&final.captured_us==draft.captured_us);
    assert(!cw_record_event(&t,CW_REPORT,&f,500,&again));
    assert(cw_record_json(&final,"2026-11-02T08:00:00Z",json,sizeof json)>0);assert(strstr(json,"\"tds_percent\":0.90"));assert(strstr(json,"\"status\":\"complete\""));puts(json);
    assert(!draft.complete&&draft.revision==1); // Queued snapshots are immutable.
    // Resuming a brew and re-lifting emits a new revision with the same id.
    f.stage=CW_TDS;f.tds_valid=false;f.beverage_cg=20000;
    assert(cw_record_event(&t,CW_BREW,&f,600,&again));assert(again.revision==3&&!strcmp(again.id,draft.id)&&!again.complete);
    // Starting a brand-new brew rotates id and resets revision.
    f.stage=CW_BREW;assert(!cw_record_event(&t,CW_READY,&f,700,NULL));f.stage=CW_TDS;
    assert(cw_record_event(&t,CW_BREW,&f,800,&again));assert(strcmp(again.id,draft.id)&&again.revision==1);
    f.interrupted=true;assert(!cw_record_event(&t,CW_BREW,&f,900,&again));
    final.tds=0;final.extraction=0;assert(cw_record_json(&final,"2026-11-02T08:00:00Z",json,sizeof json)>0);assert(strstr(json,"\"tds_percent\":0.00"));
    final.tds=NAN;assert(cw_record_json(&final,"2026-11-02T08:00:00Z",json,sizeof json)<0);
    assert(cw_record_json(&draft,"not UTC",json,sizeof json)<0);assert(cw_record_json(&draft,"2026-11-02T08:00:00Z",json,8)<0);
    for(unsigned b=CW_V60;b<=CW_HOOP;b++) {
        draft.brewer=b;assert(cw_record_json(&draft,"2026-11-02T08:00:00Z",json,sizeof json)>0);
        assert(strstr(json,b==CW_SWITCH||b==CW_AEROPRESS?"\"extraction_formula\":\"immersion\"":"\"extraction_formula\":\"beverage\""));
    }
    snprintf(draft.trace_path,sizeof draft.trace_path,"no-slash.csv");assert(cw_record_json(&draft,"2026-11-02T08:00:00Z",json,sizeof json)<0);
    snprintf(draft.trace_path,sizeof draft.trace_path,"/brew-%s-trace.csv",draft.id);draft.trace_samples=0;assert(cw_record_json(&draft,"2026-11-02T08:00:00Z",json,sizeof json)<0);
    draft.trace_samples=10;draft.dose_cg=1;assert(cw_record_json(&draft,"2026-11-02T08:00:00Z",json,sizeof json)<0);
    return 0;
}
