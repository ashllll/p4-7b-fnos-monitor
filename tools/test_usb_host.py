#!/usr/bin/env python3
"""Exercise the real BSP USB host task lifecycle against pthread stubs."""
import re
import subprocess
import tempfile
from pathlib import Path


root = Path(__file__).resolve().parents[1]
source = (root / "components/esp32_p4_wifi6_touch_lcd_7b/esp32_p4_wifi6_touch_lcd_7b.c").read_text()


def function(name):
    match = re.search(r"^(?:static )?[\w *]+\b" + name + r"\([^;]*?\)\s*\{", source, re.M)
    if not match:
        raise RuntimeError("missing production function: " + name)
    start = source.index("{", match.start())
    depth = 1
    end = start + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


ESP_CHECK_STUB = """#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_FINISHED 0x10e
#define CONFIG_BSP_ERROR_CHECK 0
#define unlikely(x) __builtin_expect(!!(x), 0)
#define ESP_ERROR_CHECK(x) do { if ((x) != ESP_OK) abort(); } while (0)
"""

C_SOURCE = r"""
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include "esp_check.h"
#include "bsp_err_check.h"

typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef void *TaskHandle_t;
typedef void *SemaphoreHandle_t;
typedef struct { int dummy; } StaticSemaphore_t;
typedef void (*TaskFunction_t)(void *);
typedef int bsp_usb_host_power_mode_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(ms) ((TickType_t)((ms) / 20))
#define ESP_INTR_FLAG_LEVEL1 2
#define USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS 1
#define USB_HOST_LIB_EVENT_FLAGS_ALL_FREE 2
typedef struct { bool skip_phy_setup; int intr_flags; } usb_host_config_t;

static int error_logs, warning_logs, info_logs;
#define ESP_LOGE(...) do { error_logs++; } while (0)
#define ESP_LOGW(...) do { warning_logs++; } while (0)
#define ESP_LOGI(...) do { info_logs++; } while (0)
#define TAG "test"

struct task_stub {
    pthread_t thread;
    TaskFunction_t fn;
    void *arg;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    unsigned notifications;
    bool started;
    bool exited;
};

static struct task_stub *all_tasks[32];
static int task_count;
static bool fake_task_create_fail;
static bool notifications_after_exit;
static int notify_calls;
static _Thread_local struct task_stub *tls_task;

static void *task_entry(void *arg)
{
    struct task_stub *t = arg;
    tls_task = t;
    pthread_mutex_lock(&t->mu);
    t->started = true;
    pthread_cond_broadcast(&t->cv);
    pthread_mutex_unlock(&t->mu);
    t->fn(t->arg);
    return NULL;
}

static BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack,
                              void *arg, unsigned prio, TaskHandle_t *out)
{
    (void)name; (void)stack; (void)prio;
    if (fake_task_create_fail) return pdFALSE;
    assert(task_count < 32);
    struct task_stub *t = calloc(1, sizeof(*t));
    assert(t != NULL);
    t->fn = fn;
    t->arg = arg;
    assert(pthread_mutex_init(&t->mu, NULL) == 0);
    assert(pthread_cond_init(&t->cv, NULL) == 0);
    all_tasks[task_count++] = t;
    assert(pthread_create(&t->thread, NULL, task_entry, t) == 0);
    *out = t;
    return pdTRUE;
}

static BaseType_t xTaskNotifyGive(TaskHandle_t handle)
{
    struct task_stub *t = handle;
    assert(t != NULL);
    notify_calls++;
    pthread_mutex_lock(&t->mu);
    if (t->exited) notifications_after_exit = true;
    t->notifications++;
    pthread_cond_broadcast(&t->cv);
    pthread_mutex_unlock(&t->mu);
    return pdPASS;
}

static uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    (void)ticks;
    struct task_stub *t = tls_task;
    assert(t != NULL);
    pthread_mutex_lock(&t->mu);
    uint32_t value = t->notifications;
    if (value != 0 && clear) t->notifications = 0;
    pthread_mutex_unlock(&t->mu);
    return value;
}

static void vTaskDelete(TaskHandle_t handle)
{
    assert(handle == NULL);
    struct task_stub *t = tls_task;
    assert(t != NULL);
    pthread_mutex_lock(&t->mu);
    t->exited = true;
    pthread_cond_broadcast(&t->cv);
    pthread_mutex_unlock(&t->mu);
    pthread_exit(NULL);
}

static void vTaskSuspend(TaskHandle_t handle)
{
    (void)handle;
    fprintf(stderr, "unexpected vTaskSuspend");
    exit(2);
}

struct sem_stub {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    unsigned count;
};

static SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    struct sem_stub *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    assert(pthread_mutex_init(&s->mu, NULL) == 0);
    assert(pthread_cond_init(&s->cv, NULL) == 0);
    return s;
}

static SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage)
{
    static struct sem_stub static_sem;
    static bool ready;
    (void)storage;
    if (!ready) {
        assert(pthread_mutex_init(&static_sem.mu, NULL) == 0);
        assert(pthread_cond_init(&static_sem.cv, NULL) == 0);
        ready = true;
    } else {
        pthread_mutex_lock(&static_sem.mu);
        assert(static_sem.count == 0);
        pthread_mutex_unlock(&static_sem.mu);
    }
    return &static_sem;
}

static void vSemaphoreDelete(SemaphoreHandle_t handle)
{
    struct sem_stub *s = handle;
    assert(s != NULL);
    pthread_mutex_lock(&s->mu);
    assert(s->count == 0);
    pthread_mutex_unlock(&s->mu);
    pthread_cond_destroy(&s->cv);
    pthread_mutex_destroy(&s->mu);
    free(s);
}

static BaseType_t xSemaphoreGive(SemaphoreHandle_t handle)
{
    struct sem_stub *s = handle;
    assert(s != NULL);
    pthread_mutex_lock(&s->mu);
    s->count = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    return pdTRUE;
}

static BaseType_t xSemaphoreTake(SemaphoreHandle_t handle, TickType_t ticks)
{
    struct sem_stub *s = handle;
    if (!s) return pdFALSE;
    pthread_mutex_lock(&s->mu);
    if (s->count == 0 && ticks > 0) {
        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += ticks / 1000;
        deadline.tv_nsec += (long)(ticks % 1000) * 1000000L;
        if (deadline.tv_nsec >= 1000000000L) {
            deadline.tv_sec++;
            deadline.tv_nsec -= 1000000000L;
        }
        while (s->count == 0) {
            int rc = pthread_cond_timedwait(&s->cv, &s->mu, &deadline);
            if (rc == ETIMEDOUT) break;
        }
    }
    BaseType_t got = pdFALSE;
    if (s->count != 0) {
        s->count = 0;
        got = pdTRUE;
    }
    pthread_mutex_unlock(&s->mu);
    return got;
}

static pthread_mutex_t usb_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t usb_cv = PTHREAD_COND_INITIALIZER;
static bool usb_installed;
static int install_calls, uninstall_calls, unblock_calls, free_all_calls;
static int active_handlers, handle_calls;
static esp_err_t free_all_rc[8];
static int free_all_len, free_all_pos;
static esp_err_t uninstall_rc[8];
static int uninstall_len, uninstall_pos;
static bool fake_ignore_unblock, fake_release_stuck;
static unsigned unblock_gen;
struct fake_event { uint32_t flags; esp_err_t rc; };
static struct fake_event event_script[16];
static int event_len, event_pos;

static esp_err_t usb_host_install(const usb_host_config_t *cfg)
{
    (void)cfg;
    pthread_mutex_lock(&usb_mu);
    install_calls++;
    esp_err_t rc = usb_installed ? ESP_ERR_INVALID_STATE : ESP_OK;
    if (rc == ESP_OK) usb_installed = true;
    pthread_mutex_unlock(&usb_mu);
    return rc;
}

static esp_err_t usb_host_uninstall(void)
{
    pthread_mutex_lock(&usb_mu);
    uninstall_calls++;
    assert(active_handlers == 0);
    esp_err_t rc = ESP_OK;
    if (uninstall_pos < uninstall_len) rc = uninstall_rc[uninstall_pos++];
    if (rc == ESP_OK) usb_installed = false;
    pthread_mutex_unlock(&usb_mu);
    return rc;
}

static esp_err_t usb_host_lib_unblock(void)
{
    pthread_mutex_lock(&usb_mu);
    unblock_calls++;
    unblock_gen++;
    pthread_cond_broadcast(&usb_cv);
    pthread_mutex_unlock(&usb_mu);
    return ESP_OK;
}

static esp_err_t usb_host_device_free_all(void)
{
    pthread_mutex_lock(&usb_mu);
    free_all_calls++;
    esp_err_t rc = ESP_OK;
    if (free_all_pos < free_all_len) rc = free_all_rc[free_all_pos++];
    pthread_cond_broadcast(&usb_cv);
    pthread_mutex_unlock(&usb_mu);
    return rc;
}

static esp_err_t usb_host_lib_handle_events(TickType_t ticks, uint32_t *flags)
{
    pthread_mutex_lock(&usb_mu);
    active_handlers++;
    handle_calls++;
    pthread_cond_broadcast(&usb_cv);
    if (event_pos < event_len) {
        struct fake_event ev = event_script[event_pos++];
        *flags = ev.flags;
        active_handlers--;
        pthread_cond_broadcast(&usb_cv);
        pthread_mutex_unlock(&usb_mu);
        return ev.rc;
    }
    if (fake_ignore_unblock) {
        while (!fake_release_stuck) pthread_cond_wait(&usb_cv, &usb_mu);
    } else {
        unsigned seen = unblock_gen;
        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += ticks / 1000;
        deadline.tv_nsec += (long)(ticks % 1000) * 1000000L;
        if (deadline.tv_nsec >= 1000000000L) {
            deadline.tv_sec++;
            deadline.tv_nsec -= 1000000000L;
        }
        while (unblock_gen == seen) {
            int rc = pthread_cond_timedwait(&usb_cv, &usb_mu, &deadline);
            if (rc == ETIMEDOUT) break;
        }
    }
    *flags = 0;
    active_handlers--;
    pthread_cond_broadcast(&usb_cv);
    pthread_mutex_unlock(&usb_mu);
    return ESP_ERR_TIMEOUT;
}

static TaskHandle_t usb_host_task = NULL;
static StaticSemaphore_t usb_host_stopped_storage;
static SemaphoreHandle_t usb_host_stopped = NULL;
static bool usb_host_installed = false;
static bool usb_host_stop_requested = false;

/* PRODUCTION */

static void reset_state(void)
{
    for (int i = 0; i < task_count; i++) {
        struct task_stub *t = all_tasks[i];
        assert(t != NULL);
        pthread_mutex_lock(&t->mu);
        while (!t->started) pthread_cond_wait(&t->cv, &t->mu);
        if (!t->exited) {
            pthread_mutex_unlock(&t->mu);
            assert(pthread_join(t->thread, NULL) == 0);
            pthread_mutex_lock(&t->mu);
        } else {
            pthread_mutex_unlock(&t->mu);
            assert(pthread_join(t->thread, NULL) == 0);
            pthread_mutex_lock(&t->mu);
        }
        pthread_mutex_unlock(&t->mu);
        pthread_cond_destroy(&t->cv);
        pthread_mutex_destroy(&t->mu);
        free(t);
        all_tasks[i] = NULL;
    }
    task_count = 0;
    pthread_mutex_lock(&usb_mu);
    assert(!usb_installed);
    assert(active_handlers == 0);
    install_calls = uninstall_calls = unblock_calls = free_all_calls = 0;
    handle_calls = 0;
    free_all_len = free_all_pos = 0;
    uninstall_len = uninstall_pos = 0;
    fake_ignore_unblock = fake_release_stuck = false;
    unblock_gen = 0;
    event_len = event_pos = 0;
    pthread_mutex_unlock(&usb_mu);
    error_logs = warning_logs = info_logs = 0;
    notifications_after_exit = false;
    notify_calls = 0;
    fake_task_create_fail = false;
    assert(usb_host_task == NULL);
    assert(usb_host_stopped == NULL);
    assert(!usb_host_installed);
    assert(!usb_host_stop_requested);
}

static void wait_until(int *counter, int target)
{
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 2;
    pthread_mutex_lock(&usb_mu);
    while (*counter < target) {
        int rc = pthread_cond_timedwait(&usb_cv, &usb_mu, &deadline);
        assert(rc != ETIMEDOUT);
    }
    pthread_mutex_unlock(&usb_mu);
}

static void wait_task_exited(TaskHandle_t handle)
{
    struct task_stub *t = handle;
    assert(t != NULL);
    pthread_mutex_lock(&t->mu);
    while (!t->exited) pthread_cond_wait(&t->cv, &t->mu);
    pthread_mutex_unlock(&t->mu);
}

static void test_free_all_errors_and_stop(void)
{
    reset_state();
    pthread_mutex_lock(&usb_mu);
    free_all_rc[0] = ESP_ERR_NOT_FINISHED;
    free_all_rc[1] = ESP_ERR_INVALID_STATE;
    free_all_len = 2;
    event_script[0].rc = ESP_ERR_INVALID_STATE;
    event_script[0].flags = 0;
    event_script[1].rc = ESP_OK;
    event_script[1].flags = USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS;
    event_script[2].rc = ESP_OK;
    event_script[2].flags = USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS | USB_HOST_LIB_EVENT_FLAGS_ALL_FREE;
    event_len = 3;
    pthread_mutex_unlock(&usb_mu);
    assert(bsp_usb_host_start(0, false) == ESP_OK);
    int *free_counter = &free_all_calls;
    wait_until(free_counter, 2);
    assert(info_logs >= 1);
    assert(error_logs == 2);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(free_all_calls == 2);
    assert(uninstall_calls == 1);
    assert(!usb_installed);
    assert(active_handlers == 0);
    assert(usb_host_task == NULL);
    assert(usb_host_stopped == NULL);
    assert(!usb_host_stop_requested);
    assert(!notifications_after_exit);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(uninstall_calls == 1);
    reset_state();
}

static void test_start_task_failure_cleans_up(void)
{
    reset_state();
    fake_task_create_fail = true;
    assert(bsp_usb_host_start(0, false) == ESP_ERR_NO_MEM);
    assert(install_calls == 1);
    assert(uninstall_calls == 1);
    assert(!usb_installed);
    assert(usb_host_task == NULL);
    assert(usb_host_stopped == NULL);
    assert(!usb_host_stop_requested);
    reset_state();

    fake_task_create_fail = true;
    pthread_mutex_lock(&usb_mu);
    uninstall_rc[0] = ESP_ERR_INVALID_STATE;
    uninstall_len = 1;
    pthread_mutex_unlock(&usb_mu);
    assert(bsp_usb_host_start(0, false) == ESP_ERR_INVALID_STATE);
    assert(uninstall_calls == 1);
    assert(usb_installed);
    assert(usb_host_task == NULL);
    assert(usb_host_stopped == NULL);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(uninstall_calls == 2);
    assert(!usb_installed);
    reset_state();
}

static void test_stop_waits_and_is_idempotent(void)
{
    reset_state();
    assert(bsp_usb_host_start(0, false) == ESP_OK);
    assert(usb_host_task != NULL);
    assert(usb_host_stopped != NULL);
    wait_until(&handle_calls, 1);
    assert(active_handlers == 1);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(unblock_calls >= 1);
    assert(uninstall_calls == 1);
    assert(!usb_installed);
    assert(active_handlers == 0);
    assert(usb_host_task == NULL);
    assert(usb_host_stopped == NULL);
    assert(!usb_host_stop_requested);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(uninstall_calls == 1);
    assert(!notifications_after_exit);
    reset_state();
}

static void test_stop_timeout_then_retry(void)
{
    reset_state();
    fake_ignore_unblock = true;
    assert(bsp_usb_host_start(0, false) == ESP_OK);
    wait_until(&handle_calls, 1);
    assert(bsp_usb_host_stop() == ESP_ERR_TIMEOUT);
    assert(uninstall_calls == 0);
    assert(usb_installed);
    assert(usb_host_task != NULL);
    assert(usb_host_stopped != NULL);
    assert(usb_host_stop_requested);
    assert(notify_calls == 1);
    pthread_mutex_lock(&usb_mu);
    fake_release_stuck = true;
    pthread_cond_broadcast(&usb_cv);
    pthread_mutex_unlock(&usb_mu);
    wait_task_exited(usb_host_task);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(notify_calls == 1);
    assert(!notifications_after_exit);
    assert(uninstall_calls == 1);
    assert(!usb_installed);
    assert(usb_host_task == NULL);
    assert(usb_host_stopped == NULL);
    assert(!usb_host_stop_requested);
    reset_state();
}

static void test_uninstall_failure_retry(void)
{
    reset_state();
    pthread_mutex_lock(&usb_mu);
    uninstall_rc[0] = ESP_ERR_INVALID_STATE;
    uninstall_len = 1;
    pthread_mutex_unlock(&usb_mu);
    assert(bsp_usb_host_start(0, false) == ESP_OK);
    assert(bsp_usb_host_stop() == ESP_ERR_INVALID_STATE);
    assert(uninstall_calls == 1);
    assert(usb_installed);
    assert(usb_host_task == NULL);
    assert(usb_host_stopped == NULL);
    assert(!usb_host_stop_requested);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(uninstall_calls == 2);
    assert(!usb_installed);
    assert(bsp_usb_host_stop() == ESP_OK);
    assert(uninstall_calls == 2);
    reset_state();
}

int main(void)
{
    test_free_all_errors_and_stop();
    puts("case 1 ok");
    test_start_task_failure_cleans_up();
    puts("case 2 ok");
    test_stop_waits_and_is_idempotent();
    puts("case 3 ok");
    test_stop_timeout_then_retry();
    puts("case 4 ok");
    test_uninstall_failure_retry();
    puts("case 5 ok");
    return 0;
}
"""

production = "\n\n".join(function(name) for name in (
    "usb_lib_task", "bsp_usb_host_start", "bsp_usb_host_stop"
))
c_source = C_SOURCE.replace("/* PRODUCTION */", production)

with tempfile.TemporaryDirectory() as td:
    tmp = Path(td)
    (tmp / "sdkconfig.h").write_text("#define CONFIG_BSP_ERROR_CHECK 0\n")
    (tmp / "esp_check.h").write_text(ESP_CHECK_STUB)
    (tmp / "test.c").write_text(c_source)
    test_bin = tmp / "test_usb_host"
    command = [
        "cc", "-std=c11", "-pthread", "-fsanitize=address,undefined", "-g", "-O1",
        "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-parameter",
        "-Wno-unused-but-set-variable", "-I", str(tmp),
        "-I", str(root / "components/esp32_p4_wifi6_touch_lcd_7b/priv_include"),
        str(tmp / "test.c"), "-o", str(test_bin),
    ]
    subprocess.run(command, check=True)
    subprocess.run([str(test_bin)], check=True)
print("PASS USB host task cleanup and stop retry")
