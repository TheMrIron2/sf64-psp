include experiments/native-hud/glyphs.mk

$(eval $(call actor_hook,src/engine/fox_hud))
$(eval $(call actor_hook,src/engine/fox_std_lib))

$(BUILD_DIR)/src/engine/fox_hud.o $(BUILD_DIR)/src/engine/fox_std_lib.o: \
    experiments/native-hud/record.inc.c experiments/native-hud/rect.h
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: experiments/native-hud/submit.inc.c experiments/native-hud/rect.h

$(BUILD_DIR)/src/engine/fox_std_lib.o: CFLAGS += -Wno-error=int-conversion
