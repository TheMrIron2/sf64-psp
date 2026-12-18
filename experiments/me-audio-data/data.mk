$(eval $(call actor_hook,src/psp/audio_pcm))

$(BUILD_DIR)/src/psp/audio_pcm.o: experiments/me-audio-data/census.inc.c experiments/me-audio-data/trial.h
$(BUILD_DIR)/src/psp/audio_me.o: experiments/me-audio-data/trial.h
$(BUILD_DIR)/src/psp/renderer_bridge.o: experiments/me-audio-data/trial.h
