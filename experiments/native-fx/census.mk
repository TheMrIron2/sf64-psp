$(foreach unit,fox_beam fox_hud fox_radio,$(eval $(call actor_hook,src/engine/$(unit))))
