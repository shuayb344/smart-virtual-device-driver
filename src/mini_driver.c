// SPDX-License-Identifier: GPL-2.0
/*
 * mini_driver.c - Smart Virtual Device Driver (SVD)
 *
 * Phase 2: Character device registration.
 * Allocates a major/minor device number, registers a cdev with the kernel,
 * creates a device class, and creates the /dev/mini device node.
 */

#include <linux/cdev.h>    /* cdev structure and cdev_init/cdev_add/cdev_del */
#include <linux/device.h>  /* class_create, class_destroy, device_create, device_destroy */
#include <linux/err.h>     /* IS_ERR() and PTR_ERR() macros */
#include <linux/fs.h>      /* alloc_chrdev_region, unregister_chrdev_region, file_operations */
#include <linux/init.h>    /* __init and __exit macros */
#include <linux/kernel.h>  /* pr_info, pr_err */
#include <linux/module.h>  /* Core LKM macros (THIS_MODULE, MODULE_*, module_init/exit) */
#include <linux/types.h>   /* dev_t, MAJOR(), MINOR() */

#define DEVICE_NAME "mini"
#define CLASS_NAME  "mini_class"

/* Driver state */
static dev_t dev_num;                /* Holds allocated major and minor numbers */
static struct cdev mini_cdev;        /* Kernel's internal representation of a char device */
static struct class *mini_class;     /* Device class visible under /sys/class/ */
static struct device *mini_device;   /* Device object that triggers /dev/mini creation */

/*
 * File operations structure.
 * No read/write/ioctl operations are implemented yet in Phase 2;
 * only .owner is set so the kernel tracks module usage safely.
 */
static const struct file_operations mini_fops = {
	.owner = THIS_MODULE,
};

/*
 * Module initialization function.
 * Registers the character device and creates /dev/mini.
 * Returns 0 on success, or a negative error code on failure.
 */
static int __init mini_driver_init(void)
{
	int ret;

	/* 1. Dynamically allocate a major number and 1 minor number (starting at 0) */
	ret = alloc_chrdev_region(&dev_num, 0, 1, DEVICE_NAME);
	if (ret < 0) {
		pr_err("mini_driver: failed to allocate chrdev region (err=%d)\n", ret);
		return ret;
	}
	pr_info("mini_driver: allocated device number major=%d, minor=%d\n",
		MAJOR(dev_num), MINOR(dev_num));

	/* 2. Initialize the cdev structure and bind it to file_operations */
	cdev_init(&mini_cdev, &mini_fops);
	mini_cdev.owner = THIS_MODULE;

	/* 3. Register the character device with the kernel */
	ret = cdev_add(&mini_cdev, dev_num, 1);
	if (ret < 0) {
		pr_err("mini_driver: failed to add cdev (err=%d)\n", ret);
		goto err_unregister_chrdev;
	}

	/* 4. Create a device class under /sys/class/mini_class (Linux 6.4+ 1-arg API) */
	mini_class = class_create(CLASS_NAME);
	if (IS_ERR(mini_class)) {
		ret = PTR_ERR(mini_class);
		pr_err("mini_driver: failed to create device class (err=%d)\n", ret);
		goto err_cdev_del;
	}

	/* 5. Create the device node /dev/mini */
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

	pr_info("mini_driver: unregistered /dev/%s and unloaded driver\n", DEVICE_NAME);
}

module_init(mini_driver_init);
module_exit(mini_driver_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("SVD Project Team");
MODULE_DESCRIPTION("Smart Virtual Device Driver (SVD) - Phase 2 Char Device");
MODULE_VERSION("0.2");
