#include <pspsdk.h>
#include <pspkernel.h>
#include <pspctrl.h>
#include <string.h>
#include <systemctrl.h>

PSP_MODULE_INFO("padbridge", PSP_MODULE_KERNEL, 1, 0);

static volatile SceCtrlData ext;
static volatile int ext_valid = 0;
static int (*orig_read)(SceCtrlData *, int);

typedef enum { PAD_NONE, PAD_DS3, PAD_X360, PAD_XONE } pad_type_t;
static pad_type_t pad_type = PAD_NONE;

/* DS3 input report (49 bytes) -> PSP buttons */
static void map_ds3(const unsigned char *r) {
    unsigned int b = 0;
    if (r[2] & 0x01) b |= PSP_CTRL_SELECT;
    if (r[2] & 0x08) b |= PSP_CTRL_START;
    if (r[2] & 0x10) b |= PSP_CTRL_UP;
    if (r[2] & 0x20) b |= PSP_CTRL_RIGHT;
    if (r[2] & 0x40) b |= PSP_CTRL_DOWN;
    if (r[2] & 0x80) b |= PSP_CTRL_LEFT;
    if (r[3] & 0x04) b |= PSP_CTRL_LTRIGGER;
    if (r[3] & 0x08) b |= PSP_CTRL_RTRIGGER;
    if (r[3] & 0x10) b |= PSP_CTRL_TRIANGLE;
    if (r[3] & 0x20) b |= PSP_CTRL_CIRCLE;
    if (r[3] & 0x40) b |= PSP_CTRL_CROSS;
    if (r[3] & 0x80) b |= PSP_CTRL_SQUARE;
    ext.Buttons = b;
    ext.Lx = r[6];
    ext.Ly = r[7];
    ext_valid = 1;
}

static unsigned char axis_x(int v) { return (unsigned char)(128 + (v >> 8)); }
static unsigned char axis_y(int v) { return (unsigned char)(127 - (v >> 8)); }
static int rd16(const unsigned char *p) { return (short)(p[0] | (p[1] << 8)); }

static void ds3_fill(unsigned char *d, unsigned int b2, unsigned int b3, int lx, int ly, int rx, int ry) {
    memset(d, 0, 49);
    d[0] = 0x01;
    d[2] = (unsigned char)b2;
    d[3] = (unsigned char)b3;
    d[6] = axis_x(lx);
    d[7] = axis_y(ly);
    d[8] = axis_x(rx);
    d[9] = axis_y(ry);
}

/* Xbox 360 wired: 20-byte report (type 0x00, length 0x14) */
static int x360_to_ds3(const unsigned char *x, unsigned char *d) {
    if (x[0] != 0x00 || x[1] != 0x14) return 0;
    unsigned int b2 = 0, b3 = 0;
    if (x[2] & 0x01) b2 |= 0x10;
    if (x[2] & 0x02) b2 |= 0x40;
    if (x[2] & 0x04) b2 |= 0x80;
    if (x[2] & 0x08) b2 |= 0x20;
    if (x[2] & 0x10) b2 |= 0x08;
    if (x[2] & 0x20) b2 |= 0x01;
    if (x[2] & 0x40) b2 |= 0x02;
    if (x[2] & 0x80) b2 |= 0x04;
    if (x[3] & 0x01) b3 |= 0x04;
    if (x[3] & 0x02) b3 |= 0x08;
    if (x[3] & 0x10) b3 |= 0x40;
    if (x[3] & 0x20) b3 |= 0x20;
    if (x[3] & 0x40) b3 |= 0x80;
    if (x[3] & 0x80) b3 |= 0x10;
    if (x[4] > 0x80) b3 |= 0x01;
    if (x[5] > 0x80) b3 |= 0x02;
    ds3_fill(d, b2, b3, rd16(x + 6), rd16(x + 8), rd16(x + 10), rd16(x + 12));
    return 1;
}

