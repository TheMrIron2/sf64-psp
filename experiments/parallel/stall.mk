include experiments/actor-geometry/actor.mk

LDFLAGS += -Wl,--wrap=sceGeListUpdateStallAddr
$(BUILD_DIR)/src/psp/gfx/gfx_psp_gu_device.o: CFLAGS += -DPARALLEL_STALL
