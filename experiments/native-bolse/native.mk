GEN := build/experiments/native-bolse/$(if $(MANUAL),manual-gen,gen)
EXP := experiments/native-bolse
ifndef MANUAL
$(BUILD_DIR)/src/engine/fox_game.o: CFLAGS += -DMODS_BOOT_STATE=4
endif
define hook
$(BUILD_DIR)/$(1).o: $(GEN)/$(notdir $(1)).c $(EXP)/world.h $(2) Makefile $(COMPILE_FLAGS_STAMP)
	@mkdir -p $$(@D)
	$$(CC) $$(CFLAGS) $$(source_warning_flags) -I$(dir $(1)) -c -o $$@ $$<
endef
$(eval $(call hook,src/engine/fox_display,$(EXP)/world.inc.c $(if $(MANUAL),$(EXP)/schedule-pack.inc.c $(GEN)/texture-scroll.inc.c src/psp/aquas_particles.h)))
$(eval $(call hook,src/overlays/ovl_menu/fox_map,$(if $(or $(if $(MANUAL),,1),$(CAPTURE)),$(GEN)/levelselect.c $(EXP)/seed.inc.c)))
$(eval $(call hook,src/psp/renderer_bridge,$(if $(MANUAL),$(EXP)/manual.inc.c,$(EXP)/bench.inc.c)))
$(eval $(call hook,src/psp/gfx/gfx_psp_dl,$(EXP)/render.inc.c src/psp/gfx/gfx_psp_aquas_particles.inc.c))
LAYOUT_OBJECTS := $(addprefix $(BUILD_DIR)/src/psp/gfx/,gfx_psp_dl.o gfx_psp_gu_device.o gfx_psp_backend_gu.o gfx_psp_gu_texture.o)
ifdef PACING
LAYOUT_OBJECTS += $(addprefix $(BUILD_DIR)/src/psp/,frame_interpolation.o platform.o audio_me.o audio_output.o renderer_bridge.o)
endif
$(BUILD_DIR)/gfx-layout-aquas.json: $(EXP)/probe_layout.py $(PSP_LAYOUT_BASE_PLAN) $(LAYOUT_OBJECTS) $(EXP)/native.mk
	$(PYTHON) $< --base $(PSP_LAYOUT_BASE_PLAN) --object $(LAYOUT_OBJECTS) --output $@

