// SPDX-License-Identifier: GPL-2.0
/*
 * mini_driver.c - Smart Virtual Device Driver (SVD)
 *
 * Phase 1: Initial Linux Kernel Module skeleton.
 * This module simply logs messages when loaded into and unloaded from
 * the Linux kernel.
 */

#include <linux/init.h>    /* Macros used to mark init/exit functions (__init, __exit) */
#include <linux/kernel.h>  /* Core kernel helpers and logging (pr_info, KERN_INFO) */
#include <linux/module.h>  /* Core header for loading LKMs into the kernel */

/*
 * Module initialization function.
 * Called automatically when the module is loaded (e.g., via insmod/modprobe).
 * Returns 0 on success, or a negative error code on failure.
 */
static int __init mini_driver_init(void)
{
	pr_info("mini_driver: Smart Virtual Device Driver loaded\n");
	return 0;
}

/*
 * Module cleanup (exit) function.
 * Called automatically when the module is unloaded (e.g., via rmmod).
 */
static void __exit mini_driver_exit(void)
{
	pr_info("mini_driver: Smart Virtual Device Driver unloaded\n");
}

/* Register initialization and cleanup functions with the kernel */
module_init(mini_driver_init);
module_exit(mini_driver_exit);

/* Module metadata */
MODULE_LICENSE("GPL");
MODULE_AUTHOR("SVD Project Team");
MODULE_DESCRIPTION("Smart Virtual Device Driver (SVD) - Phase 1 Skeleton");
MODULE_VERSION("0.1");
