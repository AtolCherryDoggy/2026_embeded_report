# statusled 커널 모듈 빌드
#
# 우분투 VM에서 (KDIR = 라즈베리파이에 설치된 커널의 소스 트리):
#   make KDIR=~/linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-

obj-m := statusled.o

KDIR ?= /lib/modules/$(shell uname -r)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
