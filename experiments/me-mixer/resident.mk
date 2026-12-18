$(BUILD_DIR)/src/psp/audio_me.o: $(ACTOR_GEN)/worker.inc.c experiments/me-mixer/resident.h \
    experiments/me-mixer/resident.inc.c experiments/me-mixer/resident_verify.inc.c
$(BUILD_DIR)/src/psp/renderer_bridge.o: experiments/me-mixer/resident.h
