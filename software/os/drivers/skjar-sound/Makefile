# SKJAR sound card driver (snd-soc-skjar). See README.md.
#
# On the CM0 (or a Pi with the same kernel):
#   make            # build against the running kernel
#   make clean
# DKMS uses the same file (dkms.conf).

obj-m += snd-soc-skjar.o

KVER ?= $(shell uname -r)
KDIR ?= /lib/modules/$(KVER)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
