all: agx bsp
	@echo "all done."

agx:
	@$(MAKE) -C agx

bsp: agx
	@$(MAKE) -C bsp

clean:
	@$(MAKE) -C agx clean
	@$(MAKE) -C bsp clean

.PHONY: all agx bsp clean
