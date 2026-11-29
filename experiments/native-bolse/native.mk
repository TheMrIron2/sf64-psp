GEN := build/experiments/native-bolse/gen
EXP := experiments/native-bolse
$(BUILD_DIR)/src/engine/fox_game.o: CFLAGS += -DMODS_BOOT_STATE=4
define hook
$(BUILD_DIR)/$(1).o: $(GEN)/$(notdir $(1)).c $(EXP)/world.h $(2) Makefile $(COMPILE_FLAGS_STAMP)
	@mkdir -p $$(@D)
	$$(CC) $$(CFLAGS) $$(source_warning_flags) -I$(dir $(1)) -c -o $$@ $$<
endef
$(eval $(call hook,src/engine/fox_display,$(EXP)/world.inc.c))
$(eval $(call hook,src/overlays/ovl_menu/fox_map,$(GEN)/levelselect.c $(EXP)/seed.inc.c))
$(eval $(call hook,src/psp/renderer_bridge,$(EXP)/bench.inc.c))
$(eval $(call hook,src/psp/gfx/gfx_psp_dl,$(EXP)/render.inc.c))
LAYOUT_OBJECTS := $(addprefix $(BUILD_DIR)/src/psp/gfx/,gfx_psp_dl.o gfx_psp_gu_device.o gfx_psp_backend_gu.o gfx_psp_gu_texture.o)
$(BUILD_DIR)/gfx-layout-aquas.json: $(EXP)/probe_layout.py src/psp/gfx/gfx_psp_layout.json $(LAYOUT_OBJECTS)
	$(PYTHON) $< --base src/psp/gfx/gfx_psp_layout.json --object $(LAYOUT_OBJECTS) --output $@

$(BUILD_DIR)/src/psp/renderer_bridge.o $(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: CFLAGS += -std=gnu99
$(eval $(call hook,src/psp/gfx/gfx_psp_backend_gu,))
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(GEN)/geometry.bin $(GEN)/geometry.inc.c
$(eval $(call hook,src/psp/gfx/gfx_psp_gu_device,))
$(eval $(call hook,src/psp/gfx/gfx_psp_gu_texture,))
LDFLAGS += -Wl,--wrap=sceGuTexImage

$(eval $(call hook,src/psp/frame_interpolation,))
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(EXP)/isolate.inc.c

$(eval $(call hook,src/engine/fox_game,))

$(eval $(call hook,src/overlays/ovl_i4/fox_bo,))
