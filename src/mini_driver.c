// SPDX-License-Identifier: GPL-2.0
/*
 * mini_driver.c - Smart Virtual Device Driver (SVD)
 *
 * Phase 7: Mutex Synchronization.
 * Protects shared device state (device_buffer, buffer_data_len, and
 * device_stats) using device_mutex for thread-safe concurrent access.
 *
 * CONCURRENCY NOTE:
 * All accesses to device_buffer, buffer_data_len, and device_stats are
 * serialized by device_mutex. Only one thread/process at a time can read,
 * write, seek (SEEK_END), clear, or snapshot statistics.
 */

#include <linux/cdev.h>     /* cdev structure and cdev_init/cdev_add/cdev_del */
#include <linux/device.h>   /* class_create, class_destroy, device_create, device_destroy */
#include <linux/err.h>      /* IS_ERR() and PTR_ERR() macros */
#include <linux/fs.h>       /* alloc_chrdev_region, unregister_chrdev_region, file_operations */
#include <linux/init.h>     /* __init and __exit macros */
#include <linux/kernel.h>   /* pr_info, pr_warn, pr_err, min() */
#include <linux/module.h>   /* Core LKM macros (THIS_MODULE, MODULE_*, module_init/exit) */
#include <linux/mutex.h>    /* DEFINE_MUTEX(), mutex_lock(), mutex_unlock() */
#include <linux/overflow.h> /* check_add_overflow() */
#include <linux/slab.h>     /* kzalloc() and kfree() */
#include <linux/string.h>   /* memset() */
#include <linux/types.h>    /* dev_t, MAJOR(), MINOR(), loff_t, ssize_t */
#include <linux/uaccess.h>  /* copy_to_user() and copy_from_user() */

#include "../include/mini_ioctl.h"

#define DEVICE_NAME "mini"
#define CLASS_NAME  "mini_class"
#define BUFFER_SIZE 1024

/* Driver state */
static dev_t dev_num;                /* Holds allocated major and minor numbers */
static struct cdev mini_cdev;        /* Kernel's internal representation of a char device */
static struct class *mini_class;     /* Device class visible under /sys/class/ */
static struct device *mini_device;   /* Device object that triggers /dev/mini creation */

/*
 * Dynamically allocated internal device buffer and usage statistics.
 * Protected by device_mutex for thread-safe concurrent access.
 */
static char *device_buffer;
static size_t buffer_data_len;       /* Number of valid bytes currently stored */
static struct mini_device_stats device_stats; /* Zero-initialized usage counters */
static DEFINE_MUTEX(device_mutex);   /* Protects buffer, length, and stats */

/*
 * Called when a user-space process opens /dev/mini.
 */
static int mini_open(struct inode *inode, struct file *file)
{
	pr_info("mini_driver: device opened\n");
	return 0;
}

/*
 * Called when a user-space process closes /dev/mini.
 */
static int mini_release(struct inode *inode, struct file *file)
{
	pr_info("mini_driver: device closed\n");
	return 0;
}

/*
 * Called when a user-space process seeks within /dev/mini (lseek).
 * Supports SEEK_SET, SEEK_CUR, and SEEK_END (relative to buffer_data_len),
 * checks for integer overflow, and validates positions within [0, BUFFER_SIZE].
 */
static loff_t mini_llseek(struct file *file, loff_t offset, int whence)
{
	loff_t new_pos;

	mutex_lock(&device_mutex);

	switch (whence) {
	case SEEK_SET:
		new_pos = offset;
		break;
	case SEEK_CUR:
		if (check_add_overflow(file->f_pos, offset, &new_pos)) {
			new_pos = -EINVAL;
			goto out_unlock;
		}
		break;
	case SEEK_END:
		if (check_add_overflow((loff_t)buffer_data_len, offset, &new_pos)) {
			new_pos = -EINVAL;
			goto out_unlock;
		}
		break;
	default:
		new_pos = -EINVAL;
		goto out_unlock;
	}

	if (new_pos < 0 || new_pos > BUFFER_SIZE) {
		new_pos = -EINVAL;
		goto out_unlock;
	}

	file->f_pos = new_pos;
	pr_info("mini_driver: seeked to offset=%lld\n", new_pos);

out_unlock:
	mutex_unlock(&device_mutex);
	return new_pos;
}

/*
 * Called when a user-space process reads from /dev/mini.
 * Copies up to 'count' bytes from device_buffer starting at '*offset'
 * into 'user_buf', handles partial copies, and advances '*offset'.
 */
