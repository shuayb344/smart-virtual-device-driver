/* SPDX-License-Identifier: GPL-2.0 */
/*
 * mini_ioctl.h - Shared IOCTL definitions for Smart Virtual Device Driver (SVD)
 *
 * Usable by both kernel-space driver code and user-space test applications.
 */

#ifndef MINI_IOCTL_H
#define MINI_IOCTL_H

#include <linux/ioctl.h>
#include <linux/types.h>

/* Shared device usage statistics structure */
struct mini_device_stats {
	__u64 total_reads;
	__u64 total_writes;
	__u64 bytes_read;
	__u64 bytes_written;
};

/* Unique IOCTL magic number for the mini virtual device */
#define MINI_IOCTL_MAGIC 'M'

/* Clear the device buffer, reset valid length, and reset file offset */
#define MINI_IOCTL_CLEAR        _IO(MINI_IOCTL_MAGIC, 0)

/* Retrieve current valid data size (in bytes) in the device buffer */
#define MINI_IOCTL_GET_SIZE     _IOR(MINI_IOCTL_MAGIC, 1, __u32)

/* Retrieve total buffer capacity (in bytes) of the device */
#define MINI_IOCTL_GET_CAPACITY _IOR(MINI_IOCTL_MAGIC, 2, __u32)

/* Retrieve device usage statistics */
#define MINI_IOCTL_GET_STATS    _IOR(MINI_IOCTL_MAGIC, 3, struct mini_device_stats)

#endif /* MINI_IOCTL_H */