$(BUILD_DIR)/src/psp/renderer_bridge.o $(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: CFLAGS += -std=gnu99
$(eval $(call hook,src/psp/gfx/gfx_psp_backend_gu,))
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(if $(MANUAL),$(GEN)/native-world.pak,$(GEN)/geometry.bin) $(GEN)/geometry.inc.c
ifndef MANUAL
$(eval $(call hook,src/psp/gfx/gfx_psp_gu_device,))
$(eval $(call hook,src/psp/gfx/gfx_psp_gu_texture,))
LDFLAGS += -Wl,--wrap=sceGuTexImage

$(eval $(call hook,src/psp/frame_interpolation,))
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(EXP)/isolate.inc.c

$(eval $(call hook,src/engine/fox_game,))

endif
$(eval $(call hook,src/overlays/ovl_i4/fox_bo,))

ifdef MANUAL
$(eval $(call hook,src/psp/gfx/gfx_psp_gu_device,$(EXP)/hud-capture.h))
$(eval $(call hook,src/sys/sys_main,))
$(eval $(call hook,src/engine/fox_bg,))
$(eval $(call hook,src/overlays/ovl_i5/fox_ground,$(if $(GE_TRIAL),experiments/ge-optimisation/producer.inc.c experiments/ge-optimisation/trial.h experiments/frame-pacing/trace.h)))
$(eval $(call hook,src/engine/fox_std_lib,))
$(eval $(call hook,src/engine/fox_game,))
$(eval $(call hook,src/engine/fox_edisplay,))
$(eval $(call hook,src/psp/main,))
$(eval $(call hook,src/psp/audio_me,$(EXP)/aquas-capture.h))
$(BUILD_DIR)/src/engine/fox_display.o: CFLAGS += -DNATIVE_BOLSE_MANUAL
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o $(BUILD_DIR)/src/psp/gfx/gfx_psp_retained_sources.o \
$(BUILD_DIR)/src/psp/settings.o $(BUILD_DIR)/src/psp/menu.o: CFLAGS += -DPSP_NATIVE_WORLD_EXPERIMENT
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(EXP)/regions.inc.c $(EXP)/schedule-render.inc.c $(EXP)/clip-render.inc.c $(EXP)/ground-render.inc.c $(EXP)/residency.inc.c src/psp/gfx/native_world/package.inc.c
$(eval $(call hook,src/psp/menu,$(EXP)/world.h))
$(BUILD_DIR)/retained_assets.h $(BUILD_DIR)/retained_assets.inc.c: $(EXP)/corneria-models.txt $(EXP)/corneria-shared.txt
NATIVE_RETAINED_ARGS := --experimental-retained src/assets/ast_corneria/ast_corneria.c $(EXP)/corneria-models.txt $(EXP)/corneria-shared.txt
endif

ifdef CAPTURE
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(EXP)/corneria-capture.inc.c $(EXP)/hud-capture.h $(EXP)/aquas-capture.inc.c
$(BUILD_DIR)/src/psp/renderer_bridge.o $(BUILD_DIR)/src/engine/fox_game.o $(BUILD_DIR)/src/sys/sys_main.o \
$(BUILD_DIR)/src/engine/fox_display.o $(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(EXP)/aquas-capture.h
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: CFLAGS += -DWORLD_HUD_CAPTURE
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(EXP)/compat-profile.inc.c $(EXP)/hud-capture.h
endif

ifdef CENSUS
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(EXP)/mission-census.inc.c $(EXP)/mission-census.h
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(EXP)/census-hooks.inc.c $(EXP)/mission-census.h
$(BUILD_DIR)/src/engine/fox_display.o: $(EXP)/mission-census.h
endif

ifdef MANUAL
$(eval $(call hook,src/libc_math64,$(if $(CAPTURE),$(EXP)/aquas-capture.h $(EXP)/atan-recurrence.inc.c)))
$(eval $(call hook,src/sys/sys_matrix,$(if $(DRAW_PROFILE),$(EXP)/aquas-draw.h)))
$(eval $(call hook,src/engine/fox_rcp,src/engine/fox_rcp_setup.c $(if $(DRAW_PROFILE),$(EXP)/aquas-draw.h)))
$(eval $(call hook,src/engine/fox_enmy,$(if $(DRAW_PROFILE),$(EXP)/aquas-draw.h)))
endif

ifdef DRAW_PROFILE
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(EXP)/aquas-draw.inc.c $(EXP)/aquas-draw.h
$(addprefix $(BUILD_DIR)/src/engine/,fox_std_lib.o fox_edisplay.o fox_display.o fox_game.o): $(EXP)/aquas-draw.h
endif

ifdef PACING
PACE := experiments/frame-pacing
$(foreach source,src/psp/platform src/psp/frame_interpolation src/psp/audio_output,$(eval $(call hook,$(source),$(PACE)/trace.h)))
$(addprefix $(BUILD_DIR)/,src/engine/fox_game.o src/sys/sys_main.o src/psp/renderer_bridge.o \
    src/psp/gfx/gfx_psp_gu_device.o src/psp/audio_me.o): $(PACE)/trace.h
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(PACE)/trace.inc.c
$(BUILD_DIR)/src/psp/gfx/gfx_psp_gu_device.o: $(PACE)/vsync.inc.c
endif

ifdef GE_TRIAL
GE_DIR := experiments/ge-optimisation
$(BUILD_DIR)/src/overlays/ovl_i5/fox_ground.o: CFLAGS += -DWORLD_GE_LEGACY
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: CFLAGS += -DWORLD_GE_LEGACY
ifdef PACING
$(BUILD_DIR)/src/psp/renderer_bridge.o: CFLAGS += -DWORLD_GE_TRIAL
$(BUILD_DIR)/src/sys/sys_main.o: CFLAGS += -std=gnu99
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(GE_DIR)/capture.inc.c
endif

$(BUILD_DIR)/src/overlays/ovl_i5/fox_ground.o: CFLAGS += -std=gnu99
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(GE_DIR)/render.inc.c $(GE_DIR)/trial.h
$(BUILD_DIR)/src/psp/gfx/gfx_psp_backend_gu.o: $(GE_DIR)/backend.inc.c $(GE_DIR)/trial.h
endif

ifdef GE_PREVIEW
$(BUILD_DIR)/src/overlays/ovl_i5/fox_ground.o $(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: CFLAGS += -DWORLD_GE_PREVIEW
endif

ifdef GE_WIDE
GE_DIR := experiments/ge-optimisation
$(addprefix $(BUILD_DIR)/,src/psp/renderer_bridge.o src/psp/settings.o src/engine/fox_display.o src/engine/fox_edisplay.o \
    src/overlays/ovl_i5/fox_ground.o src/psp/gfx/gfx_psp_dl.o): CFLAGS += -DWORLD_GE_WIDE
$(BUILD_DIR)/src/psp/renderer_bridge.o: CFLAGS += -DWORLD_GE_TRIAL
$(BUILD_DIR)/src/sys/sys_main.o: CFLAGS += -std=gnu99 -DWORLD_GE_WIDE
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(GE_DIR)/capture.inc.c
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: $(GE_DIR)/wide-trace.inc.c
$(addprefix $(BUILD_DIR)/,src/psp/renderer_bridge.o src/psp/gfx/gfx_psp_dl.o \
    src/psp/gfx/gfx_psp_backend_gu.o src/engine/fox_edisplay.o): experiments/actor-geometry/audit.h
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: experiments/actor-geometry/audit.inc.c $(GEN)/gfx_psp_retained_mesh.inc.c
endif
