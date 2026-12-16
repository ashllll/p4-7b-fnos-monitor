#!/usr/bin/env python3
"""Compile the real BSP error macros and startup paths against stubs.

The BSP_ERROR_CHECK value comes from Kconfig plus sdkconfig.defaults, so a
regression that turns it back on fails the same way the board does.
"""
import re
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = (root / 'components/esp32_p4_wifi6_touch_lcd_7b/esp32_p4_wifi6_touch_lcd_7b.c').read_text()
kconfig = (root / 'components/esp32_p4_wifi6_touch_lcd_7b/Kconfig').read_text()
defaults = (root / 'sdkconfig.defaults').read_text()


def bsp_error_check_value():
    block = re.search(r'^\s*config BSP_ERROR_CHECK\s*$((?:\s+.*\n)*)', kconfig, re.M)
    if not block:
        raise RuntimeError('missing BSP_ERROR_CHECK Kconfig entry')
    default = re.search(r'^\s+default ([yn])\s*$', block.group(1), re.M)
    value = 1 if default and default.group(1) == 'y' else 0
    if re.search(r'^CONFIG_BSP_ERROR_CHECK=y\s*$', defaults, re.M):
        value = 1
    elif re.search(r'^# CONFIG_BSP_ERROR_CHECK is not set\s*$', defaults, re.M):
        value = 0
    return value


error_check = bsp_error_check_value()


def function(name):
    match = re.search(r'^(?:static )?[\w *]+\b' + name + r'\([^;]*?\)\s*\{', source, re.M)
    if not match:
        raise RuntimeError('missing production function: ' + name)
    start = source.index('{', match.start())
    depth = 1
    end = start + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[match.start():end]


preamble = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_check.h"
#include "bsp_err_check.h"

#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define TAG "test"
#define CONFIG_BSP_I2C_CLK_SPEED_HZ 400000
#define CONFIG_BSP_LCD_DPI_BUFFER_NUMS 2
#define ESP_IDF_VERSION 50505
#define ESP_IDF_VERSION_VAL(a, b, c) (((a) * 10000) + ((b) * 100) + (c))
#define BSP_LCD_H_RES 1024
#define BSP_LCD_V_RES 600
#define BSP_LCD_RST 9
#define BSP_LCD_TOUCH_RST 1
#define BSP_LCD_TOUCH_INT 2
#define BSP_LCD_MIPI_DSI_LANE_NUM 2
#define BSP_LCD_MIPI_DSI_LANE_BITRATE_MBPS 1000
#define BSP_MIPI_DSI_PHY_PWR_LDO_CHAN 3
#define BSP_MIPI_DSI_PHY_PWR_LDO_VOLTAGE_MV 2500
#define BSP_LCD_COLOR_SPACE 0
#define LCD_COLOR_PIXEL_FORMAT_RGB565 0
#define EK79007_1024_600_PANEL_60HZ_CONFIG(fmt) { .dummy = (fmt) }
#define ESP_LV_ADAPTER_PANEL_IF_MIPI_DSI 0
#define ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS 0x5d
#define ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP 0x14
#define pdMS_TO_TICKS(ms) (ms)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define BSP_TOUCH_PROBE_ATTEMPTS 3
#define BSP_TOUCH_PROBE_DELAY_MS 50

typedef void *esp_lcd_panel_io_handle_t;
typedef void *esp_lcd_panel_handle_t;
typedef void *esp_lcd_dsi_bus_handle_t;
typedef void *esp_ldo_channel_handle_t;
typedef void *esp_lcd_touch_handle_t;
typedef struct lv_display_t lv_display_t;
typedef struct lv_indev_t lv_indev_t;

typedef struct {
    struct { int swap_xy, mirror_x, mirror_y; } flags;
} bsp_touch_config_t;

