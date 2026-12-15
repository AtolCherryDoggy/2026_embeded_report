CC = $(CROSS_COMPILE)gcc
LD = $(CROSS_COMPILE)ld
KDIR = /home/vboxuser/linux
PWD = $(CURDIR)

obj-m = lcd_pat.o

all:
	make -C $(KDIR) M=$(PWD) modules

clean:
	make -C $(KDIR) M=$(PWD) clean
