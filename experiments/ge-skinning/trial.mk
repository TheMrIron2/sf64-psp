$(eval $(call actor_hook,src/libultra/gu/sinf))
$(eval $(call actor_hook,src/libultra/gu/cosf))
$(eval $(call actor_hook,src/overlays/ovl_i3/fox_aq))
$(eval $(call actor_hook,src/overlays/ovl_i5/fox_ma))
$(BUILD_DIR)/src/psp/gfx/gfx_psp_dl.o: src/psp/gfx/gfx_psp_skinned_models.inc.c