typedef struct {
    int x_max, y_max;
    int rst_gpio_num, int_gpio_num;
    struct { int reset, interrupt; } levels;
    struct { int swap_xy, mirror_x, mirror_y; } flags;
} esp_lcd_touch_config_t;

typedef struct {
    uint8_t dev_addr;
    uint32_t scl_speed_hz;
} esp_lcd_panel_io_i2c_config_t;

#define ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG() \
    ((esp_lcd_panel_io_i2c_config_t){ .dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS })

typedef struct { int dummy; } bsp_display_config_t;
typedef struct {
    esp_lcd_dsi_bus_handle_t mipi_dsi_bus;
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_handle_t panel;
    esp_lcd_panel_handle_t control;
} bsp_lcd_handles_t;
typedef struct { int chan_id; int voltage_mv; } esp_ldo_channel_config_t;
typedef struct {
    int bus_id; int num_data_lanes; int phy_clk_src; int lane_bit_rate_mbps;
} esp_lcd_dsi_bus_config_t;
typedef struct { int virtual_channel; int lcd_cmd_bits; int lcd_param_bits; } esp_lcd_dbi_io_config_t;
typedef struct { int dummy; int num_fbs; } esp_lcd_dpi_panel_config_t;
typedef struct {
    struct { void *dsi_bus; esp_lcd_dpi_panel_config_t *dpi_config; } mipi_config;
} ek79007_vendor_config_t;
typedef struct {
    int bits_per_pixel; int rgb_ele_order; int reset_gpio_num; void *vendor_config;
} esp_lcd_panel_dev_config_t;

static void *i2c_handle = NULL;
static int probe_calls, delay_calls, create_calls, io_del_calls, touch_init_rc, i2c_init_rc;
static int probe_ok_at = -1, probe_ok_addr, created_addr;

static esp_err_t bsp_i2c_init(void)
{
    return i2c_init_rc;
}

static esp_err_t bsp_i2c_device_probe(uint8_t addr)
{
    int index = probe_calls++;
    if (index == probe_ok_at && addr == probe_ok_addr) {
        return ESP_OK;
    }
    return 1;
}

static void vTaskDelay(uint32_t ticks)
{
    (void)ticks;
    delay_calls++;
}

static esp_err_t esp_lcd_new_panel_io_i2c(void *bus, const esp_lcd_panel_io_i2c_config_t *cfg,
                                          esp_lcd_panel_io_handle_t *out)
{
    (void)bus;
    created_addr = cfg->dev_addr;
    *out = (void *)1;
    return ESP_OK;
}

static esp_err_t esp_lcd_panel_io_del(esp_lcd_panel_io_handle_t io)
{
    (void)io;
    io_del_calls++;
    return ESP_OK;
}

static esp_err_t esp_lcd_touch_new_i2c_gt911(esp_lcd_panel_io_handle_t io,
                                             const esp_lcd_touch_config_t *cfg,
                                             esp_lcd_touch_handle_t *ret_touch)
{
    (void)io;
    (void)cfg;
    create_calls++;
    if (touch_init_rc != ESP_OK) {
        return touch_init_rc;
    }
    *ret_touch = (void *)1;
    return ESP_OK;
}

static void reset_fixture(void)
{
    probe_calls = 0;
    delay_calls = 0;
    create_calls = 0;
    io_del_calls = 0;
    touch_init_rc = ESP_OK;
    i2c_init_rc = ESP_OK;
    probe_ok_at = -1;
    probe_ok_addr = 0;
    created_addr = -1;
}

static int ldo_acquire_calls, ldo_release_calls, bus_new_calls, bus_del_calls;
static int io_dbi_new_calls, panel_new_calls, panel_del_calls, panel_reset_calls, panel_init_calls;
static int ldo_acquire_rc, ldo_release_rc, bus_new_rc, io_dbi_new_rc;
static int panel_new_rc, panel_reset_rc, panel_init_rc;
static int adapter_init_rc, bright_init_rc, adapter_start_rc;
static int adapter_init_calls, bright_init_calls, register_display_calls, adapter_deinit_calls;
static lv_display_t *lcd_display;
static lv_indev_t *touch_input;
static lv_indev_t *disp_indev = NULL;

