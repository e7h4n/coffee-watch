"""Exercise Home & Ready dose input routing and the startup health gate."""
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class HomeInput(unittest.TestCase):
    def test_home_and_ready_touch_targets(self):
        ui = (ROOT / "firmware/demo/main/ui.cpp").read_text()
        handlers = ui[ui.index("bool ui_enabled("):ui.index("// Probe temperature curve")]
        header = (ROOT / "firmware/demo/main/ui.h").read_text()
        actions = header[header.index("enum {UI_DOSE_DOWN"):].split(";", 1)[0] + ";"
        fixture = """
#include <cassert>
#include <cstdint>
enum {CW_HOME,CW_BREWER,CW_READY,CW_BREW,CW_TDS,CW_REPORT};
#define CW_DOSE_MIN_CG 100
#define CW_DOSE_MAX_CG 10000
#include "design.h"
struct UiState {
    bool wifi_setup=false;
};
struct cw_flow_t {
    int stage=CW_HOME;
    bool scale_ready=false, interrupted=false;
    int32_t dose_cg=1500;
};
"""
        checks = """
int main() {
    cw_flow_t flow;
    UiState ui;
    // Idle Home (Connect scale): only the bottom Wi-Fi / Dropbox setup button is active.
    assert(ui_hit(flow,234,82,&ui)==0);
    assert(ui_hit(flow,234,200,&ui)==0);
    assert(ui_hit(flow,234,400,&ui)==1);
    ui.wifi_setup=true;
    assert(ui_hit(flow,234,365,&ui)==0); // Dropbox status
    assert(ui_hit(flow,130,410,&ui)==0); // Outside compact Close
    assert(ui_hit(flow,234,410,&ui)==1);
    assert(ui_enabled(flow,1,&ui)); // Physical Select
    // Brewer carousel: bottom confirm action.
    ui.wifi_setup=false;
    flow.stage=CW_BREWER;
    flow.scale_ready=true;
    assert(ui_hit(flow,234,200,&ui)==0);
    assert(ui_hit(flow,234,400,&ui)==1);
    // Ready screen: split -0.5 g / +0.5 g bottom targets and bounds.
    flow.stage=CW_READY;
    flow.scale_ready=true;
    flow.dose_cg=1500;
    assert(ui_hit(flow,234,200,&ui)==0);
    assert(ui_hit(flow,154,396,&ui)==UI_DOSE_DOWN);
    assert(ui_hit(flow,314,396,&ui)==UI_DOSE_UP);
    flow.dose_cg=CW_DOSE_MIN_CG;
    assert(ui_hit(flow,154,396,&ui)==0);
    assert(ui_hit(flow,314,396,&ui)==UI_DOSE_UP);
    flow.dose_cg=CW_DOSE_MAX_CG;
    assert(ui_hit(flow,154,396,&ui)==UI_DOSE_DOWN);
    assert(ui_hit(flow,314,396,&ui)==0);
    // Display power policy: pure black background, auto-dim after inactivity,
    // staying bright while brewing or animating.
    assert(design::background==0x000000u);
    assert(design::motion::frame_us<=16667);
    assert(design::display::target_brightness(1000,1000,false)==design::display::active_brightness);
    assert(design::display::target_brightness(design::display::dim_after_us-1,0,false)==design::display::active_brightness);
    assert(design::display::target_brightness(design::display::dim_after_us,0,false)==design::display::dim_brightness);
    assert(design::display::target_brightness(design::display::dim_after_us*2,0,true)==design::display::active_brightness);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            source = pathlib.Path(tmp) / "home.cpp"
            binary = source.with_suffix("")
            source.write_text(fixture + actions + "\n" + handlers + checks)
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "firmware/demo/main"), str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_boot_health(self):
        main = (ROOT / "firmware/demo/main/main.cpp").read_text()
        self.assertIn("esp_task_wdt_reset()", main)
        startup = main[main.index('extern "C" void app_main()'):]
        self.assertLess(startup.index("esp_task_wdt_add(nullptr)"), startup.index("nvs_flash_init()"))
        self.assertLess(startup.index("esp_task_wdt_add(nullptr)"), startup.index("board_init()"))
        self.assertIn("now-health_started>=10000000", main)
        self.assertIn("board_canvas().width()==468&&board_canvas().height()==466", main)

    def test_audio_removed(self):
        self.assertFalse((ROOT / "firmware/demo/main/audio.cpp").exists())
        self.assertFalse((ROOT / "firmware/demo/main/audio.h").exists())
        for rel in ("firmware/demo/main/main.cpp", "firmware/demo/main/board.cpp",
                    "firmware/demo/main/board.h", "firmware/demo/main/CMakeLists.txt"):
            text = (ROOT / rel).read_text()
            self.assertNotIn("audio.h", text)
            self.assertNotIn("audio_chirp", text)
            self.assertNotIn("esp_codec_dev", text)

    def test_roast_color_removed(self):
        for rel in (
            "firmware/components/roast_color",
            "firmware/components/max30101",
            "firmware/components/app_mode",
            "firmware/demo/main/color_mode.cpp",
            "firmware/demo/main/color_mode.h",
            "firmware/demo/main/color_sensor.c",
            "firmware/demo/main/color_sensor.h",
            "spec/colorimeter.md",
        ):
            self.assertFalse((ROOT / rel).exists(), rel)
        for rel in (
            "firmware/demo/main/main.cpp",
            "firmware/demo/main/ui.h",
            "firmware/demo/main/ui.cpp",
            "firmware/demo/main/dropbox_setup.h",
            "firmware/demo/main/dropbox_setup.c",
            "firmware/demo/main/CMakeLists.txt",
        ):
            text = (ROOT / rel).read_text()
            for token in ("roast_color", "color_mode", "color_sensor", "app_mode", "max30101", "dropbox_setup_color"):
                self.assertNotIn(token, text, f"{token} in {rel}")


if __name__ == "__main__":
    unittest.main()