static ssize_t mini_read(struct file *file, char __user *user_buf,
			 size_t count, loff_t *offset)
{
	size_t available;
	size_t bytes_to_read;
	unsigned long not_copied;
	size_t copied;
	ssize_t ret;

	mutex_lock(&device_mutex);

	if (*offset < 0) {
		ret = -EINVAL;
		goto out_unlock;
	}

	/* Return 0 (EOF) once the offset reaches or passes stored data */
	if (*offset >= buffer_data_len) {
		ret = 0;
		goto out_unlock;
	}

	available = buffer_data_len - (size_t)*offset;
	bytes_to_read = min(count, available);

	if (bytes_to_read == 0) {
		ret = 0;
		goto out_unlock;
	}

	/* copy_to_user() returns the number of bytes that could NOT be copied */
	not_copied = copy_to_user(user_buf, device_buffer + *offset, bytes_to_read);
	copied = bytes_to_read - not_copied;

	if (copied == 0) {
		pr_err("mini_driver: failed to copy data to user space\n");
		ret = -EFAULT;
		goto out_unlock;
	}

	if (not_copied > 0)
		pr_warn("mini_driver: partial read (%zu of %zu bytes copied)\n",
			copied, bytes_to_read);

	*offset += copied;
	device_stats.total_reads++;
	device_stats.bytes_read += copied;

	pr_info("mini_driver: read %zu bytes (offset=%lld)\n",
		copied, *offset);

	ret = (ssize_t)copied;

out_unlock:
	mutex_unlock(&device_mutex);
	return ret;
}

/*
 * Called when a user-space process writes to /dev/mini.
 * Copies up to 'count' bytes from 'user_buf' into device_buffer
 * starting at '*offset', handles partial copies and gap writes, and updates
 * '*offset' and buffer_data_len consistently. Writing from offset 0 replaces
 * previous buffer contents so stale data is not retained.
 */
static ssize_t mini_write(struct file *file, const char __user *user_buf,
			  size_t count, loff_t *offset)
{
	size_t available;
	size_t bytes_to_write;
	unsigned long not_copied;
	size_t copied;
	loff_t start_offset;
	ssize_t ret;

	mutex_lock(&device_mutex);

	start_offset = *offset;

	if (start_offset < 0) {
		ret = -EINVAL;
		goto out_unlock;
	}

	/* No space left if offset is already at or beyond buffer capacity */
	if (start_offset >= BUFFER_SIZE) {
		ret = -ENOSPC;
		goto out_unlock;
	}

	available = BUFFER_SIZE - (size_t)start_offset;
	bytes_to_write = min(count, available);

	if (bytes_to_write == 0) {
		ret = 0;
		goto out_unlock;
	}

	/* copy_from_user() returns the number of bytes that could NOT be copied */
	not_copied = copy_from_user(device_buffer + start_offset, user_buf,
				    bytes_to_write);
	copied = bytes_to_write - not_copied;

	if (copied == 0) {
		pr_err("mini_driver: failed to copy data from user space\n");
		ret = -EFAULT;
		goto out_unlock;
	}

	if (not_copied > 0)
		pr_warn("mini_driver: partial write (%zu of %zu bytes copied)\n",
			copied, bytes_to_write);

	/*
	 * If writing past the current valid data end (e.g., after lseek),
	 * zero-fill the gap so stale bytes are never exposed.
	 */
	if (start_offset > buffer_data_len)
		memset(device_buffer + buffer_data_len, 0,
		       (size_t)start_offset - buffer_data_len);

	*offset = start_offset + copied;

	/*
	 * When writing from offset 0, treat it as a fresh overwrite:
	 * zero-clear any remaining bytes and set buffer_data_len to 'copied'
	 * so stale data from earlier writes is not exposed.
	 */
	if (start_offset == 0) {
		memset(device_buffer + copied, 0, BUFFER_SIZE - copied);
		buffer_data_len = copied;
	} else if (*offset > buffer_data_len) {
		buffer_data_len = (size_t)*offset;
	}

	device_stats.total_writes++;
	device_stats.bytes_written += copied;

	pr_info("mini_driver: wrote %zu bytes (offset=%lld, data_len=%zu)\n",
		copied, *offset, buffer_data_len);

	ret = (ssize_t)copied;

out_unlock:
	mutex_unlock(&device_mutex);
	return ret;
}

/*
 * Called when a user-space process issues an ioctl() command on /dev/mini.
 * Supports clearing the buffer and querying current data size, capacity, or stats.
 */
