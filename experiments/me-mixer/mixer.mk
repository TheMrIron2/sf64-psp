$(eval $(call actor_hook,src/psp/audio_mixer))

$(BUILD_DIR)/src/psp/audio_me.o: $(ACTOR_GEN)/mixer_state.h $(ACTOR_GEN)/audio_envelope.h \
    experiments/me-mixer/worker.inc.c experiments/me-mixer/verify.inc.c experiments/me-mixer/trial.h
$(BUILD_DIR)/src/psp/audio_mixer.o: $(ACTOR_GEN)/mixer_state.h
$(BUILD_DIR)/src/psp/renderer_bridge.o: $(ACTOR_GEN)/trace.inc.c experiments/me-mixer/trial.h
