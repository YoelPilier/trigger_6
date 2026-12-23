trigger6-y := \
	trigger6_commands.o \
	trigger6_connector.o \
	trigger6_drv.o \
	trigger6_transfer.o

obj-m := trigger6.o

KVER ?= $(shell uname -r)
KSRC ?= /lib/modules/$(KVER)/build

all:	modules

modules:
	$(MAKE) -C $(KSRC) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KSRC) M=$(CURDIR) clean
	rm -f $(CURDIR)/Module.symvers $(CURDIR)/*.ur-safe
