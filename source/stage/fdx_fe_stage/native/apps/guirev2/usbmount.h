#ifndef GUIREV2_USBMOUNT_H
#define GUIREV2_USBMOUNT_H

/* REV3.9: the GhostLdr USB mechanism, ported from
 * ghostldr-v0.6.3/ghostldr/native/ext/src/approot.c (docs/usb.md, "How the
 * console reaches the drive").
 *
 * SWRR's sandbox has no /mnt and sees no USB drive by itself -- which is
 * exactly what REV3.8 measured (every /mnt/usbN root -1 with a stick in).
 * The PS5's own USB storage service (ShellCore AutoMounter) can mount a
 * drive's folder INTO the sandbox; libSceUsbStorage is its client:
 *   - the public sceUsbStorageRequestMap is refused for SWRR (0x80F40014);
 *   - the unexported _sceUsbStorageRequestMap2(id, dir, mount_point) is
 *     honoured (AutoMounter logs it as skipParamSfoCheck) and nullfs-mounts
 *     the drive's dir at mount_point in the caller's sandbox.
 *   - RequestMap2 sits 0xA0 (or 0x90) bytes before RequestMap. The code is
 *     execute-only, so the only check is the module's unwind table
 *     (eh_frame_hdr): a function must START exactly there and end before
 *     RequestMap. Nothing is called on a guess.
 *   - GetDeviceList first (0x80F40009 until Init), then Init ONCE per
 *     process; never Term (it would drop the mount).
 *
 * GhostLdr validated its mechanism on FW 13.60, and LUAp0rt v4
 * mounted successfully on FW 7.61 using /ghostldr_usb. For v5 the
 * renamed /luaport_usb mount path still needs validation. The
 * unwind-table check is the safety net, and every step logs a "USB:" line. */

#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"

/* Load libSceUsbStorage, resolve its calls, locate RequestMap2 through the
 * unwind table. 0 on success, -1 (logged) otherwise. Safe to call twice. */
int usbmount_init(void *G, void *D);

/* List the drives (opening the session once if needed) and mount the first
 * drive's root at mount_point inside the sandbox, verified by opening it as
 * a directory. 0 on success, -1 (logged) otherwise. */
int usbmount_mount(void *G, void *D, const char *mount_point);

/* The mount point when a drive is mounted, else NULL. */
const char *usbmount_point(void);

/* On-screen status: last startup mount stage and underlying PS5 error code.
 * Safe, allocation-free, and used only when the diagnostics overlay is open. */
const char *usbmount_diagnostic(void);
s32 usbmount_diagnostic_rc(void);
int usbmount_diagnostic_drives(void);

/* Optional test read from /luaport_usb/roms/usb_test.txt; returns 1 on
 * positive read, 0 when absent/unmounted, -1 on read failure. */
int usbmount_read_probe(void *G, void *D);

#endif
