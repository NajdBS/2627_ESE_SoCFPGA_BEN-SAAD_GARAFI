obj-m := led_on_off.o led_timer_proc.o
KERNEL_SOURCE ?= $(CURDIR)/../linux-socfpga
CFLAGS_MODULE = -fno-pic

all:
	$(MAKE) -C $(KERNEL_SOURCE) M=$(CURDIR) modules

user:
	$(CROSS_COMPILE)gcc blink_sysfs.c -o blink_sysfs
	$(CROSS_COMPILE)gcc blink_mmap.c -o blink_mmap

clean:
	$(MAKE) -C $(KERNEL_SOURCE) M=$(CURDIR) clean
	rm -f blink_sysfs blink_mmap
