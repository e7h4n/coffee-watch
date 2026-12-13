// SPDX-License-Identifier: MIT
#include "wifi_setup.h"
#include "wifi_packet.h"
#include "dropbox_setup.h"
#include "demo.h"
#include "launcher_app.h"
#include "sdkconfig.h"
#if CONFIG_CW_LAUNCHER_APP
#include "eh_agent.h"
#endif
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "nvs.h"
#include "mbedtls/platform_util.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "nimble/nimble_port.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

void ble_store_config_init(void);

static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static cw_network_view_t view;
static atomic_bool ble_ready,requested_open;
static uint8_t own_type;
static uint16_t browser=BLE_HS_CONN_HANDLE_NONE,signal_handle;
static struct ble_npl_event control_event,notify_event;
static QueueHandle_t network_queue;
static esp_netif_t *station_interface;
static EventGroupHandle_t net_events;
static SemaphoreHandle_t handshake_mutex,handshake_ack;
enum {NET_CONNECTED_BIT=BIT0,NET_FAILED_BIT=BIT1};
static char status_json[384];
static int status_length;
static char dropbox_json[512];static int dropbox_length;
enum {OP_START=10,OP_DOWN,OP_IP,OP_ACQUIRE,OP_RELEASE,OP_SETUP_OPEN,OP_SETUP_CLOSE};
typedef struct {cw_wifi_packet_t packet;int op,reason;uint32_t ip_address;char ip[16];} network_command_t;
static const ble_uuid128_t service_uuid=BLE_UUID128_INIT(0x47,0xb6,0x99,0x76,0x4e,0x5b,0x21,0xa6,0x55,0x4f,0x9d,0x9a,0x01,0x10,0xa8,0xc9);
#if !CONFIG_CW_LAUNCHER_APP
static const ble_uuid128_t config_uuid=BLE_UUID128_INIT(0x47,0xb6,0x99,0x76,0x4e,0x5b,0x21,0xa6,0x55,0x4f,0x9d,0x9a,0x02,0x10,0xa8,0xc9);
#endif
static const ble_uuid128_t status_uuid=BLE_UUID128_INIT(0x47,0xb6,0x99,0x76,0x4e,0x5b,0x21,0xa6,0x55,0x4f,0x9d,0x9a,0x03,0x10,0xa8,0xc9);
static const ble_uuid128_t signal_uuid=BLE_UUID128_INIT(0x47,0xb6,0x99,0x76,0x4e,0x5b,0x21,0xa6,0x55,0x4f,0x9d,0x9a,0x04,0x10,0xa8,0xc9);
static const ble_uuid128_t dropbox_config_uuid=BLE_UUID128_INIT(0x47,0xb6,0x99,0x76,0x4e,0x5b,0x21,0xa6,0x55,0x4f,0x9d,0x9a,0x05,0x10,0xa8,0xc9);
static const ble_uuid128_t dropbox_status_uuid=BLE_UUID128_INIT(0x47,0xb6,0x99,0x76,0x4e,0x5b,0x21,0xa6,0x55,0x4f,0x9d,0x9a,0x06,0x10,0xa8,0xc9);
static cw_network_view_t snapshot(void) {cw_network_view_t v;portENTER_CRITICAL(&lock);v=view;portEXIT_CRITICAL(&lock);return v;}
static void publish(void) {
    demo_event_t e={.kind=DE_WIFI,.us=esp_timer_get_time()};e.data.network=snapshot();demo_post(&e);
    if(ble_ready)ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&notify_event);
}
void wifi_setup_dropbox_changed(const char *state) {
    portENTER_CRITICAL(&lock);snprintf(view.dropbox_state,sizeof view.dropbox_state,"%s",state);portEXIT_CRITICAL(&lock);publish();
}
static void network_state(cw_net_state_t state,int reason,const char *ssid,const char *ip) {
    portENTER_CRITICAL(&lock);view.state=state;view.reason=reason;
    if(ssid)snprintf(view.ssid,sizeof view.ssid,"%s",ssid);
    snprintf(view.ip,sizeof view.ip,"%s",ip?ip:"");portEXIT_CRITICAL(&lock);publish();
}
#if !CONFIG_CW_LAUNCHER_APP
static void request_state(uint32_t request,cw_net_state_t state,int reason,const char *ssid) {
    portENTER_CRITICAL(&lock);view.request_id=request;view.state=state;view.reason=reason;view.ip[0]=0;
    if(ssid)snprintf(view.ssid,sizeof view.ssid,"%s",ssid);
    portEXIT_CRITICAL(&lock);publish();
}
static bool load_credentials(cw_wifi_packet_t *p) {
    nvs_handle_t h;bool ok=false;
    if(nvs_open("cw_wifi",NVS_READONLY,&h)==ESP_OK) {
        size_t a=sizeof p->ssid,b=sizeof p->password;
        ok=nvs_get_str(h,"ssid",p->ssid,&a)==ESP_OK&&nvs_get_str(h,"pass",p->password,&b)==ESP_OK&&p->ssid[0];nvs_close(h);
    }
    p->op=1;return ok;
}
static bool has_saved_credentials(void) {
    cw_wifi_packet_t tmp={0};bool ok=load_credentials(&tmp);mbedtls_platform_zeroize(&tmp,sizeof tmp);return ok;
}
static esp_err_t save_credentials(const cw_wifi_packet_t *p) {
    nvs_handle_t h;esp_err_t rc=nvs_open("cw_wifi",NVS_READWRITE,&h);if(rc!=ESP_OK)return rc;
    rc=nvs_set_str(h,"ssid",p->ssid);if(rc==ESP_OK)rc=nvs_set_str(h,"pass",p->password);
    if(rc==ESP_OK)rc=nvs_commit(h);
    nvs_close(h);return rc;
}
static esp_err_t erase_credentials(void) {
    nvs_handle_t h;esp_err_t rc=nvs_open("cw_wifi",NVS_READWRITE,&h);if(rc!=ESP_OK)return rc;
    rc=nvs_erase_all(h);if(rc==ESP_OK)rc=nvs_commit(h);
    nvs_close(h);return rc;
}
#else
static bool has_saved_credentials(void) {return eh_wifi_list(NULL,0)>0;}
static void load_launcher_network(cw_wifi_packet_t *p,bool *hidden,const eh_wifi_config_t *src) {
    memset(p,0,sizeof *p);
    snprintf(p->ssid,sizeof p->ssid,"%s",src->ssid);
    snprintf(p->password,sizeof p->password,"%s",src->password);
    p->op=1;*hidden=src->hidden;
}
#endif
static bool connect_once(cw_wifi_packet_t *p,bool hidden) {
    wifi_config_t config={0};
    memcpy(config.sta.ssid,p->ssid,strlen(p->ssid));memcpy(config.sta.password,p->password,strlen(p->password));
    config.sta.scan_method=hidden?WIFI_ALL_CHANNEL_SCAN:WIFI_FAST_SCAN;
    config.sta.threshold.authmode=p->password[0]?WIFI_AUTH_WPA2_PSK:WIFI_AUTH_OPEN;
    config.sta.sae_pwe_h2e=WPA3_SAE_PWE_BOTH;
    config.sta.pmf_cfg.capable=true;config.sta.pmf_cfg.required=false;
    esp_err_t rc=esp_wifi_set_config(WIFI_IF_STA,&config);
    mbedtls_platform_zeroize(&config,sizeof config);
    if(rc==ESP_OK)rc=esp_wifi_connect();
    network_state(rc==ESP_OK?CW_NET_CONNECTING:CW_NET_FAILED,rc,p->ssid,NULL);
    if(rc!=ESP_OK)mbedtls_platform_zeroize(p->password,sizeof p->password);
    return rc==ESP_OK;
}
static void network_task(void *arg) {
    cw_wifi_packet_t active={0},pending={0};
    bool wifi_started=false,sta_ready=false,attempt=false,connected=false,changing=false,forgetting=false,credential_pending=false,disconnect_pending=false,setup_held=false;
    unsigned leases=0;
#if CONFIG_CW_LAUNCHER_APP
    eh_wifi_config_t saved_list[EH_WIFI_MAX];memset(saved_list,0,sizeof saved_list);
    int saved_count=0,saved_idx=0;
#endif
    network_command_t c;
    for(;;) {
        if(xQueueReceive(network_queue,&c,portMAX_DELAY)!=pdTRUE)continue;
        if(c.op==OP_ACQUIRE) {
            leases++;
            if(connected) {
                xEventGroupSetBits(net_events,NET_CONNECTED_BIT);
            } else {
                xEventGroupClearBits(net_events,NET_CONNECTED_BIT|NET_FAILED_BIT);
                if(!wifi_started) {
                    if(!has_saved_credentials()) {
                        portENTER_CRITICAL(&lock);view.saved=false;portEXIT_CRITICAL(&lock);
                        network_state(CW_NET_UNCONFIGURED,0,"",NULL);
                        xEventGroupSetBits(net_events,NET_FAILED_BIT);
                    } else {
                        esp_err_t rc=esp_wifi_start();
                        if(rc==ESP_OK) {wifi_started=true;sta_ready=false;}
                        else {
                            ESP_LOGW("wifi-setup","esp_wifi_start: %s",esp_err_to_name(rc));
                            network_state(CW_NET_FAILED,rc,NULL,NULL);
                            xEventGroupSetBits(net_events,NET_FAILED_BIT);
                        }
                    }
                } else if(sta_ready&&!attempt&&!changing&&!disconnect_pending) {
#if !CONFIG_CW_LAUNCHER_APP
                    if(load_credentials(&active)) {
                        portENTER_CRITICAL(&lock);view.saved=true;portEXIT_CRITICAL(&lock);
                        attempt=connect_once(&active,false);credential_pending=false;
                        if(!attempt)xEventGroupSetBits(net_events,NET_FAILED_BIT);
                    } else {
                        portENTER_CRITICAL(&lock);view.saved=false;portEXIT_CRITICAL(&lock);
                        network_state(CW_NET_UNCONFIGURED,0,"",NULL);
                        xEventGroupSetBits(net_events,NET_FAILED_BIT);
                    }
#else
                    mbedtls_platform_zeroize(saved_list,sizeof saved_list);
                    saved_count=eh_wifi_list(saved_list,EH_WIFI_MAX);saved_idx=0;
                    portENTER_CRITICAL(&lock);view.saved=saved_count>0;portEXIT_CRITICAL(&lock);
                    if(saved_count>0) {
                        bool hidden=false;load_launcher_network(&active,&hidden,&saved_list[0]);
                        attempt=connect_once(&active,hidden);
                        if(!attempt) {mbedtls_platform_zeroize(saved_list,sizeof saved_list);saved_count=0;xEventGroupSetBits(net_events,NET_FAILED_BIT);}
                    } else {
                        network_state(CW_NET_UNCONFIGURED,0,"",NULL);
                        xEventGroupSetBits(net_events,NET_FAILED_BIT);
                    }
#endif
                }
            }
            xSemaphoreGive(handshake_ack);
        } else if(c.op==OP_RELEASE||c.op==OP_SETUP_CLOSE) {
            bool dec=c.op==OP_RELEASE||(c.op==OP_SETUP_CLOSE&&setup_held);
            if(c.op==OP_SETUP_CLOSE)setup_held=false;
            if(dec&&leases>0)leases--;
            if(leases==0&&wifi_started) {
                wifi_started=false;sta_ready=false;attempt=false;connected=false;changing=false;forgetting=false;credential_pending=false;disconnect_pending=false;
                xEventGroupClearBits(net_events,NET_CONNECTED_BIT|NET_FAILED_BIT);
                (void)esp_wifi_disconnect();
                esp_err_t rc=esp_wifi_stop();
                if(rc!=ESP_OK&&rc!=ESP_ERR_WIFI_NOT_STARTED)ESP_LOGW("wifi-setup","esp_wifi_stop: %s",esp_err_to_name(rc));
                mbedtls_platform_zeroize(&active,sizeof active);mbedtls_platform_zeroize(&pending,sizeof pending);
#if CONFIG_CW_LAUNCHER_APP
                mbedtls_platform_zeroize(saved_list,sizeof saved_list);saved_count=0;saved_idx=0;
#endif
                bool saved=has_saved_credentials();
                portENTER_CRITICAL(&lock);view.saved=saved;portEXIT_CRITICAL(&lock);
                network_state(saved?CW_NET_DISCONNECTED:CW_NET_UNCONFIGURED,0,NULL,NULL);
            }
        } else if(c.op==OP_SETUP_OPEN) {
            if(!setup_held) {
                setup_held=true;leases++;
                if(!wifi_started) {
                    xEventGroupClearBits(net_events,NET_CONNECTED_BIT|NET_FAILED_BIT);
                    esp_err_t rc=esp_wifi_start();
                    if(rc==ESP_OK) {wifi_started=true;sta_ready=false;}
                    else {
                        ESP_LOGW("wifi-setup","esp_wifi_start (setup): %s",esp_err_to_name(rc));
                        network_state(CW_NET_FAILED,rc,NULL,NULL);
                        xEventGroupSetBits(net_events,NET_FAILED_BIT);
                    }
                }
            }
        } else if(c.op==OP_START) {
            if(!wifi_started||leases==0) {mbedtls_platform_zeroize(&c,sizeof c);continue;}
            sta_ready=true;
            if(attempt||connected||disconnect_pending) {mbedtls_platform_zeroize(&c,sizeof c);continue;}
#if !CONFIG_CW_LAUNCHER_APP
            if(changing) {
                active=pending;mbedtls_platform_zeroize(&pending,sizeof pending);changing=false;
                attempt=connect_once(&active,false);credential_pending=attempt;
                if(!attempt)xEventGroupSetBits(net_events,NET_FAILED_BIT);
            } else if(load_credentials(&active)) {
                portENTER_CRITICAL(&lock);view.saved=true;portEXIT_CRITICAL(&lock);
                attempt=connect_once(&active,false);credential_pending=false;
                if(!attempt)xEventGroupSetBits(net_events,NET_FAILED_BIT);
            } else {
                portENTER_CRITICAL(&lock);view.saved=false;portEXIT_CRITICAL(&lock);
                network_state(CW_NET_UNCONFIGURED,0,"",NULL);
                xEventGroupSetBits(net_events,NET_FAILED_BIT);
            }
#else
            mbedtls_platform_zeroize(saved_list,sizeof saved_list);
            saved_count=eh_wifi_list(saved_list,EH_WIFI_MAX);saved_idx=0;
            portENTER_CRITICAL(&lock);view.saved=saved_count>0;portEXIT_CRITICAL(&lock);
            if(saved_count>0) {
                bool hidden=false;load_launcher_network(&active,&hidden,&saved_list[0]);
                attempt=connect_once(&active,hidden);
                if(!attempt) {mbedtls_platform_zeroize(saved_list,sizeof saved_list);saved_count=0;xEventGroupSetBits(net_events,NET_FAILED_BIT);}
            } else {
                network_state(CW_NET_UNCONFIGURED,0,"",NULL);
                xEventGroupSetBits(net_events,NET_FAILED_BIT);
            }
#endif
#if !CONFIG_CW_LAUNCHER_APP
        } else if(c.op==1) {
            if(!wifi_started) {
                esp_err_t rc=esp_wifi_start();
                if(rc==ESP_OK) {wifi_started=true;sta_ready=false;}
                else {request_state(c.packet.request_id,CW_NET_FAILED,rc,c.packet.ssid);mbedtls_platform_zeroize(&c,sizeof c);continue;}
            }
            pending=c.packet;changing=true;forgetting=false;connected=false;
            xEventGroupClearBits(net_events,NET_CONNECTED_BIT|NET_FAILED_BIT);
            request_state(c.packet.request_id,CW_NET_CONNECTING,0,pending.ssid);
            if(sta_ready&&attempt&&!disconnect_pending) {
                esp_err_t rc=esp_wifi_disconnect();
                if(rc==ESP_OK)disconnect_pending=true;
                if(rc==ESP_ERR_WIFI_NOT_CONNECT)attempt=false;
                else if(rc!=ESP_OK) {changing=false;network_state(CW_NET_FAILED,rc,pending.ssid,NULL);xEventGroupSetBits(net_events,NET_FAILED_BIT);}
            }
            if(sta_ready&&changing&&!attempt&&!disconnect_pending) {
                active=pending;mbedtls_platform_zeroize(&pending,sizeof pending);changing=false;
                attempt=connect_once(&active,false);credential_pending=attempt;
                if(!attempt)xEventGroupSetBits(net_events,NET_FAILED_BIT);
            }
        } else if(c.op==2) {
            esp_err_t rc=erase_credentials();
            if(rc!=ESP_OK)request_state(c.packet.request_id,CW_NET_FAILED,rc,NULL);
            else {
                forgetting=true;changing=false;connected=false;
                xEventGroupClearBits(net_events,NET_CONNECTED_BIT);xEventGroupSetBits(net_events,NET_FAILED_BIT);
                mbedtls_platform_zeroize(&active,sizeof active);mbedtls_platform_zeroize(&pending,sizeof pending);
                if(attempt&&!disconnect_pending)disconnect_pending=esp_wifi_disconnect()==ESP_OK;
                attempt=false;credential_pending=false;
                portENTER_CRITICAL(&lock);view.saved=false;portEXIT_CRITICAL(&lock);
                request_state(c.packet.request_id,CW_NET_UNCONFIGURED,0,"");
            }
#endif
        } else if(c.op==OP_DOWN) {
            if(!wifi_started||!sta_ready) {mbedtls_platform_zeroize(&c,sizeof c);continue;}
            bool was_connecting=snapshot().state==CW_NET_CONNECTING;
            connected=false;xEventGroupClearBits(net_events,NET_CONNECTED_BIT);
            attempt=false;credential_pending=false;disconnect_pending=false;
#if !CONFIG_CW_LAUNCHER_APP
            if(changing) {
                active=pending;mbedtls_platform_zeroize(&pending,sizeof pending);changing=false;
                attempt=connect_once(&active,false);credential_pending=attempt;
                if(!attempt)xEventGroupSetBits(net_events,NET_FAILED_BIT);
            } else if(forgetting)forgetting=false;
            else {
                mbedtls_platform_zeroize(active.password,sizeof active.password);
                network_state(was_connecting?CW_NET_FAILED:CW_NET_DISCONNECTED,c.reason,NULL,NULL);
                xEventGroupSetBits(net_events,NET_FAILED_BIT);
            }
#else
            if(was_connecting&&saved_idx+1<saved_count) {
                bool hidden=false;load_launcher_network(&active,&hidden,&saved_list[++saved_idx]);
                attempt=connect_once(&active,hidden);
                if(!attempt) {mbedtls_platform_zeroize(saved_list,sizeof saved_list);saved_count=0;xEventGroupSetBits(net_events,NET_FAILED_BIT);}
            } else {
                mbedtls_platform_zeroize(active.password,sizeof active.password);
                mbedtls_platform_zeroize(saved_list,sizeof saved_list);saved_count=0;
                network_state(was_connecting?CW_NET_FAILED:CW_NET_DISCONNECTED,c.reason,NULL,NULL);
                xEventGroupSetBits(net_events,NET_FAILED_BIT);
            }
#endif
        } else if(c.op==OP_IP&&wifi_started&&sta_ready&&!changing&&!forgetting&&attempt) {
            // Reject an old network's queued IP event while changing credentials.
            wifi_ap_record_t ap;esp_netif_ip_info_t current;
            if(esp_wifi_sta_get_ap_info(&ap)!=ESP_OK||strcmp((const char*)ap.ssid,active.ssid)||
               esp_netif_get_ip_info(station_interface,&current)!=ESP_OK||!current.ip.addr||current.ip.addr!=c.ip_address) {
                mbedtls_platform_zeroize(&c,sizeof c);continue;
            }
            // Only DHCP's real IP event confirms connection and commits credentials.
            esp_err_t rc=ESP_OK;
#if !CONFIG_CW_LAUNCHER_APP
            if(credential_pending) {rc=save_credentials(&active);portENTER_CRITICAL(&lock);view.saved=rc==ESP_OK;portEXIT_CRITICAL(&lock);credential_pending=false;}
#else
            mbedtls_platform_zeroize(saved_list,sizeof saved_list);saved_count=0;
#endif
            connected=true;
            network_state(CW_NET_CONNECTED,rc,active.ssid,c.ip);
            xEventGroupClearBits(net_events,NET_FAILED_BIT);
            xEventGroupSetBits(net_events,NET_CONNECTED_BIT);
            mbedtls_platform_zeroize(active.password,sizeof active.password);
        }
        mbedtls_platform_zeroize(&c,sizeof c);
    }
}
static void wifi_event(void *arg,esp_event_base_t base,int32_t id,void *data) {
    network_command_t c={0};
    if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_START)c.op=OP_START;
    else if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_DISCONNECTED) {c.op=OP_DOWN;c.reason=((wifi_event_sta_disconnected_t*)data)->reason;}
    else if(base==IP_EVENT&&id==IP_EVENT_STA_GOT_IP) {c.op=OP_IP;ip_event_got_ip_t *e=data;c.ip_address=e->ip_info.ip.addr;snprintf(c.ip,sizeof c.ip,IPSTR,IP2STR(&e->ip_info.ip));}
    else return;
    if(xQueueSend(network_queue,&c,pdMS_TO_TICKS(100))!=pdTRUE)ESP_LOGW("wifi-setup","network queue full; dropped op=%d",c.op);
}
static void json_escape(char *out,const char *s) {
    while(*s) {unsigned char c=*s++;if(c=='"'||c=='\\') {*out++='\\';*out++=c;}else if(c<32) {sprintf(out,"\\u%04x",c);out+=6;}else *out++=c;}*out=0;
}
#if !CONFIG_CW_LAUNCHER_APP
static int access_config(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg) {
    struct ble_gap_conn_desc desc;
    if(!snapshot().setup_active||conn!=browser||ble_gap_conn_find(conn,&desc)||!desc.sec_state.authenticated||!desc.sec_state.encrypted)return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    uint8_t bytes[104];uint16_t size=0;network_command_t c={0};
    if(ble_hs_mbuf_to_flat(ctx->om,bytes,sizeof bytes,&size)) {mbedtls_platform_zeroize(bytes,sizeof bytes);return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;}
    bool valid=cw_wifi_packet_decode(bytes,size,&c.packet);mbedtls_platform_zeroize(bytes,sizeof bytes);
    if(!valid)return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    c.op=c.packet.op;bool queued=xQueueSend(network_queue,&c,0)==pdTRUE;mbedtls_platform_zeroize(&c,sizeof c);
    return queued?0:BLE_ATT_ERR_INSUFFICIENT_RES;
}
#endif
static int access_status(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg) {
    if(!snapshot().setup_active||conn!=browser)return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    static const char *states[]={"unconfigured","connecting","connected","failed","disconnected"};
    if(ctx->offset&&!status_length)return BLE_ATT_ERR_INVALID_OFFSET;
    // Keep one coherent JSON snapshot across all Read Blob fragments.
    if(ctx->offset==0) {
        cw_network_view_t v=snapshot();char ssid[193];json_escape(ssid,v.ssid);
        status_length=snprintf(status_json,sizeof status_json,"{\"v\":1,\"state\":\"%s\",\"ssid\":\"%s\",\"ip\":\"%s\",\"reason\":%d,\"request\":%lu,\"saved\":%s}",states[v.state],ssid,v.ip,v.reason,(unsigned long)v.request_id,v.saved?"true":"false");
    }
    return os_mbuf_append(ctx->om,status_json,status_length)==0?0:BLE_ATT_ERR_INSUFFICIENT_RES;
}
static int access_dropbox_config(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg) {
    struct ble_gap_conn_desc desc;
    if(!snapshot().setup_active||conn!=browser||ble_gap_conn_find(conn,&desc)||!desc.sec_state.authenticated||!desc.sec_state.encrypted)return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    uint8_t bytes[CW_DROPBOX_PACKET_MAX];uint16_t size=0;cw_dropbox_command_t command={0};
    if(ble_hs_mbuf_to_flat(ctx->om,bytes,sizeof bytes,&size)) {mbedtls_platform_zeroize(bytes,sizeof bytes);return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;}
    bool valid=cw_dropbox_packet_decode(bytes,size,&command);mbedtls_platform_zeroize(bytes,sizeof bytes);
    if(!valid)return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    bool queued=dropbox_setup_submit(&command);mbedtls_platform_zeroize(&command,sizeof command);return queued?0:BLE_ATT_ERR_INSUFFICIENT_RES;
}
static int access_dropbox_status(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg) {
    if(!snapshot().setup_active||conn!=browser)return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    if(ctx->offset&&!dropbox_length)return BLE_ATT_ERR_INVALID_OFFSET;
    if(!ctx->offset)dropbox_length=dropbox_setup_status(dropbox_json,sizeof dropbox_json);
    if(dropbox_length<=0)return BLE_ATT_ERR_INSUFFICIENT_RES;
    return os_mbuf_append(ctx->om,dropbox_json,dropbox_length)==0?0:BLE_ATT_ERR_INSUFFICIENT_RES;
}
static int access_signal(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg) {return BLE_ATT_ERR_READ_NOT_PERMITTED;}
static const struct ble_gatt_svc_def services[]={
    {.type=BLE_GATT_SVC_TYPE_PRIMARY,.uuid=&service_uuid.u,.characteristics=(struct ble_gatt_chr_def[]){
#if !CONFIG_CW_LAUNCHER_APP
        {.uuid=&config_uuid.u,.access_cb=access_config,.flags=BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_ENC|BLE_GATT_CHR_F_WRITE_AUTHEN},
#endif
        {.uuid=&status_uuid.u,.access_cb=access_status,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_READ_ENC|BLE_GATT_CHR_F_READ_AUTHEN},
        {.uuid=&signal_uuid.u,.access_cb=access_signal,.val_handle=&signal_handle,.flags=BLE_GATT_CHR_F_NOTIFY},
        {.uuid=&dropbox_config_uuid.u,.access_cb=access_dropbox_config,.flags=BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_ENC|BLE_GATT_CHR_F_WRITE_AUTHEN},
        {.uuid=&dropbox_status_uuid.u,.access_cb=access_dropbox_status,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_READ_ENC|BLE_GATT_CHR_F_READ_AUTHEN},
        {0}}}, {0}};
