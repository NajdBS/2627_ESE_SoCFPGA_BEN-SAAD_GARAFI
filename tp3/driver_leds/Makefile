obj-m := driver_leds.o
KERNEL_SOURCE ?= $(CURDIR)/../linux-socfpga
CFLAGS_MODULE = -fno-pic

all:
	$(MAKE) -C $(KERNEL_SOURCE) M=$(CURDIR) modules
clean:
	$(MAKE) -C $(KERNEL_SOURCE) M=$(CURDIR) clean
install:
	$(MAKE) -C $(KERNEL_SOURCE) M=$(CURDIR) install
