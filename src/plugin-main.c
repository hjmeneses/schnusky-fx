/*
 * Schnusky FX Engine — SchnuskySoft
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include "pack.h"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

extern struct obs_source_info schnusky_fx_filter;
extern struct obs_source_info schnusky_fx_transition;

MODULE_EXPORT const char *obs_module_name(void)
{
	return "Schnusky FX Engine";
}

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Motor de efectos multipase con packs importables (SchnuskySoft).";
}

bool obs_module_load(void)
{
	fx_pack_set_locale(obs_get_locale());

	/* Rutas absolutas: con OBS portátil o en Program Files, obs_module_file
	 * devuelve "../../…", y una ruta relativa ya resuelta se volvería a unir
	 * a la carpeta del pack al dibujar. */
	char *rel = obs_module_file("packs");
	char *builtin = rel ? os_get_abs_path_ptr(rel) : NULL;
	bfree(rel);
	char *rel_user = obs_module_config_path("packs");
	if (rel_user)
		os_mkdirs(rel_user);
	char *user = rel_user ? os_get_abs_path_ptr(rel_user) : NULL;
	bfree(rel_user);

	fx_registry_init(builtin, user);
	bfree(builtin);
	bfree(user);

	obs_register_source(&schnusky_fx_filter);
	obs_register_source(&schnusky_fx_transition);
	obs_log(LOG_INFO, "v%s cargado, %zu pack(s)", PLUGIN_VERSION, fx_registry_count());
	return true;
}

void obs_module_unload(void)
{
	fx_registry_free();
	obs_log(LOG_INFO, "descargado");
}