static void notify(struct ble_npl_event *e) {
    cw_network_view_t v=snapshot();
    if(browser!=BLE_HS_CONN_HANDLE_NONE&&v.paired) {
        uint8_t signal=v.state;struct os_mbuf *om=ble_hs_mbuf_from_flat(&signal,1);
        if(om)ble_gatts_notify_custom(browser,signal_handle,om);
    }
}
static int wifi_gap(struct ble_gap_event *e,void *arg);
static void control(struct ble_npl_event *e);
static int advertise(void) {
    struct ble_hs_adv_fields fields={0};fields.flags=BLE_HS_ADV_F_DISC_GEN|BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128=(ble_uuid128_t*)&service_uuid;fields.num_uuids128=1;fields.uuids128_is_complete=1;
    int rc=ble_gap_adv_set_fields(&fields);if(rc)return rc;
    uint8_t addr[6];ble_hs_id_copy_addr(own_type,addr,NULL);char name[24];snprintf(name,sizeof name,"CoffeeWatch-%02X%02X",addr[1],addr[0]);
    struct ble_hs_adv_fields response={0};response.name=(uint8_t*)name;response.name_len=strlen(name);response.name_is_complete=1;
    rc=ble_gap_adv_rsp_set_fields(&response);if(rc)return rc;
    struct ble_gap_adv_params params={.conn_mode=BLE_GAP_CONN_MODE_UND,.disc_mode=BLE_GAP_DISC_MODE_GEN};
    return ble_gap_adv_start(own_type,NULL,BLE_HS_FOREVER,&params,wifi_gap,NULL);
}
static void setup_state(bool active,bool paired,bool new_code) {
    portENTER_CRITICAL(&lock);view.setup_active=active;view.paired=paired;
    if(new_code) {view.passkey=esp_random()%1000000;view.setup_error=0;}
    portEXIT_CRITICAL(&lock);publish();
}
static int wifi_gap(struct ble_gap_event *e,void *arg) {
    if(e->type==BLE_GAP_EVENT_CONNECT) {
        ESP_LOGI("wifi-setup","BLE connect status=%d",e->connect.status);
        if(!e->connect.status) {
            if(!snapshot().setup_active||!requested_open||browser!=BLE_HS_CONN_HANDLE_NONE)ble_gap_terminate(e->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
            else {status_length=dropbox_length=0;browser=e->connect.conn_handle;int rc=ble_gap_security_initiate(browser);ESP_LOGI("wifi-setup","security request rc=%d",rc);}
        }
        else if(snapshot().setup_active)advertise();
    } else if(e->type==BLE_GAP_EVENT_PASSKEY_ACTION&&e->passkey.params.action==BLE_SM_IOACT_DISP) {
        struct ble_sm_io key={.action=BLE_SM_IOACT_DISP,.passkey=snapshot().passkey};int rc=ble_sm_inject_io(e->passkey.conn_handle,&key);ESP_LOGI("wifi-setup","display passkey action rc=%d",rc);
    } else if(e->type==BLE_GAP_EVENT_ENC_CHANGE) {
        struct ble_gap_conn_desc desc;
        bool paired=snapshot().setup_active&&requested_open&&!e->enc_change.status&&!ble_gap_conn_find(e->enc_change.conn_handle,&desc)&&desc.sec_state.encrypted&&desc.sec_state.authenticated;
        ESP_LOGI("wifi-setup","encryption status=%d authenticated=%u",e->enc_change.status,paired);
        setup_state(snapshot().setup_active,paired,false);
        if(!paired)ble_gap_terminate(e->enc_change.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
    } else if(e->type==BLE_GAP_EVENT_DISCONNECT) {
        ESP_LOGI("wifi-setup","BLE disconnected reason=%d",e->disconnect.reason);
        if(e->disconnect.conn.conn_handle!=browser)return 0;
        browser=BLE_HS_CONN_HANDLE_NONE;status_length=dropbox_length=0;
        if(requested_open) {
            if(snapshot().setup_active) {setup_state(true,false,true);advertise();}
            else control(NULL);
        }
    }
    return 0;
}
static void control(struct ble_npl_event *e) {
    if(!ble_ready)return;
    if(requested_open&&!snapshot().setup_active) {
        if(browser!=BLE_HS_CONN_HANDLE_NONE)return;
        setup_state(true,false,true);
        int rc=advertise();if(rc) {portENTER_CRITICAL(&lock);view.setup_error=rc;portEXIT_CRITICAL(&lock);setup_state(false,false,false);}
    } else if(!requested_open&&snapshot().setup_active) {
        setup_state(false,false,false);ble_gap_adv_stop();
        if(browser!=BLE_HS_CONN_HANDLE_NONE)ble_gap_terminate(browser,BLE_ERR_REM_USER_CONN_TERM);
    }
}
static void post_control_op(int op) {
    if(!network_queue)return;
    network_command_t c={.op=op};
    if(xQueueSend(network_queue,&c,pdMS_TO_TICKS(100))!=pdTRUE)ESP_LOGW("wifi-setup","network queue full; dropped op=%d",op);
}
void wifi_setup_open(void) {requested_open=true;post_control_op(OP_SETUP_OPEN);ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&control_event);}
void wifi_setup_close(void) {requested_open=false;post_control_op(OP_SETUP_CLOSE);ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&control_event);}
void wifi_setup_reset(int reason) {ble_ready=false;requested_open=false;post_control_op(OP_SETUP_CLOSE);browser=BLE_HS_CONN_HANDLE_NONE;portENTER_CRITICAL(&lock);view.setup_error=reason;portEXIT_CRITICAL(&lock);setup_state(false,false,false);}
void wifi_setup_synced(uint8_t type) {own_type=type;ble_ready=true;ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&control_event);}
bool wifi_setup_acquire(uint32_t timeout_ms) {
    if(!network_queue||!net_events||!handshake_mutex||!handshake_ack)return false;
    xSemaphoreTake(handshake_mutex,portMAX_DELAY);
    network_command_t c={.op=OP_ACQUIRE};
    configASSERT(xQueueSend(network_queue,&c,portMAX_DELAY)==pdTRUE);
    xSemaphoreTake(handshake_ack,portMAX_DELAY);
    xSemaphoreGive(handshake_mutex);
    EventBits_t bits=xEventGroupWaitBits(net_events,NET_CONNECTED_BIT|NET_FAILED_BIT,pdFALSE,pdFALSE,pdMS_TO_TICKS(timeout_ms));
    return (bits&NET_CONNECTED_BIT)!=0;
}
void wifi_setup_release(void) {
    if(!network_queue)return;
    network_command_t c={.op=OP_RELEASE};
    configASSERT(xQueueSend(network_queue,&c,portMAX_DELAY)==pdTRUE);
}
bool wifi_setup_connected(void) {return net_events&&(xEventGroupGetBits(net_events)&NET_CONNECTED_BIT)!=0;}
void wifi_setup_register(void) {
    /* SMP checks key-store capacity even for a non-bonding session. */
    ble_store_config_init();
    ble_npl_event_init(&control_event,control,NULL);ble_npl_event_init(&notify_event,notify,NULL);
    ble_svc_gap_init();ble_svc_gatt_init();
    configASSERT(ble_gatts_count_cfg(services)==0);configASSERT(ble_gatts_add_svcs(services)==0);
    configASSERT(ble_svc_gap_device_name_set("Coffee Watch")==0);
    ble_hs_cfg.sm_io_cap=BLE_SM_IO_CAP_DISP_ONLY;ble_hs_cfg.sm_bonding=0;ble_hs_cfg.sm_mitm=1;ble_hs_cfg.sm_sc=1;ble_hs_cfg.sm_sc_only=1;
}
void wifi_setup_init(void) {
    network_queue=xQueueCreate(16,sizeof(network_command_t));configASSERT(network_queue);
    net_events=xEventGroupCreate();configASSERT(net_events);
    handshake_mutex=xSemaphoreCreateMutex();configASSERT(handshake_mutex);
    handshake_ack=xSemaphoreCreateBinary();configASSERT(handshake_ack);
    esp_err_t rc=esp_netif_init();if(rc!=ESP_OK&&rc!=ESP_ERR_INVALID_STATE)ESP_ERROR_CHECK(rc);
    rc=esp_event_loop_create_default();if(rc!=ESP_OK&&rc!=ESP_ERR_INVALID_STATE)ESP_ERROR_CHECK(rc);
#if CONFIG_CW_LAUNCHER_APP
    cw_launcher_net_start(); /* SDK: bootloader hold check and hub agent (Wi-Fi stays off until needed) */
#endif
    station_interface=esp_netif_create_default_wifi_sta();configASSERT(station_interface);
    wifi_init_config_t config=WIFI_INIT_CONFIG_DEFAULT();ESP_ERROR_CHECK(esp_wifi_init(&config));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,wifi_event,NULL));
    bool saved=has_saved_credentials();
    portENTER_CRITICAL(&lock);view.saved=saved;view.state=saved?CW_NET_DISCONNECTED:CW_NET_UNCONFIGURED;portEXIT_CRITICAL(&lock);
    configASSERT(xTaskCreate(network_task,"wifi-config",4096,NULL,4,NULL)==pdPASS);
    dropbox_setup_init();
}
