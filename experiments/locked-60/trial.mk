include experiments/ge-skinning/trial.mk
$(eval $(call actor_hook,src/psp/gfx/gfx_psp_gu_texture))
$(eval $(call actor_hook,src/overlays/ovl_menu/fox_map))
$(eval $(call actor_hook,src/engine/fox_load))
$(eval $(call actor_hook,src/psp/gfx/gfx_psp_retained_sources))
$(BUILD_DIR)/src/psp/renderer_bridge.o: CFLAGS += -Wa,-I$(shell psp-config --pspsdk-path)/include
$(BUILD_DIR)/src/psp/renderer_bridge.o: experiments/locked-60/scan.inc.c
$(BUILD_DIR)/src/engine/fox_edisplay.o: CFLAGS += -DWORLD_GE_WIDE
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: src/psp/gfx/gfx_psp_replay_runs.inc.c
$(BUILD_DIR)/src/overlays/ovl_menu/fox_map.o: CFLAGS += -Wno-error=implicit-function-declaration