static esp_err_t esp_ldo_acquire_channel(const esp_ldo_channel_config_t *cfg, esp_ldo_channel_handle_t *out)
{
    assert(cfg->chan_id == BSP_MIPI_DSI_PHY_PWR_LDO_CHAN);
    assert(cfg->voltage_mv == BSP_MIPI_DSI_PHY_PWR_LDO_VOLTAGE_MV);
    ldo_acquire_calls++;
    assert(*out == NULL);
    if (ldo_acquire_rc != ESP_OK) {
        return ldo_acquire_rc;
    }
    *out = (void *)0x3;
    return ESP_OK;
}

static esp_err_t esp_ldo_release_channel(esp_ldo_channel_handle_t chan)
{
    assert(chan == (void *)0x3);
    ldo_release_calls++;
    return ldo_release_rc;
}

static esp_err_t esp_lcd_new_dsi_bus(const esp_lcd_dsi_bus_config_t *cfg, esp_lcd_dsi_bus_handle_t *out)
{
    assert(cfg->num_data_lanes == BSP_LCD_MIPI_DSI_LANE_NUM);
    assert(cfg->lane_bit_rate_mbps == BSP_LCD_MIPI_DSI_LANE_BITRATE_MBPS);
    bus_new_calls++;
    if (bus_new_rc != ESP_OK) {
        return bus_new_rc;
    }
    *out = (void *)0x10;
    return ESP_OK;
}

static esp_err_t esp_lcd_del_dsi_bus(esp_lcd_dsi_bus_handle_t bus)
{
    assert(bus == (void *)0x10);
    bus_del_calls++;
    return ESP_OK;
}

static esp_err_t esp_lcd_new_panel_io_dbi(esp_lcd_dsi_bus_handle_t bus, const esp_lcd_dbi_io_config_t *cfg,
                                          esp_lcd_panel_io_handle_t *out)
{
    assert(bus == (void *)0x10);
    assert(cfg->lcd_cmd_bits == 8 && cfg->lcd_param_bits == 8);
    io_dbi_new_calls++;
    if (io_dbi_new_rc != ESP_OK) {
        return io_dbi_new_rc;
    }
    *out = (void *)0x20;
    return ESP_OK;
}

static esp_err_t esp_lcd_new_panel_ek79007(esp_lcd_panel_io_handle_t io, const esp_lcd_panel_dev_config_t *cfg,
                                           esp_lcd_panel_handle_t *out)
{
    assert(io == (void *)0x20);
    assert(cfg->bits_per_pixel == 16);
    panel_new_calls++;
    if (panel_new_rc != ESP_OK) {
        return panel_new_rc;
    }
    *out = (void *)0x30;
    return ESP_OK;
}

static esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t panel)
{
    assert(panel == (void *)0x30);
    panel_reset_calls++;
    return panel_reset_rc;
}

static esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel)
{
    assert(panel == (void *)0x30);
    panel_init_calls++;
    return panel_init_rc;
}

static esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t panel)
{
    assert(panel == (void *)0x30);
    panel_del_calls++;
    return ESP_OK;
}

typedef struct {
    int lv_adapter_cfg;
    int rotation;
    int tear_avoid_mode;
    struct { int swap_xy, mirror_x, mirror_y; } touch_flags;
} bsp_display_cfg_t;

typedef struct {
    int interface, rotation, hor_res, ver_res, buffer_height;
    bool use_psram, enable_ppa_accel, require_double_buffer;
} esp_lv_adapter_display_profile_t;
typedef struct {
    void *panel, *panel_io;
    esp_lv_adapter_display_profile_t profile;
    int tear_avoid_mode;
} esp_lv_adapter_display_config_t;

