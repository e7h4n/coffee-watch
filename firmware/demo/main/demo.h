#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#include "coffee_flow.h"
#include "wifi_setup.h"
#include "dropbox_setup.h"
typedef enum {DE_SCALE_UP,DE_SCALE_DOWN,DE_RS_UP,DE_RS_DOWN,DE_SCALE,DE_RS,DE_ERROR,DE_WIFI,DE_RECORD} demo_event_kind_t;
typedef struct {int32_t ch0_cg,ch1_cg;} demo_scale_t;
typedef struct {demo_event_kind_t kind;unsigned epoch;int64_t us;union {demo_scale_t scale;rs_event_t rs;char error[64];cw_network_view_t network;cw_record_status_t record;} data;} demo_event_t;
void demo_post(const demo_event_t *event);
void transport_init(void);
void transport_find_scale(void);
void transport_find_rs(void);
void transport_drop_rs(void);
#ifdef __cplusplus
}
#endif
