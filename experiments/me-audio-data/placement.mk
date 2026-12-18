$(eval $(call actor_hook,src/audio/audio_heap))
$(BUILD_DIR)/src/audio/audio_heap.o: CFLAGS += -Wno-int-conversion
$(BUILD_DIR)/src/audio/audio_heap.o: experiments/me-audio-data/reverb.inc.c experiments/me-audio-data/trial.h
$(BUILD_DIR)/src/psp/audio_mixer.o: experiments/me-audio-data/trial.h
$(BUILD_DIR)/src/psp/audio_me.o: $(BUILD_DIR)/pcm-plan.inc experiments/me-audio-data/placement.inc.c experiments/me-audio-data/verify.inc.c