static esp_err_t esp_lv_adapter_init(int *cfg)
{
    (void)cfg;
    adapter_init_calls++;
    return adapter_init_rc;
}

static esp_err_t bsp_display_brightness_init(void)
{
    bright_init_calls++;
    return bright_init_rc;
}

static lv_display_t *esp_lv_adapter_register_display(const esp_lv_adapter_display_config_t *cfg)
{
    assert(cfg->panel != NULL && cfg->panel_io != NULL);
    register_display_calls++;
    return lcd_display;
}

static esp_err_t esp_lv_adapter_deinit(void)
{
    adapter_deinit_calls++;
    return ESP_OK;
}

static lv_indev_t *bsp_display_indev_init(const bsp_display_cfg_t *cfg, lv_display_t *disp)
{
    (void)cfg;
    (void)disp;
    return touch_input;
}

static esp_err_t esp_lv_adapter_start(void)
{
    return adapter_start_rc;
}

static void bsp_display_release_lcd(esp_lcd_panel_handle_t panel, esp_lcd_panel_io_handle_t io,
                                    esp_lcd_dsi_bus_handle_t bus);

static void reset_display_fixture(void)
{
    bsp_display_release_lcd(NULL, NULL, NULL);
    ldo_acquire_calls = ldo_release_calls = bus_new_calls = bus_del_calls = 0;
    io_dbi_new_calls = panel_new_calls = panel_del_calls = panel_reset_calls = panel_init_calls = 0;
    io_del_calls = 0;
    ldo_acquire_rc = ldo_release_rc = bus_new_rc = io_dbi_new_rc = ESP_OK;
    panel_new_rc = panel_reset_rc = panel_init_rc = ESP_OK;
    adapter_init_rc = bright_init_rc = adapter_start_rc = ESP_OK;
    adapter_init_calls = bright_init_calls = register_display_calls = adapter_deinit_calls = 0;
    lcd_display = (lv_display_t *)1;
    touch_input = NULL;
    disp_indev = NULL;
}
'''

checks = r'''
static void expect_display_new_failure(int stage,
                                       int acquire, int bus_new, int io_new, int panel_new,
                                       int reset, int init,
                                       int panel_del, int io_del, int bus_del, int release)
{
    bsp_display_config_t cfg = {0};
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)0x77;
    esp_lcd_panel_io_handle_t io = (esp_lcd_panel_io_handle_t)0x77;
    reset_display_fixture();
    switch (stage) {
    case 1: bright_init_rc = ESP_FAIL; break;
    case 2: ldo_acquire_rc = ESP_FAIL; break;
    case 3: bus_new_rc = ESP_FAIL; break;
    case 4: io_dbi_new_rc = ESP_FAIL; break;
    case 5: panel_new_rc = ESP_FAIL; break;
    case 6: panel_reset_rc = ESP_FAIL; break;
    case 7: panel_init_rc = ESP_FAIL; break;
    default: assert(0);
    }
    assert(bsp_display_new(&cfg, &panel, &io) == ESP_FAIL);
    assert(panel == NULL && io == NULL);
    assert(ldo_acquire_calls == acquire && ldo_release_calls == release);
    assert(bus_new_calls == bus_new && io_dbi_new_calls == io_new && panel_new_calls == panel_new);
    assert(panel_reset_calls == reset && panel_init_calls == init);
    assert(panel_del_calls == panel_del && io_del_calls == io_del && bus_del_calls == bus_del);
}

