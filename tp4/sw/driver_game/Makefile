obj-m := driver_game.o
KERNEL_SOURCE ?= $(CURDIR)/../linux-socfpga
CFLAGS_MODULE = -fno-pic

all:
	$(MAKE) -C $(KERNEL_SOURCE) M=$(CURDIR) modules

user:
	$(CROSS_COMPILE)gcc -O2 -Wall breakout.c -o breakout

clean:
	$(MAKE) -C $(KERNEL_SOURCE) M=$(CURDIR) clean
	rm -f breakout