static long mini_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	__u32 val;
	struct mini_device_stats stats_snapshot;

	switch (cmd) {
	case MINI_IOCTL_CLEAR:
		mutex_lock(&device_mutex);
		memset(device_buffer, 0, BUFFER_SIZE);
		buffer_data_len = 0;
		file->f_pos = 0;
		mutex_unlock(&device_mutex);
		pr_info("mini_driver: buffer cleared via ioctl\n");
		return 0;

	case MINI_IOCTL_GET_SIZE:
		mutex_lock(&device_mutex);
		val = (__u32)buffer_data_len;
		mutex_unlock(&device_mutex);
		if (copy_to_user((__u32 __user *)arg, &val, sizeof(val))) {
			pr_err("mini_driver: ioctl GET_SIZE copy_to_user failed\n");
			return -EFAULT;
		}
		pr_info("mini_driver: ioctl GET_SIZE=%u\n", val);
		return 0;

	case MINI_IOCTL_GET_CAPACITY:
		val = (__u32)BUFFER_SIZE;
		if (copy_to_user((__u32 __user *)arg, &val, sizeof(val))) {
			pr_err("mini_driver: ioctl GET_CAPACITY copy_to_user failed\n");
			return -EFAULT;
		}
		pr_info("mini_driver: ioctl GET_CAPACITY=%u\n", val);
		return 0;

	case MINI_IOCTL_GET_STATS:
		mutex_lock(&device_mutex);
		stats_snapshot = device_stats;
		mutex_unlock(&device_mutex);
		if (copy_to_user((struct mini_device_stats __user *)arg,
				 &stats_snapshot, sizeof(stats_snapshot))) {
			pr_err("mini_driver: ioctl GET_STATS copy_to_user failed\n");
			return -EFAULT;
		}
		pr_info("mini_driver: ioctl GET_STATS (reads=%llu, writes=%llu, bytes_read=%llu, bytes_written=%llu)\n",
			(unsigned long long)stats_snapshot.total_reads,
			(unsigned long long)stats_snapshot.total_writes,
			(unsigned long long)stats_snapshot.bytes_read,
			(unsigned long long)stats_snapshot.bytes_written);
		return 0;

	default:
		return -ENOTTY;
	}
}

/*
 * File operations structure connecting VFS system calls to driver functions.
 */
static const struct file_operations mini_fops = {
	.owner          = THIS_MODULE,
	.open           = mini_open,
	.release        = mini_release,
	.llseek         = mini_llseek,
	.read           = mini_read,
	.write          = mini_write,
	.unlocked_ioctl = mini_ioctl,
};

/*
 * Module initialization function.
 * Allocates the device buffer, registers the character device, and creates /dev/mini.
 * Returns 0 on success, or a negative error code on failure.
 */
static int __init mini_driver_init(void)
{
	int ret;

	/* 1. Dynamically allocate zero-initialized kernel buffer */
	device_buffer = kzalloc(BUFFER_SIZE, GFP_KERNEL);
	if (!device_buffer) {
		pr_err("mini_driver: failed to allocate device buffer\n");
		return -ENOMEM;
	}
	buffer_data_len = 0;

	/* 2. Dynamically allocate a major number and 1 minor number (starting at 0) */
	ret = alloc_chrdev_region(&dev_num, 0, 1, DEVICE_NAME);
	if (ret < 0) {
		pr_err("mini_driver: failed to allocate chrdev region (err=%d)\n", ret);
		goto err_free_buffer;
	}
	pr_info("mini_driver: allocated device number major=%d, minor=%d\n",
		MAJOR(dev_num), MINOR(dev_num));

	/* 3. Initialize the cdev structure and bind it to file_operations */
	cdev_init(&mini_cdev, &mini_fops);
	mini_cdev.owner = THIS_MODULE;

	/* 4. Register the character device with the kernel */
	ret = cdev_add(&mini_cdev, dev_num, 1);
	if (ret < 0) {
		pr_err("mini_driver: failed to add cdev (err=%d)\n", ret);
		goto err_unregister_chrdev;
	}

	/* 5. Create a device class under /sys/class/mini_class (Linux 6.4+ 1-arg API) */
	mini_class = class_create(CLASS_NAME);
	if (IS_ERR(mini_class)) {
		ret = PTR_ERR(mini_class);
		pr_err("mini_driver: failed to create device class (err=%d)\n", ret);
		goto err_cdev_del;
	}

	/* 6. Create the device node /dev/mini */
	mini_device = device_create(mini_class, NULL, dev_num, NULL, DEVICE_NAME);
	if (IS_ERR(mini_device)) {
		ret = PTR_ERR(mini_device);
		pr_err("mini_driver: failed to create device /dev/%s (err=%d)\n",
		       DEVICE_NAME, ret);
		goto err_class_destroy;
	}

	pr_info("mini_driver: registered /dev/%s successfully\n", DEVICE_NAME);
	return 0;

	/* Reverse-order cleanup on initialization failure */
err_class_destroy:
	class_destroy(mini_class);
err_cdev_del:
	cdev_del(&mini_cdev);
err_unregister_chrdev:
	unregister_chrdev_region(dev_num, 1);
err_free_buffer:
	kfree(device_buffer);
	return ret;
}

/*
 * Module cleanup (exit) function.
 * Tears down all resources in the exact reverse order of allocation.
 */
static void __exit mini_driver_exit(void)
{
	device_destroy(mini_class, dev_num);
	class_destroy(mini_class);
	cdev_del(&mini_cdev);
	unregister_chrdev_region(dev_num, 1);
	kfree(device_buffer);

	pr_info("mini_driver: unregistered /dev/%s and unloaded driver\n", DEVICE_NAME);
}

module_init(mini_driver_init);
module_exit(mini_driver_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("SVD Project Team");
MODULE_DESCRIPTION("Smart Virtual Device Driver (SVD) - Phase 7 Mutex Synchronization");
MODULE_VERSION("0.7");
