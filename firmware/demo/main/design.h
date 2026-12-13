#pragma once
#include <cstdint>
// Shared visual tokens for the 468 x 466 framebuffer / round 466px viewport.
namespace design {
constexpr uint32_t background=0x000000,foreground=0xe9eee8,muted=0x8d9e93;
constexpr uint32_t accent=0xc9f27b,line=0x334038,button=0x26352a;
// Brew chart: added-water steps behind the temperature curve.
constexpr uint32_t water_area=0x223028,water_edge=0x55685c;
// Two scales: beverage (cup scale) drawn over the added water.
constexpr uint32_t out_area=0x29423f,out_edge=0x78a39b;
constexpr int center_x=234,center_y=233,button_top=354;
constexpr int button_height=466-button_top,button_center_y=button_top+button_height/2;
namespace setup_close {
constexpr int width=112,height=44,left=center_x-width/2,top=392;
}
namespace type {
constexpr int hero=90,status=44,ready=60,label=22,body=26;
constexpr int metric=36,result=46,button=34,time=64;
}
namespace display {
constexpr uint8_t active_brightness=160,dim_brightness=24;
constexpr int64_t dim_after_us=45LL*1000000;
constexpr uint8_t target_brightness(int64_t now_us,int64_t last_activity_us,bool keep_bright) {
    return (keep_bright||now_us-last_activity_us<dim_after_us)?active_brightness:dim_brightness;
}
}
namespace motion {
constexpr int frame_us=16000,enter_us=240000,value_us=180000;
constexpr int carousel_us=340000;
}
}
