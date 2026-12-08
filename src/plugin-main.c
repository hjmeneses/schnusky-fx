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

	char *builtin = obs_module_file("packs");
	char *user = obs_module_config_path("packs");
	if (user)
		os_mkdirs(user);

	fx_registry_init(builtin, user);
	bfree(builtin);
	bfree(user);

	obs_register_source(&schnusky_fx_filter);
	obs_log(LOG_INFO, "v%s cargado, %zu pack(s)", PLUGIN_VERSION, fx_registry_count());
	return true;
}

void obs_module_unload(void)
{
	fx_registry_free();
	obs_log(LOG_INFO, "descargado");
}
