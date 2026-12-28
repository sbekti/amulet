# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Compile the real console writer against controlled USB/UART transports."""
import os
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]

class ConsoleWrite(unittest.TestCase):
    def run_writer(self, uart, scenario):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            headers = {
                'esp_err.h': 'typedef int esp_err_t;\n#define ESP_OK 0\n',
                'sdkconfig.h': f'#define CONFIG_MUSE_CONSOLE_UART {int(uart)}\n#define CONFIG_PM_LIGHT_SLEEP_CALLBACKS 0\n#define CONFIG_ESP_CONSOLE_UART_NUM 0\n',
                'freertos/FreeRTOS.h': '#define portMAX_DELAY 0xffffffffu\n#define pdMS_TO_TICKS(x) (x)\n',
                'driver/usb_serial_jtag.h': '''typedef struct {int rx_buffer_size;} usb_serial_jtag_driver_config_t;
#define USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT() ((usb_serial_jtag_driver_config_t){0})
int usb_serial_jtag_driver_install(const usb_serial_jtag_driver_config_t *);
int usb_serial_jtag_read_bytes(void *, unsigned, unsigned);
int usb_serial_jtag_write_bytes(const void *, unsigned, unsigned);
int usb_serial_jtag_is_connected(void);
''',
                'driver/uart.h': '''int uart_driver_install(int, unsigned, int, int, void *, int);
int uart_read_bytes(int, void *, unsigned, unsigned);
int uart_write_bytes(int, const void *, unsigned);
''',
                'driver/usb_serial_jtag_vfs.h': 'void usb_serial_jtag_vfs_use_driver(void);\n',
                'driver/uart_vfs.h': 'void uart_vfs_dev_use_driver(int);\n',
            }
            for name, text in headers.items():
                f = p / name; f.parent.mkdir(parents=True, exist_ok=True); f.write_text(text)
            harness = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "muse_console.h"