int main(void)
{
    bsp_touch_config_t cfg = {0};
    esp_lcd_touch_handle_t touch = NULL;
    bsp_display_cfg_t display_cfg = {0};
    bsp_lcd_handles_t handles = {0};

    /* Absent controller: three attempts, two back-off delays, no panel IO created. */
    reset_fixture();
    assert(bsp_touch_new(&cfg, &touch) == ESP_ERR_NOT_FOUND);
    assert(probe_calls == 6);
    assert(delay_calls == 2);
    assert(create_calls == 0);

    /* Backup address appears on the second attempt. */
    reset_fixture();
    probe_ok_at = 3;
    probe_ok_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
    assert(bsp_touch_new(&cfg, &touch) == ESP_OK);
    assert(probe_calls == 4);
    assert(delay_calls == 1);
    assert(created_addr == ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP);
    assert(create_calls == 1);
    assert(io_del_calls == 0);

    /* Primary address appears on the third attempt. */
    reset_fixture();
    probe_ok_at = 4;
    probe_ok_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS;
    assert(bsp_touch_new(&cfg, &touch) == ESP_OK);
    assert(probe_calls == 5);
    assert(delay_calls == 2);
    assert(created_addr == ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS);
    assert(io_del_calls == 0);

    /* Touch driver failure releases the panel IO it was given. */
    reset_fixture();
    probe_ok_at = 0;
    probe_ok_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS;
    touch_init_rc = ESP_ERR_NOT_FOUND;
    assert(bsp_touch_new(&cfg, &touch) == ESP_ERR_NOT_FOUND);
    assert(create_calls == 1);
    assert(io_del_calls == 1);

    /* An I2C init failure propagates instead of aborting. */
    reset_fixture();
    i2c_init_rc = ESP_FAIL;
    assert(bsp_touch_new(&cfg, &touch) == ESP_FAIL);
    assert(probe_calls == 0);

    /* Successful panel creation returns all handles; release is paired and idempotent. */
    reset_display_fixture();
    assert(bsp_display_new_with_handles(NULL, &handles) == ESP_OK);
    assert(handles.panel == (void *)0x30 && handles.io == (void *)0x20);
    assert(handles.mipi_dsi_bus == (void *)0x10 && handles.control == NULL);
    assert(ldo_acquire_calls == 1 && ldo_release_calls == 0);
    assert(bus_new_calls == 1 && io_dbi_new_calls == 1 && panel_new_calls == 1);
    assert(panel_reset_calls == 1 && panel_init_calls == 1);
    assert(panel_del_calls == 0 && io_del_calls == 0 && bus_del_calls == 0);
    bsp_display_release_lcd(handles.panel, handles.io, handles.mipi_dsi_bus);
    assert(panel_del_calls == 1 && io_del_calls == 1 && bus_del_calls == 1);
    assert(ldo_release_calls == 1);
    bsp_display_release_lcd(NULL, NULL, NULL);
    assert(ldo_release_calls == 1);

    /* A failed LDO release must not leave the handle stuck for the next attempt. */
    reset_display_fixture();
    assert(bsp_display_new_with_handles(NULL, &handles) == ESP_OK);
    ldo_release_rc = ESP_FAIL;
    bsp_display_release_lcd(handles.panel, handles.io, handles.mipi_dsi_bus);
    assert(ldo_release_calls == 1);
    ldo_release_rc = ESP_OK;
    bsp_display_release_lcd(NULL, NULL, NULL);
    assert(ldo_release_calls == 1);

    /* Every bsp_display_new failure returns errors and releases what it acquired. */
    expect_display_new_failure(1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    expect_display_new_failure(2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    expect_display_new_failure(3, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1);
    expect_display_new_failure(4, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1);
    expect_display_new_failure(5, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1);
    expect_display_new_failure(6, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1);
    expect_display_new_failure(7, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1);

    /* The display starts without touch when the optional panel input is missing. */
    reset_display_fixture();
    assert(bsp_display_start_with_config(&display_cfg) == lcd_display);
    assert(ldo_acquire_calls == 1 && ldo_release_calls == 0 && adapter_deinit_calls == 0);

    /* Adapter init failure returns NULL without touching the panel. */
    reset_display_fixture();
    adapter_init_rc = ESP_FAIL;
    assert(bsp_display_start_with_config(&display_cfg) == NULL);
    assert(adapter_init_calls == 1 && ldo_acquire_calls == 0 && adapter_deinit_calls == 0);

    /* Brightness failure deinitializes the adapter for the next retry. */
    reset_display_fixture();
    bright_init_rc = ESP_FAIL;
    assert(bsp_display_start_with_config(&display_cfg) == NULL);
    assert(bright_init_calls == 1 && ldo_acquire_calls == 0 && adapter_deinit_calls == 1);

    /* Display registration failure releases both adapter and hardware resources. */
    reset_display_fixture();
    lcd_display = NULL;
    assert(bsp_display_start_with_config(&display_cfg) == NULL);
    assert(register_display_calls == 1 && adapter_deinit_calls == 1);
    assert(ldo_acquire_calls == 1 && ldo_release_calls == 1);
    assert(panel_del_calls == 1 && io_del_calls == 1 && bus_del_calls == 1);

    /* Adapter start failure cleans up hardware, and the next start can initialize again. */
    reset_display_fixture();
    touch_input = (lv_indev_t *)2;
    adapter_start_rc = ESP_FAIL;
    assert(bsp_display_start_with_config(&display_cfg) == NULL);
    assert(disp_indev == NULL);
    assert(adapter_deinit_calls == 1);
    assert(ldo_acquire_calls == 1 && ldo_release_calls == 1);
    assert(panel_del_calls == 1 && io_del_calls == 1 && bus_del_calls == 1);
    adapter_start_rc = ESP_OK;
    assert(bsp_display_start_with_config(&display_cfg) == lcd_display);
    assert(disp_indev == touch_input);
    assert(adapter_init_calls == 2 && register_display_calls == 2);
    assert(ldo_acquire_calls == 2 && ldo_release_calls == 1);
    assert(panel_del_calls == 1 && io_del_calls == 1 && bus_del_calls == 1);

    puts("PASS: BSP errors return without abort; touch retries and display/LDO cleanup intact");
    return 0;
}
'''

stub_esp_check = '''#pragma once
#include <stdlib.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERROR_CHECK(x) do { if ((x) != ESP_OK) abort(); } while (0)
#define ESP_RETURN_ON_ERROR(x, tag, fmt, ...) do { esp_err_t rc_ = (x); if (rc_ != ESP_OK) return rc_; } while (0)
#define ESP_GOTO_ON_ERROR(x, goto_tag, tag, fmt, ...) do { esp_err_t rc_ = (x); if (rc_ != ESP_OK) { ret = rc_; goto goto_tag; } } while (0)
'''

with tempfile.TemporaryDirectory() as tmp:
    tmp_path = Path(tmp)
    (tmp_path / 'sdkconfig.h').write_text(f'#define CONFIG_BSP_ERROR_CHECK {error_check}\n')
    (tmp_path / 'esp_check.h').write_text(stub_esp_check)
    src = tmp_path / 'main.c'
    exe = tmp_path / 'touch_startup'
    funcs = ['bsp_touch_new', 'bsp_set_dsi_phy_power', 'bsp_display_release_lcd',
             'bsp_display_new_with_handles', 'bsp_display_new',
             'bsp_display_lcd_init', 'bsp_display_start_with_config']
    src.write_text(preamble + ''.join(function(n) + '\n' for n in funcs) + checks)
    priv_include = root / 'components/esp32_p4_wifi6_touch_lcd_7b/priv_include'
    build = subprocess.run(['cc', '-std=c99', '-Wall', '-Wextra', '-Werror',
                            '-I', str(tmp_path), '-I', str(priv_include),
                            '-o', str(exe), str(src)],
                           text=True, capture_output=True)
    if build.returncode != 0:
        raise SystemExit('compile failed:\n' + build.stderr)
    run = subprocess.run([str(exe)], text=True, capture_output=True)
    if run.returncode != 0:
        raise SystemExit('run failed:\n' + run.stdout + run.stderr)
    print(run.stdout, end='')