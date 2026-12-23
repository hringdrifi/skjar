# TLV320DAC3100 codec driver (snd-soc-tlv320aic31xx), unmodified from the Raspberry Pi kernel, which does
# not build it. See README.md. DKMS uses this file too (dkms.conf).

obj-m += snd-soc-tlv320aic31xx.o
snd-soc-tlv320aic31xx-y := tlv320aic31xx.o

KVER ?= $(shell uname -r)
KDIR ?= /lib/modules/$(KVER)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