#include "driver/usb_serial_jtag.h"
static unsigned calls, bytes, maxwait, maxchunk;
static int scenario;
static unsigned char captured[400];
int usb_serial_jtag_driver_install(const usb_serial_jtag_driver_config_t *c) {(void)c;return 0;}
void usb_serial_jtag_vfs_use_driver(void) {}
int usb_serial_jtag_read_bytes(void *p,unsigned n,unsigned t) {(void)p;(void)n;(void)t;return 0;}
int usb_serial_jtag_is_connected(void) {return 1;}
static int write_fake(const void *p,unsigned n,unsigned t) {
    calls++; if(t>maxwait)maxwait=t; if(n>maxchunk)maxchunk=n;
    if(scenario==1)return 0;
    if(scenario==2 && n>7)n=7;
    if(scenario==6 && n>256)return 0;
    if(scenario==3)return -1;
    if(scenario==4)return (int)n+1;
    memcpy(captured+bytes,p,n);bytes+=n;return (int)n;
}
int usb_serial_jtag_write_bytes(const void *p,unsigned n,unsigned t) {return write_fake(p,n,t);}
int uart_driver_install(int p,unsigned n,int a,int b,void *q,int f) {(void)p;(void)n;(void)a;(void)b;(void)q;(void)f;return 0;}
int uart_read_bytes(int p,void *b,unsigned n,unsigned t) {(void)p;(void)b;(void)n;(void)t;return 0;}
int uart_write_bytes(int p,const void *b,unsigned n) {(void)p;return write_fake(b,n,0);}
void uart_vfs_dev_use_driver(int p) {(void)p;}
int main(int argc,char **argv) {
    (void)argc;scenario=atoi(argv[1]);unsigned char input[300];
    for(unsigned i=0;i<sizeof(input);i++)input[i]=(unsigned char)i;
    bool ok=muse_console_write(input,scenario==5?0:(scenario==6?sizeof(input):193));
    printf("%d %u %u %u %u %d\n",ok,calls,bytes,maxwait,maxchunk,memcmp(input,captured,bytes)==0);
}
'''
            (p / 'harness.c').write_text(harness)
            command = [*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(p), '-I', str(ROOT / 'components/muse'), str(ROOT / 'components/muse/muse_console.c'), str(p/'harness.c'), '-o', str(p/'run')]
            built = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            r=subprocess.run([str(p/'run'),str(scenario)],check=True,capture_output=True,text=True,timeout=2)
            return list(map(int,r.stdout.split()))

    def test_usb_complete_and_bounded(self):
        self.assertEqual(self.run_writer(False,0),[1,1,193,200,193,1])
    def test_usb_stall_aborts(self):
        self.assertEqual(self.run_writer(False,1),[0,1,0,200,193,1])
    def test_usb_partial_write_aborts_instead_of_splitting_a_line(self):
        r=self.run_writer(False,2);self.assertEqual(r[0],0);self.assertEqual(r[1],1);self.assertEqual(r[2],7);self.assertEqual(r[5],1)
    def test_usb_oversized_buffer_fails(self):
        self.assertEqual(self.run_writer(False,6)[0],0)
    def test_usb_driver_error(self):
        self.assertEqual(self.run_writer(False,3)[0],0)
    def test_usb_invalid_count(self):
        self.assertEqual(self.run_writer(False,4)[0],0)
    def test_usb_empty(self):
        self.assertEqual(self.run_writer(False,5),[1,0,0,0,0,1])
    def test_uart_complete(self):
        self.assertEqual(self.run_writer(True,0),[1,1,193,0,193,1])
    def test_uart_short_write_is_failure(self):
        self.assertEqual(self.run_writer(True,2)[0],0)
    def test_uart_driver_error(self):
        self.assertEqual(self.run_writer(True,3)[0],0)

class Snapshot(unittest.TestCase):
    """The charm's capture, for USB on LVGL's task and for other tasks."""
    def run_snapshot(self, scenario, failure=0):
        source = (ROOT / 'components/muse/muse_ui.c').read_text()
        start = source.index('/* The screen as the glass shows it, drawn once')
        end = source.index('#else', start)
        send = source.index('static bool send_snapshot(', end)
        tick = source.index('    if (s_snapshot) {')
        harness = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define LV_USE_SNAPSHOT 1
enum { LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO = 0, LV_OPA_COVER = 255 };
typedef int lv_obj_t;
typedef struct {int x1,y1,x2,y2;} lv_area_t;
typedef struct {struct {unsigned w,h,stride;} header; unsigned char *data;} lv_draw_buf_t;
static struct {int width,height;} board={150,2}, *muse_board=&board;
static lv_obj_t screen=255, top, sys;
static lv_obj_t *lv_screen_active(void) {return &screen;}
static lv_obj_t *lv_layer_top(void) {return &top;}
static lv_obj_t *lv_layer_sys(void) {return &sys;}
static void lv_obj_update_layout(lv_obj_t *o) {(void)o;}
static int lv_obj_get_style_bg_opa(lv_obj_t *o,int part) {(void)part;return *o;}
static bool private_page, no_memory, stopped;
static bool muse_lvgl_hold_stopped(void) {return stopped;}
static bool muse_settings_private_screen(void) {return private_page;}
static int failure, writes, ended, drawn, painted, cleared, buffers;
static bool s_snapshot, usb;
static int locks;
static void muse_app_view_lock(void) {locks++;}
static void muse_app_view_unlock(void) {locks--;}
static lv_draw_buf_t *lv_draw_buf_create(int w,int h,int cf,int stride) {
    (void)cf;(void)stride;
    if(no_memory)return NULL;
    lv_draw_buf_t *b=malloc(sizeof(*b));
    *b=(lv_draw_buf_t){{w,h,2*w},calloc(h,2*w)};
    buffers++;
    return b;
}
static void lv_draw_buf_destroy(lv_draw_buf_t *b) {free(b->data);free(b);buffers--;}
static void lv_draw_buf_clear(lv_draw_buf_t *b,const lv_area_t *a) {(void)b;(void)a;cleared++;}
static void muse_charm_draw(lv_obj_t *const *o,int n,lv_draw_buf_t *b,const lv_area_t *a) {
    if(locks!=!usb||n!=3||o[0]!=&screen||o[1]!=&top||o[2]!=&sys||a->x2!=149||a->y2!=1)exit(2);
    memset(b->data,1,600);drawn++;
}
static void paint_over(uint8_t *p,uint32_t stride,const lv_area_t *a,bool swapped,bool keep) {
    if(!p[0]||stride!=300||a->x2!=149||swapped||keep)exit(3);
    painted++;
}
static int mbedtls_base64_encode(unsigned char *b,size_t cap,size_t *out,const unsigned char *p,size_t n) {
    (void)p;(void)n;(void)cap;*out=4;memcpy(b,"AAAA",4);return 0;
}
static bool muse_console_write(const void *p,size_t n) {
    (void)n;writes++;if(writes==failure)return false;
    if(!memcmp(p,"SNAP END",8))ended++;
    return true;
}
"""
        # Execute the actual UI functions, isolating unrelated UI/LVGL machinery.
        harness += source[start:end] + source[send:source.index('\n#endif', send)]
        harness += '\nstatic void tick(void) {\n' + source[tick:source.index('    image_sync();', tick)] + '}\n'
        harness += r"""
int main(int argc,char **argv) {
    (void)argc;
    char *what=argv[1];
    failure=atoi(argv[2]);
    private_page=!!strstr(what,"private");
    no_memory=!!strstr(what,"memory");
    stopped=!!strstr(what,"stopped");
    if(strstr(what,"clear"))screen=0;
    if(strstr(what,"usb")) {
        s_snapshot=usb=true;   /* LVGL's own task needs no lock */
        tick();
        printf("%d %d %d\n",writes,buffers,ended);
        return 0;
    }
    lv_draw_buf_t *b=muse_ui_capture();
    printf("%d %d %d %d\n",b!=NULL,drawn,painted,cleared);
    if(b)lv_draw_buf_destroy(b);
    return buffers||locks;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);(p/'test.c').write_text(harness)
            built=subprocess.run([*shlex.split(os.environ.get('CC','cc')),'-std=c11','-Wall','-Wextra','-Werror',*sanitizer_flags(),str(p/'test.c'),'-o',str(p/'run')],capture_output=True,text=True)
            self.assertEqual(built.returncode,0,built.stderr)
            r=subprocess.run([str(p/'run'),scenario,str(failure)],text=True,capture_output=True,timeout=5)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
            return list(map(int,r.stdout.split()))

    def test_another_task_draws_under_the_lock(self):
        self.assertEqual(self.run_snapshot('task'), [1, 1, 1, 0])
    def test_unopaque_screen_is_cleared_first(self):
        self.assertEqual(self.run_snapshot('task clear'), [1, 1, 1, 1])
    def test_private_page_is_refused(self):
        self.assertEqual(self.run_snapshot('task private'), [0, 0, 0, 0])
        self.assertEqual(self.run_snapshot('usb private'), [0, 0, 0])
    def test_what_covers_lvgl_is_refused(self):
        self.assertEqual(self.run_snapshot('task stopped'), [0, 0, 0, 0])
    def test_no_memory(self):
        self.assertEqual(self.run_snapshot('task memory'), [0, 0, 0, 0])
        self.assertEqual(self.run_snapshot('usb memory'), [0, 0, 0])

    def test_complete_snapshot_frees_buffer_and_ends(self):
        self.assertEqual(self.run_snapshot('usb'),[8,0,1])
    def test_header_failure_frees_buffer_and_aborts(self):
        self.assertEqual(self.run_snapshot('usb',1),[1,0,0])
    def test_mid_frame_failure_stops_writes_and_frees_buffer(self):
        self.assertEqual(self.run_snapshot('usb',3),[3,0,0])
    def test_end_failure_still_frees_buffer(self):
        self.assertEqual(self.run_snapshot('usb',8),[8,0,0])

if __name__=='__main__':unittest.main()
