.syntax unified
.arm
.text
.global fpl_usb_worker_entry
fpl_usb_worker_entry:
 /* Normalize OS-provided SP before entering compiler-generated C. */
 bic sp,sp,#7
 b fpl_usb_lifecycle_worker
