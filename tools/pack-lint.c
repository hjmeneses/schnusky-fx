/*
 * pack-lint — valida un pack de Schnusky FX sin abrir OBS.
 * Uso: fx-pack-lint <carpeta-del-pack> [más carpetas...]
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

#include "../src/pack.h"

static const char *type_name(enum fx_param_type t)
{
	static const char *names[] = {"float", "int", "bool", "color", "list", "source", "image", "switch"};
	return names[t];
}

static int lint(const char *dir)
{
	char *err = NULL;
	struct fx_pack *pack = fx_pack_load(dir, &err);
	if (!pack) {
		fprintf(stderr, "✗ %s\n  %s\n", dir, err);
		bfree(err);
		return 1;
	}

	printf("✓ %s — %s %s (%s)%s\n", pack->id, pack->name, pack->version, pack->author,
	       pack->kind == FX_KIND_TRANSITION ? ", transición" : "");
	printf("  %zu parámetros, %zu pases, %zu presets\n", pack->param_count, pack->pass_count, pack->preset_count);
	for (size_t i = 0; i < pack->param_count; i++) {
		const struct fx_param *p = &pack->params[i];
		printf("    %-22s %-6s %s\n", p->id, type_name(p->type), p->label);
	}
	for (size_t i = 0; i < pack->pass_count; i++) {
		const struct fx_pass *p = &pack->passes[i];
		printf("  pase %zu: %s [%s] -> %s @%.2fx", i, p->effect, p->technique,
		       i + 1 == pack->pass_count ? "(salida)" : p->output, p->scale);
		for (size_t k = 0; k < p->input_count; k++)
			printf(" %s=%s", p->inputs[k].uniform, p->inputs[k].texture);
		printf("\n");
	}

	int warnings = 0;
	for (size_t i = 0; i < pack->preset_count; i++) {
		const struct fx_preset *pr = &pack->presets[i];
		for (obs_data_item_t *it = obs_data_first(pr->values); it; obs_data_item_next(&it)) {
			const char *name = obs_data_item_get_name(it);
			if (!fx_pack_find_param(pack, name)) {
				printf("  ⚠ preset '%s': parámetro desconocido '%s'\n", pr->name, name);
				warnings++;
			}
		}
	}
	fx_pack_free(pack);
	return warnings ? 2 : 0;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "uso: %s <carpeta-del-pack>...\n", argv[0]);
		return 64;
	}
	fx_pack_set_locale("es-MX");
	int rc = 0;
	for (int i = 1; i < argc; i++) {
		int r = lint(argv[i]);
		if (r > rc)
			rc = r;
	}
	return rc;
}
