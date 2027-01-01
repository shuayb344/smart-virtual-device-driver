# Tell Kbuild to build a loadable kernel module named mini_driver.ko
obj-m += mini_driver.o

# Specify that mini_driver.ko is built from src/mini_driver.c
mini_driver-objs := src/mini_driver.o

# Path to the running kernel's build directory
KDIR := /lib/modules/$(shell uname -r)/build

# Current working directory (where this Makefile and src/ live)
PWD := $(shell pwd)

# Default target: invoke Kbuild to compile the external module
all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

# Clean target: invoke Kbuild to remove generated build artifacts
clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