/* Xbox One wired: report type 0x20 (offsets from memory, verify with a dump) */
static int xone_to_ds3(const unsigned char *x, unsigned char *d) {
    if (x[0] != 0x20) return 0;
    unsigned int b2 = 0, b3 = 0;
    if (x[4] & 0x04) b2 |= 0x08;
    if (x[4] & 0x08) b2 |= 0x01;
    if (x[4] & 0x10) b3 |= 0x40;
    if (x[4] & 0x20) b3 |= 0x20;
    if (x[4] & 0x40) b3 |= 0x80;
    if (x[4] & 0x80) b3 |= 0x10;
    if (x[5] & 0x01) b2 |= 0x10;
    if (x[5] & 0x02) b2 |= 0x40;
    if (x[5] & 0x04) b2 |= 0x80;
    if (x[5] & 0x08) b2 |= 0x20;
    if (x[5] & 0x10) b3 |= 0x04;
    if (x[5] & 0x20) b3 |= 0x08;
    if (x[5] & 0x40) b2 |= 0x02;
    if (x[5] & 0x80) b2 |= 0x04;
    if ((x[6] | (x[7] << 8)) > 512) b3 |= 0x01;
    if ((x[8] | (x[9] << 8)) > 512) b3 |= 0x02;
    ds3_fill(d, b2, b3, rd16(x + 10), rd16(x + 12), rd16(x + 14), rd16(x + 16));
    return 1;
}

/* Call for every report read from the pad */
static void __attribute__((unused)) feed_pad(const unsigned char *r) {
    unsigned char ds3[49];
    switch (pad_type) {
    case PAD_DS3:  map_ds3(r); break;
    case PAD_X360: if (x360_to_ds3(r, ds3)) map_ds3(ds3); break;
    case PAD_XONE: if (xone_to_ds3(r, ds3)) map_ds3(ds3); break;
    default: break;
    }
}

static int hook_read(SceCtrlData *pad, int count) {
    int ret = orig_read(pad, count);
    if (ret > 0 && ext_valid) {
        u32 k1 = pspSdkSetK1(0);
        for (int i = 0; i < ret; i++) {
            pad[i].Buttons |= ext.Buttons;
            if (ext.Lx < 100 || ext.Lx > 156 || ext.Ly < 100 || ext.Ly > 156) {
                pad[i].Lx = ext.Lx;
                pad[i].Ly = ext.Ly;
            }
        }
        pspSdkSetK1(k1);
    }
    return ret;
}

static int usb_thread(SceSize args, void *argp) {
    unsigned char report[64];
    (void)args; (void)argp; (void)report;
    /* TODO: USB host transport goes here.
       1. Bring up the USB port in host mode.
       2. Enumerate and pick the type:
          - VID 0x045E, vendor class 0xFF / subclass 0x5D -> pad_type = PAD_X360
          - VID 0x045E, Xbox One PIDs (0x02D1, 0x02DD, 0x02EA) -> pad_type = PAD_XONE,
            first send init packet 05 20 00 01 00 to the OUT endpoint
          - VID 0x054C, PID 0x0268 -> pad_type = PAD_DS3, first send feature report 0xF4
       3. Loop: read the interrupt-IN report into `report`, then feed_pad(report). */
    while (1) sceKernelDelayThread(1000000);
    return 0;
}

int module_start(SceSize args, void *argp) {
    u32 addr = sctrlHENFindFunction("sceController_Service", "sceCtrl", 0x1F803938);
    if (addr) {
        orig_read = (void *)addr;
        sctrlHENPatchSyscall((void *)addr, (void *)hook_read);
        sceKernelDcacheWritebackAll();
        sceKernelIcacheClearAll();
    }
    int th = sceKernelCreateThread("padbridge_usb", usb_thread, 0x20, 0x4000, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
    return 0;
}

int module_stop(SceSize args, void *argp) { return 0; }
