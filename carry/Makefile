KERNELDIR ?= /lib/modules/$(shell uname -r)/build
modules clean:
	$(MAKE) -C '$(KERNELDIR)' M='$(CURDIR)' $@
.PHONY: modules clean
