$(eval $(call actor_hook,src/engine/fox_message))
$(eval $(call actor_hook,src/engine/fox_hud))

$(BUILD_DIR)/src/engine/fox_hud.o: experiments/native-hud/contact-record.inc.c experiments/native-hud/contacts.h
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: experiments/native-hud/contact-submit.inc.c experiments/native-hud/contacts.h
