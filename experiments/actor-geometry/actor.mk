ACTOR := experiments/actor-geometry
PACE := experiments/frame-pacing
GE := experiments/ge-optimisation
ACTOR_GEN := $(BUILD_DIR)/actor-hooks

# Build the production renderer with the pacing and sampled audit hooks
act_sources := src/engine/fox_game src/engine/fox_edisplay src/sys/sys_main src/overlays/ovl_i5/fox_ground \
    src/psp/audio_me src/psp/audio_output src/psp/frame_interpolation src/psp/platform src/psp/renderer_bridge \
    src/psp/gfx/gfx_psp_dl src/psp/gfx/gfx_psp_backend_gu src/psp/gfx/gfx_psp_gu_device
ifeq ($(ACTOR_FIGHTER_TRIAL),1)
act_sources += src/psp/gfx/gfx_psp_retained_sources
NATIVE_RETAINED_ARGS := --experimental-retained src/assets/ast_enmy_planet/ast_enmy_planet.c $(ACTOR)/fighter.txt /dev/null
$(BUILD_DIR)/retained_assets.h $(BUILD_DIR)/retained_assets.inc.c: $(ACTOR)/fighter.txt \
    $(BUILD_DIR)/src/assets/ast_enmy_planet/ast_enmy_planet.o
endif

ifeq ($(PSP_GFX_GU_SCRATCHPAD),1)
act_sources := $(filter-out src/psp/gfx/gfx_psp_dl src/psp/gfx/gfx_psp_backend_gu,$(act_sources))
SCRATCHPAD_BACKEND_SRC := $(ACTOR_GEN)/gfx_psp_backend_gu.c
SCRATCHPAD_DL_SRC := $(ACTOR_GEN)/gfx_psp_dl.c
SCRATCHPAD_EXTRA_CFLAGS := -std=gnu99 -DWORLD_GE_WIDE
$(eval $(call scratchpad_object,$(SCRATCHPAD_BACKEND),$(SCRATCHPAD_BACKEND_SRC),backend))
$(eval $(call scratchpad_object,$(SCRATCHPAD_DL),$(SCRATCHPAD_DL_SRC),dl))
endif

define actor_hook
$(BUILD_DIR)/$(1).o: $(ACTOR_GEN)/$(notdir $(1)).c $(PACE)/trace.h $(ACTOR)/audit.h Makefile $(COMPILE_FLAGS_STAMP)
	@mkdir -p $$(@D)
	$$(CC) $$(CFLAGS) $$(source_warning_flags) -std=gnu99 -DWORLD_GE_WIDE -I$(dir $(1)) -c -o $$@ $$<
endef
$(foreach source,$(act_sources),$(eval $(call actor_hook,$(source))))

$(BUILD_DIR)/src/engine/fox_display.o: CFLAGS += -DWORLD_GE_WIDE
$(BUILD_DIR)/src/psp/renderer_bridge.o: CFLAGS += -DWORLD_GE_TRIAL
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(PACE)/trace.inc.c $(GE)/capture.inc.c
$(BUILD_DIR)/src/psp/gfx/gfx_psp_gu_device.o: $(PACE)/vsync.inc.c
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(ACTOR)/audit.inc.c $(ACTOR_GEN)/gfx_psp_retained_mesh.inc.c $(GE)/wide-trace.inc.c
ifeq ($(ACTOR_PERSISTENT_TRIAL),1)
NATIVE_RETAINED_ARGS += --retained-trials
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: CFLAGS += -I$(ACTOR_GEN)
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(ACTOR)/persistent.inc.c $(ACTOR)/persistent.h $(ACTOR_GEN)/actor-trial-assets.inc
$(BUILD_DIR)/src/psp/gfx/gfx_psp_backend_gu.o: $(ACTOR)/persistent.h
endif

ACTOR_LAYOUT_OBJECTS := $(PSP_LAYOUT_OBJECTS) $(addprefix $(BUILD_DIR)/src/psp/,\
    frame_interpolation.o platform.o audio_me.o audio_output.o renderer_bridge.o)
$(PSP_LAYOUT_PLAN): experiments/native-bolse/probe_layout.py $(PSP_LAYOUT_BASE_PLAN) $(ACTOR_LAYOUT_OBJECTS)
	$(PYTHON) experiments/native-bolse/probe_layout.py --base $(PSP_LAYOUT_BASE_PLAN) \
	    --object $(ACTOR_LAYOUT_OBJECTS) --output $@
