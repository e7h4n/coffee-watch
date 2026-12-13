// SPDX-License-Identifier: MIT
#include "sdkconfig.h"
#include "demo.h"
#include "timemore_bm2.h"
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "mbedtls/aes.h"

typedef struct {
    bool connected,ready,closing;
    uint16_t conn,start,end,notify,notify_cccd,notify_end,last_val;
    uint8_t cccd_val[2];
    unsigned epoch,rx_logged,bad_logged;
    rs_stream_t stream;
} peer_t;
// 0: Timemore Black Mirror 2 dual-sensor scale (matched by advertised name), 1: DiFluid RS.
enum {SCALE,RS,PEERS};
static peer_t peers[PEERS];
// The verified DiFluid RS peer address; the Black Mirror 2 is matched by name.
static const ble_addr_t rs_address={.type=0,.val={0x0a,0x6c,0xc4,0xee,0xf6,0x48}};
static ble_addr_t scale_address;
static uint8_t own_type;
static unsigned epochs,wanted;
static int pending=-1;
static bool synced,scanning,requested_scale_restart,discard_rs_connect;
// Periodic BLE scan: 1.5 s active burst every 10 s (8.5 s radio-quiet gap).
static const int32_t SCAN_BURST_MS=1500;
static const uint32_t SCAN_IDLE_MS=8500;
static struct ble_npl_callout scan_timer;
static int gap(struct ble_gap_event*,void*);
static void fail(const char *what,int rc) {
    ESP_LOGE("ble","%s rc=%d",what,rc);
    demo_event_t e={.kind=DE_ERROR,.us=esp_timer_get_time()};snprintf(e.data.error,sizeof e.data.error,"%s (%d)",what,rc);demo_post(&e);
}
static peer_t *peer(uint16_t conn) {for(unsigned i=0;i<PEERS;i++)if(peers[i].connected&&peers[i].conn==conn)return &peers[i];return NULL;}
static unsigned kind(const peer_t *p) {return (unsigned)(p-peers);}
static void link(peer_t *p,bool up) {
    static const demo_event_kind_t kinds[PEERS][2]={{DE_SCALE_DOWN,DE_SCALE_UP},{DE_RS_DOWN,DE_RS_UP}};
    static const char *names[PEERS]={"Black Mirror 2","RS"};
    demo_event_t e={.kind=kinds[kind(p)][up],.epoch=p->epoch,.us=esp_timer_get_time()};demo_post(&e);
    ESP_LOGI("ble","%s %s epoch=%u conn=%u",names[kind(p)],up?"ready":"down",p->epoch,p->conn);
}
static void scan_now(void);
static void schedule_scan(void);
static bool decrypt(void *ctx,const uint8_t *cipher,uint8_t *plain,size_t n) {
    static const uint8_t key[16]={0x7a,0x3f,0xe9,0x1c,0x8b,0x5d,0x2a,0x6e,0x4c,0x91,0xf7,0x38,0xb2,0x64,0xd5,0x0a};
    uint8_t iv[16]={0x9e,0x2b,0x7c,0x45,0x1f,0x8a,0x3d,0x6b,0xe4,0x57,0x92,0x0c,0x8f,0x3a,0x6d,0xb1};
    mbedtls_aes_context aes;mbedtls_aes_init(&aes);int rc=mbedtls_aes_setkey_dec(&aes,key,128);
    if(!rc)rc=mbedtls_aes_crypt_cbc(&aes,MBEDTLS_AES_DECRYPT,n,iv,cipher,plain);
    mbedtls_aes_free(&aes);return rc==0;
}
static void rs_result(void *ctx,const rs_event_t *r) {
    peer_t *p=ctx;
    if(r->kind==RS_MEASUREMENT||r->kind==RS_MEASUREMENT_ERROR) {
        demo_event_t e={.kind=DE_RS,.epoch=p->epoch,.us=esp_timer_get_time()};e.data.rs=*r;demo_post(&e);
        ESP_LOGI("ble","RS event tds=%.8f temp=%.5f N=%.8f error=%u flags=%"PRIu32,(double)r->tds_percent,(double)r->temperature_c,(double)r->refraction,r->error_code,r->error_flags);
    } else ESP_LOGW("ble","RS reject kind=%u error=%u",r->kind,r->error);
}
static void ready_link(peer_t *p) {p->ready=true;link(p,true);}
static int subscribed(uint16_t conn,const struct ble_gatt_error *error,struct ble_gatt_attr *a,void *ctx) {
    peer_t *p=peer(conn);if(!p||p!=ctx||p->closing)return 0;
    if(error->status) {fail("Subscribe response",error->status);return 0;}
    ready_link(p);return 0;
}
static void subscribe(peer_t *p) {
    if(!p->notify_cccd) {fail("Missing notify descriptor",BLE_HS_EINVAL);return;}
    int rc=ble_gattc_write_flat(p->conn,p->notify_cccd,p->cccd_val,sizeof p->cccd_val,subscribed,p);
    if(rc)fail("Subscribe",rc);
}
static int descriptors(uint16_t conn,const struct ble_gatt_error *error,uint16_t value,const struct ble_gatt_dsc *d,void *ctx) {
    peer_t *p=peer(conn);if(!p||p!=ctx||p->closing)return 0;
    if(!error->status&&ble_uuid_cmp(&d->uuid.u,BLE_UUID16_DECLARE(0x2902))==0) {
        if(value==p->notify)p->notify_cccd=d->handle;
    } else if(error->status==BLE_HS_EDONE)subscribe(p);
    else if(error->status)fail("Descriptor discovery",error->status);
    return 0;
}
static int characteristics(uint16_t conn,const struct ble_gatt_error *error,const struct ble_gatt_chr *chr,void *ctx) {
    peer_t *p=peer(conn);if(!p||p!=ctx||p->closing)return 0;
    if(!error->status) {
        if(p->last_val==p->notify&&p->notify)p->notify_end=chr->def_handle-1;
        p->last_val=chr->val_handle;
        static const uint16_t notify_uuid[PEERS]={TIMEMORE_BM2_WEIGHT,0xff01};
        if(ble_uuid_cmp(&chr->uuid.u,BLE_UUID16_DECLARE(notify_uuid[kind(p)]))==0) {
            if(kind(p)==SCALE) {
                bool can_notify=(chr->properties&BLE_GATT_CHR_PROP_NOTIFY)!=0;
                bool can_indicate=(chr->properties&BLE_GATT_CHR_PROP_INDICATE)!=0;
                if(!can_notify&&!can_indicate) {fail("Unsupported GATT properties",BLE_HS_EINVAL);return 0;}
                p->cccd_val[0]=can_notify?1:2;p->cccd_val[1]=0;
            } else {
                if(!(chr->properties&BLE_GATT_CHR_PROP_NOTIFY)||!(chr->properties&BLE_GATT_CHR_PROP_WRITE)) {
                    fail("Unsupported GATT properties",BLE_HS_EINVAL);return 0;
                }
                p->cccd_val[0]=1;p->cccd_val[1]=0;
            }
            p->notify=chr->val_handle;p->notify_end=p->end;
        }
    } else if(error->status==BLE_HS_EDONE) {
        if(!p->notify) {fail("Missing characteristic",BLE_HS_EINVAL);return 0;}
        int rc=ble_gattc_disc_all_dscs(conn,p->notify,p->notify_end,descriptors,p);
        if(rc)fail("Notify descriptor",rc);
    } else fail("Characteristic discovery",error->status);
    return 0;
}
static int services(uint16_t conn,const struct ble_gatt_error *error,const struct ble_gatt_svc *svc,void *ctx) {
    peer_t *p=peer(conn);if(!p||p!=ctx||p->closing)return 0;
    if(!error->status) {p->start=svc->start_handle;p->end=svc->end_handle;}
    else if(error->status==BLE_HS_EDONE) {
        if(!p->start) {fail("Missing device service",BLE_HS_EINVAL);return 0;}
        int rc=ble_gattc_disc_all_chrs(conn,p->start,p->end,characteristics,p);
        if(rc)fail("Characteristic discovery",rc);
    } else fail("Service discovery",error->status);
    return 0;
}
// One scan serves both peers: Timemore Black Mirror 2 by advertised name, DiFluid RS by address.
static int scan_target(const struct ble_gap_disc_desc *d) {
    if((wanted>>RS&1)&&!peers[RS].connected&&!memcmp(&d->addr,&rs_address,sizeof(ble_addr_t)))return RS;
    if((wanted>>SCALE&1)&&!peers[SCALE].connected) {
        struct ble_hs_adv_fields f;
        if(!ble_hs_adv_parse_fields(&f,d->data,d->length_data)&&f.name&&timemore_bm2_name((const char*)f.name,f.name_len)) {
            scale_address=d->addr;return SCALE;
        }
    }
    return -1;
}
static void log_hex(const char *label,const uint8_t *b,size_t n) {
    char hex[65];size_t show=n>32?32:n;
    for(size_t i=0;i<show;i++)sprintf(hex+2*i,"%02X",b[i]);
    hex[show*2]=0;
    ESP_LOGI("ble","%s len=%u hex=%s",label,(unsigned)n,hex);
}
static int gap(struct ble_gap_event *e,void *ctx) {
    switch(e->type) {
    case BLE_GAP_EVENT_DISC: {
        if(pending>=0)break;
        int which=scan_target(&e->disc);if(which<0)break;
        ble_npl_callout_stop(&scan_timer);
        int rc=ble_gap_disc_cancel();scanning=false;if(rc) {fail("End scan",rc);break;}
        pending=which;
        rc=ble_gap_connect(own_type,which==SCALE?&scale_address:&rs_address,10000,NULL,gap,NULL);
        if(rc) {pending=-1;fail("Connect",rc);schedule_scan();}
        break;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:scanning=false;schedule_scan();break;
    case BLE_GAP_EVENT_CONNECT: {
        int which=pending;pending=-1;
        if(discard_rs_connect&&which==RS) {discard_rs_connect=false;if(!e->connect.status)ble_gap_terminate(e->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);schedule_scan();break;}
        if(e->connect.status||which<0) {fail("Connection response",e->connect.status);schedule_scan();break;}
        peer_t *p=&peers[which];memset(p,0,sizeof *p);p->connected=true;p->conn=e->connect.conn_handle;p->epoch=++epochs;
        static const uint16_t service_uuid[PEERS]={TIMEMORE_BM2_SERVICE,0x00fa};
        int rc=ble_gattc_disc_svc_by_uuid(p->conn,BLE_UUID16_DECLARE(service_uuid[which]),services,p);
        if(rc)fail("Service discovery",rc);
        schedule_scan();
        break;
    }
    case BLE_GAP_EVENT_DISCONNECT: {
        peer_t *p=peer(e->disconnect.conn.conn_handle);
        if(p) {
            p->connected=p->ready=false;rs_stream_reset(&p->stream);link(p,false);
            if(p==&peers[SCALE]&&requested_scale_restart)requested_scale_restart=false;
            scan_now();
        }
        break;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        peer_t *p=peer(e->notify_rx.conn_handle);if(!p||p->closing||!p->ready)break;
        if(e->notify_rx.attr_handle!=p->notify)break;
        uint8_t b[512];size_t n=OS_MBUF_PKTLEN(e->notify_rx.om);
        if(n>sizeof b) {fail("Notification too large",BLE_HS_EMSGSIZE);break;}
        os_mbuf_copydata(e->notify_rx.om,0,n,b);
        if(kind(p)==RS)rs_stream_feed(&p->stream,b,n,decrypt,NULL,rs_result,p);
        else {
            demo_event_t event={.kind=DE_SCALE,.epoch=p->epoch,.us=esp_timer_get_time()};
            if(timemore_bm2_decode(b,n,&event.data.scale.ch0_cg,&event.data.scale.ch1_cg)) {
                if(p->rx_logged<3) {p->rx_logged++;log_hex("bm2 rx",b,n);}
                demo_post(&event);
            } else if(p->bad_logged<3) {
                p->bad_logged++;log_hex("bm2 ignored",b,n);
            }
        }
        break;
    }
    default:break;
    }
    return 0;
}
static bool peer_missing(void) {
    for(unsigned i=0;i<PEERS;i++)if((wanted>>i&1)&&!peers[i].connected)return true;
    return false;
}
// Runs a bounded active scan burst (1.5 s) while a wanted peer is missing, then waits
// SCAN_IDLE_MS (8.5 s) before the next burst (~10 s cadence, ~6 % average radio duty).
static void scan_now(void) {
    ble_npl_callout_stop(&scan_timer);
    if(!synced||scanning||pending>=0||!peer_missing())return;
    struct ble_gap_disc_params params={.itvl=160,.window=64,.passive=0,.filter_duplicates=1};
    int rc=ble_gap_disc(own_type,SCAN_BURST_MS,&params,gap,NULL);
    if(rc)fail("Scan",rc);else scanning=true;
}
static void schedule_scan(void) {
    ble_npl_callout_stop(&scan_timer);
    if(!synced||scanning||pending>=0||!peer_missing())return;
    ble_npl_callout_reset(&scan_timer,ble_npl_time_ms_to_ticks32(SCAN_IDLE_MS));
}
static void scan_timeout(struct ble_npl_event *ev) {(void)ev;scan_now();}
static void rescan(void) {if(scanning) {ble_gap_disc_cancel();scanning=false;}scan_now();}
typedef struct {unsigned op;} command_t;
static QueueHandle_t commands;static struct ble_npl_event command_event;
static void execute(struct ble_npl_event *ev) {
    command_t c;
    while(xQueueReceive(commands,&c,0)==pdTRUE) {
        if(c.op==0) {
            if(!synced) {fail("BLE not synced",BLE_HS_ENOTSYNCED);continue;}
            wanted|=1u<<SCALE;
            peer_t *p=&peers[SCALE];
            if(p->ready)link(p,true);
            else if(p->connected) {requested_scale_restart=true;ble_gap_terminate(p->conn,BLE_ERR_REM_USER_CONN_TERM);}
            scan_now();
        } else if(c.op==1) {
            if(!synced) {fail("BLE not synced",BLE_HS_ENOTSYNCED);continue;}
            wanted|=1u<<RS;
            if(peers[RS].ready)link(&peers[RS],true);else if(!peers[RS].connected)rescan();
        } else if(c.op==2) {
            wanted&=~(1u<<RS);
            if(pending==RS) {discard_rs_connect=true;ble_gap_conn_cancel();}
            if(peers[RS].connected) {peers[RS].closing=true;ble_gap_terminate(peers[RS].conn,BLE_ERR_REM_USER_CONN_TERM);}
            if(!peer_missing()) {ble_npl_callout_stop(&scan_timer);if(scanning) {ble_gap_disc_cancel();scanning=false;}}
        }
    }
}
static void submit(command_t c) {configASSERT(xQueueSend(commands,&c,0)==pdTRUE);ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&command_event);}
void transport_find_scale(void) {submit((command_t){.op=0});}
void transport_find_rs(void) {submit((command_t){.op=1});}
void transport_drop_rs(void) {submit((command_t){.op=2});}
static void sync_host(void) {int rc=ble_hs_util_ensure_addr(0);if(!rc)rc=ble_hs_id_infer_auto(0,&own_type);if(rc) {fail("BLE sync",rc);return;}synced=true;wifi_setup_synced(own_type);transport_find_scale();}
static void reset_host(int reason) {
    wifi_setup_reset(reason);
    ble_npl_callout_stop(&scan_timer);
    synced=false;scanning=false;pending=-1;
    for(unsigned i=0;i<PEERS;i++)if(peers[i].connected) {peers[i].connected=peers[i].ready=false;rs_stream_reset(&peers[i].stream);link(&peers[i],false);}
    fail("BLE host reset",reason);
}
static void host(void *arg) {nimble_port_run();nimble_port_freertos_deinit();}
void transport_init(void) {
    commands=xQueueCreate(8,sizeof(command_t));configASSERT(commands);
    ESP_ERROR_CHECK(nimble_port_init());wifi_setup_register();ble_npl_event_init(&command_event,execute,NULL);
    ble_npl_callout_init(&scan_timer,nimble_port_get_dflt_eventq(),scan_timeout,NULL);
    ble_hs_cfg.sync_cb=sync_host;ble_hs_cfg.reset_cb=reset_host;nimble_port_freertos_init(host);
}
