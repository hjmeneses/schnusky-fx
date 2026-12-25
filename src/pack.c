/*
 * Schnusky FX Engine — lectura de manifiestos y registro de packs.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "pack.h"

#include <ctype.h>
#include <math.h>
#include <string.h>
#include <sys/stat.h>

#include <util/bmem.h>
#include <util/dstr.h>
#include <util/platform.h>
#include <util/threading.h>

static char fx_locale[32] = "en-US";

void fx_pack_set_locale(const char *locale)
{
	if (locale && *locale)
		snprintf(fx_locale, sizeof(fx_locale), "%s", locale);
}

/* ------------------------------------------------------------------------ */
/* utilidades                                                               */

static char *fx_strdup_printf(const char *fmt, ...)
{
	struct dstr d = {0};
	va_list args;
	va_start(args, fmt);
	dstr_vprintf(&d, fmt, args);
	va_end(args);
	return d.array;
}

static bool is_absolute_path(const char *p)
{
	if (!p || !*p)
		return false;
	if (p[0] == '/' || p[0] == '\\')
		return true;
	return isalpha((unsigned char)p[0]) && p[1] == ':';
}

char *fx_pack_path(const struct fx_pack *pack, const char *relative)
{
	if (!relative || !*relative)
		return bstrdup("");
	if (is_absolute_path(relative))
		return bstrdup(relative);
	return fx_strdup_printf("%s/%s", pack->dir, relative);
}

char *fx_pack_key(const struct fx_pack *pack, const char *param_id)
{
	return fx_strdup_printf("%s.%s", pack->id, param_id);
}

/* Lee un string que puede venir localizado: "x" o {"es-MX": "x", ...} */
static char *loc_string(obs_data_t *d, const char *key)
{
	obs_data_item_t *item = obs_data_item_byname(d, key);
	if (!item)
		return NULL;

	char *res = NULL;
	enum obs_data_type type = obs_data_item_gettype(item);

	if (type == OBS_DATA_STRING) {
		res = bstrdup(obs_data_item_get_string(item));
	} else if (type == OBS_DATA_OBJECT) {
		obs_data_t *o = obs_data_item_get_obj(item);
		const char *s = obs_data_get_string(o, fx_locale);

		/* mismo idioma, otra región: "es-ES" sirve para "es-MX" */
		if (!*s) {
			for (obs_data_item_t *it = obs_data_first(o); it; obs_data_item_next(&it)) {
				const char *name = obs_data_item_get_name(it);
				if (strncmp(name, fx_locale, 2) == 0 && obs_data_item_gettype(it) == OBS_DATA_STRING) {
					s = obs_data_item_get_string(it);
					obs_data_item_release(&it);
					break;
				}
			}
		}
		if (!*s)
			s = obs_data_get_string(o, "en-US");
		if (!*s) {
			obs_data_item_t *first = obs_data_first(o);
			if (first && obs_data_item_gettype(first) == OBS_DATA_STRING)
				s = obs_data_item_get_string(first);
			obs_data_item_release(&first);
		}
		res = bstrdup(s);
		obs_data_release(o);
	}

	obs_data_item_release(&item);
	return res;
}

static double get_num(obs_data_t *d, const char *key, double def)
{
	return obs_data_has_user_value(d, key) ? obs_data_get_double(d, key) : def;
}

static bool valid_identifier(const char *id)
{
	if (!id || !*id || !(isalpha((unsigned char)*id) || *id == '_'))
		return false;
	for (const char *c = id; *c; c++)
		if (!isalnum((unsigned char)*c) && *c != '_')
			return false;
	return true;
}

/* nombres que el motor ya usa o que rompen HLSL/GLSL */
static bool reserved_identifier(const char *id)
{
	static const char *reserved[] = {"ViewProj",     "image",       "uv_size",   "uv_pixel_interval",
					 "elapsed_time", "source_size", "sample",    "input",
					 "frame_time",   "output",      "half",      "texture",
					 "filter",       "smooth",      "flat",      "common",
					 "active",       "pass",        "technique", "transition_time",
					 "source_a",     "source_b",    NULL};
	for (const char **r = reserved; *r; r++)
		if (strcmp(*r, id) == 0)
			return true;
	return false;
}

/* "#RRGGBB" o "#AARRGGBB" -> 0xAABBGGRR (formato de color de OBS) */
long long fx_parse_color(obs_data_t *d, const char *key)
{
	obs_data_item_t *item = obs_data_item_byname(d, key);
	long long out = 0xFFFFFFFF;
	if (!item)
		return out;

	if (obs_data_item_gettype(item) == OBS_DATA_NUMBER) {
		out = obs_data_item_get_int(item);
	} else if (obs_data_item_gettype(item) == OBS_DATA_STRING) {
		const char *s = obs_data_item_get_string(item);
		if (*s == '#')
			s++;
		unsigned long v = strtoul(s, NULL, 16);
		size_t len = strlen(s);
		unsigned a = 0xFF, r, g, b;
		if (len == 8) {
			a = (v >> 24) & 0xFF;
		}
		r = (v >> 16) & 0xFF;
		g = (v >> 8) & 0xFF;
		b = v & 0xFF;
		out = ((long long)a << 24) | (b << 16) | (g << 8) | r;
	}
	obs_data_item_release(&item);
	return out;
}

static enum gs_color_format parse_format(const char *s)
{
	if (!s || !*s || strcmp(s, "rgba16f") == 0)
		return GS_RGBA16F;
	if (strcmp(s, "rgba32f") == 0)
		return GS_RGBA32F;
	if (strcmp(s, "rgba8") == 0 || strcmp(s, "rgba") == 0)
		return GS_RGBA;
	if (strcmp(s, "r16f") == 0)
		return GS_R16F;
	return GS_UNKNOWN;
}

static bool parse_type(const char *s, enum fx_param_type *out)
{
	static const struct {
		const char *name;
		enum fx_param_type type;
	} map[] = {{"float", FX_FLOAT}, {"int", FX_INT},       {"bool", FX_BOOL},   {"color", FX_COLOR},
		   {"list", FX_LIST},   {"source", FX_SOURCE}, {"image", FX_IMAGE}, {"switch", FX_SWITCH}};
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
		if (strcmp(s, map[i].name) == 0) {
			*out = map[i].type;
			return true;
		}
	}
	return false;
}

/* ------------------------------------------------------------------------ */
/* parseo                                                                   */

static bool parse_param(struct fx_pack *pack, struct fx_param *p, obs_data_t *d, char **error)
{
	const char *id = obs_data_get_string(d, "id");
	if (!valid_identifier(id) || reserved_identifier(id)) {
		*error = fx_strdup_printf("parámetro con id inválido o reservado: '%s'", id);
		return false;
	}
	p->id = bstrdup(id);

	const char *type = obs_data_get_string(d, "type");
	if (!*type)
		type = "float";
	if (!parse_type(type, &p->type)) {
		*error = fx_strdup_printf("parámetro '%s': tipo desconocido '%s'", id, type);
		return false;
	}

	if (p->type == FX_SWITCH && pack->kind == FX_KIND_TRANSITION) {
		/* el atajo se registra en la fuente que tiene el filtro, y una transición ya tiene el suyo en OBS */
		*error = fx_strdup_printf("parámetro '%s': una transición no puede tener 'switch'", id);
		return false;
	}

	p->label = loc_string(d, "label");
	if (!p->label)
		p->label = bstrdup(id);
	p->group = loc_string(d, "group");
	p->tooltip = loc_string(d, "tooltip");
	p->suffix = loc_string(d, "suffix");
	p->hotkey = loc_string(d, "hotkey");
	p->settle = get_num(d, "settle", 0.0);

	bool is_int = p->type == FX_INT;
	p->min = get_num(d, "min", 0.0);
	p->max = get_num(d, "max", is_int ? 100.0 : 1.0);
	p->step = get_num(d, "step", is_int ? 1.0 : 0.01);
	if (p->max < p->min) {
		double t = p->min;
		p->min = p->max;
		p->max = t;
	}

	switch (p->type) {
	case FX_BOOL:
	case FX_SWITCH:
		p->def = obs_data_get_bool(d, "default") ? 1.0 : 0.0;
		break;
	case FX_COLOR:
		p->def_color = fx_parse_color(d, "default");
		break;
	case FX_SOURCE:
		p->def_str = bstrdup(obs_data_get_string(d, "default"));
		break;
	case FX_IMAGE:
		p->def_str = fx_pack_path(pack, obs_data_get_string(d, "default"));
		break;
	default:
		p->def = get_num(d, "default", p->min);
		break;
	}

	if (p->type == FX_LIST) {
		obs_data_array_t *opts = obs_data_get_array(d, "options");
		size_t n = obs_data_array_count(opts);
		if (!n) {
			obs_data_array_release(opts);
			*error = fx_strdup_printf("parámetro '%s': una lista necesita 'options'", id);
			return false;
		}
		p->options = bzalloc(sizeof(struct fx_option) * n);
		p->option_count = n;
		for (size_t i = 0; i < n; i++) {
			obs_data_t *o = obs_data_array_item(opts, i);
			p->options[i].label = loc_string(o, "label");
			if (!p->options[i].label)
				p->options[i].label = bstrdup("?");
			p->options[i].value = obs_data_get_double(o, "value");
			obs_data_release(o);
		}
		obs_data_array_release(opts);
	}
	return true;
}

static bool is_prev(const char *texture)
{
	return strncmp(texture, FX_PREV_PREFIX, strlen(FX_PREV_PREFIX)) == 0;
}

/* las imágenes que da OBS: dependen de si el pack es un filtro o una transición */
static bool is_scene_texture(const struct fx_pack *pack, const char *name)
{
	if (pack->kind == FX_KIND_TRANSITION)
		return strcmp(name, FX_SOURCE_A_TEXTURE) == 0 || strcmp(name, FX_SOURCE_B_TEXTURE) == 0;
	return strcmp(name, FX_SOURCE_TEXTURE) == 0 || strcmp(name, FX_SOURCE_FULL_TEXTURE) == 0;
}

static bool texture_name_known(const struct fx_pack *pack, size_t pass_idx, const char *name)
{
	/* puede nombrar un pase posterior: se revisa al final, en link_history */
	if (is_prev(name))
		return true;
	if (is_scene_texture(pack, name))
		return true;
	for (size_t j = 0; j < pass_idx; j++)
		if (strcmp(pack->passes[j].output, name) == 0)
			return true;
	return false;
}

static bool parse_pass(struct fx_pack *pack, size_t idx, obs_data_t *d, char **error)
{
	struct fx_pass *p = &pack->passes[idx];
	const char *effect = obs_data_get_string(d, "effect");
	if (!*effect) {
		*error = fx_strdup_printf("pase %zu: falta 'effect'", idx);
		return false;
	}
	p->effect = bstrdup(effect);

	char *full = fx_pack_path(pack, effect);
	bool exists = os_file_exists(full);
	bfree(full);
	if (!exists) {
		*error = fx_strdup_printf("pase %zu: no existe '%s'", idx, effect);
		return false;
	}

	const char *tech = obs_data_get_string(d, "technique");
	p->technique = bstrdup(*tech ? tech : "Draw");

	const char *out = obs_data_get_string(d, "output");
	p->output = *out ? bstrdup(out) : fx_strdup_printf("pass%zu", idx);
	if (is_scene_texture(pack, p->output)) {
		*error = fx_strdup_printf("pase %zu: '%s' es un nombre reservado", idx, p->output);
		return false;
	}

	double scale = get_num(d, "scale", 1.0);
	if (scale < 0.05)
		scale = 0.05;
	if (scale > 4.0)
		scale = 4.0;
	p->scale = (float)scale;

	p->format = parse_format(obs_data_get_string(d, "format"));
	if (p->format == GS_UNKNOWN) {
		*error = fx_strdup_printf("pase %zu: formato desconocido (usa rgba16f, rgba32f, rgba8 o r16f)", idx);
		return false;
	}

	obs_data_t *inputs = obs_data_get_obj(d, "inputs");
	size_t n = 0;
	for (obs_data_item_t *it = inputs ? obs_data_first(inputs) : NULL; it; obs_data_item_next(&it))
		n++;

	if (n > GS_MAX_TEXTURES) {
		/* OBS guarda las texturas de un pase en un arreglo de este tamaño y no revisa si caben */
		*error = fx_strdup_printf("pase %zu: %zu entradas; OBS admite %d texturas por pase", idx, n,
					  GS_MAX_TEXTURES);
		obs_data_release(inputs);
		return false;
	}

	if (n == 0 && idx == 0 && pack->kind == FX_KIND_TRANSITION) {
		/* por defecto, el primer pase de una transición recibe las dos escenas */
		static const char *scenes[] = {FX_SOURCE_A_TEXTURE, FX_SOURCE_B_TEXTURE};
		p->inputs = bzalloc(sizeof(struct fx_input) * 2);
		p->input_count = 2;
		for (size_t i = 0; i < 2; i++) {
			p->inputs[i].uniform = bstrdup(scenes[i]);
			p->inputs[i].texture = bstrdup(scenes[i]);
		}
	} else if (n == 0) {
		/* por defecto: image = salida del pase anterior (o la fuente) */
		p->inputs = bzalloc(sizeof(struct fx_input));
		p->input_count = 1;
		p->inputs[0].uniform = bstrdup("image");
		p->inputs[0].texture = bstrdup(idx ? pack->passes[idx - 1].output : FX_SOURCE_TEXTURE);
	} else {
		p->inputs = bzalloc(sizeof(struct fx_input) * n);
		size_t i = 0;
		for (obs_data_item_t *it = obs_data_first(inputs); it; obs_data_item_next(&it)) {
			const char *uni = obs_data_item_get_name(it);
			const char *tex = obs_data_item_get_string(it);
			if (!valid_identifier(uni) || !texture_name_known(pack, idx, tex)) {
				*error = fx_strdup_printf("pase %zu: entrada '%s' -> '%s' inválida "
							  "(debe ser %s o la salida de un pase anterior)",
							  idx, uni, tex,
							  pack->kind == FX_KIND_TRANSITION ? "'source_a', 'source_b'"
											   : "'source'");
				obs_data_item_release(&it);
				obs_data_release(inputs);
				p->input_count = i;
				return false;
			}
			p->inputs[i].uniform = bstrdup(uni);
			p->inputs[i].texture = bstrdup(tex);
			i++;
		}
		p->input_count = i;
	}
	obs_data_release(inputs);
	return true;
}

/* Marca los pases cuyo cuadro anterior se lee. El último dibuja directo en la salida: no se guarda. */
static bool link_history(struct fx_pack *pack, char **error)
{
	for (size_t i = 0; i < pack->pass_count; i++) {
		const struct fx_pass *p = &pack->passes[i];
		for (size_t k = 0; k < p->input_count; k++) {
			if (!is_prev(p->inputs[k].texture))
				continue;
			size_t j = fx_pack_find_output(pack, p->inputs[k].texture + strlen(FX_PREV_PREFIX));
			if (j + 1 >= pack->pass_count) {
				*error = fx_strdup_printf("pase %zu: '%s' debe nombrar la salida de un pase que no sea "
							  "el último",
							  i, p->inputs[k].texture);
				return false;
			}
			pack->passes[j].keep_prev = true;
		}
	}
	return true;
}

struct fx_pack *fx_pack_load(const char *dir, char **error)
{
	char *err = NULL;
	struct fx_pack *pack = NULL;
	struct dstr path = {0};
	dstr_printf(&path, "%s/%s", dir, FX_MANIFEST_NAME);

	obs_data_t *root = obs_data_create_from_json_file(path.array);
	if (!root) {
		err = fx_strdup_printf("no se pudo leer %s (¿JSON inválido?)", path.array);
		goto done;
	}

	pack = bzalloc(sizeof(*pack));
	pack->dir = bstrdup(dir);

	const char *id = obs_data_get_string(root, "id");
	if (!*id) {
		err = fx_strdup_printf("%s: falta 'id'", path.array);
		goto done;
	}
	pack->id = bstrdup(id);
	const char *type = obs_data_get_string(root, "type");
	if (strcmp(type, "transition") == 0) {
		pack->kind = FX_KIND_TRANSITION;
	} else if (*type && strcmp(type, "filter") != 0) {
		err = fx_strdup_printf("tipo de pack desconocido '%s' (usa filter o transition)", type);
		goto done;
	}
	pack->name = loc_string(root, "name");
	if (!pack->name)
		pack->name = bstrdup(id);
	pack->version = bstrdup(obs_data_get_string(root, "version"));
	pack->author = bstrdup(obs_data_get_string(root, "author"));
	pack->description = loc_string(root, "description");

	/* parámetros */
	obs_data_array_t *params = obs_data_get_array(root, "params");
	pack->param_count = obs_data_array_count(params);
	pack->params = bzalloc(sizeof(struct fx_param) * (pack->param_count ? pack->param_count : 1));
	for (size_t i = 0; i < pack->param_count && !err; i++) {
		obs_data_t *pd = obs_data_array_item(params, i);
		parse_param(pack, &pack->params[i], pd, &err);
		obs_data_release(pd);
		for (size_t j = 0; j < i && !err; j++)
			if (strcmp(pack->params[j].id, pack->params[i].id) == 0)
				err = fx_strdup_printf("parámetro duplicado '%s'", pack->params[i].id);
	}
	obs_data_array_release(params);
	if (err)
		goto done;

	/* pases */
	obs_data_array_t *passes = obs_data_get_array(root, "passes");
	pack->pass_count = obs_data_array_count(passes);
	if (!pack->pass_count) {
		obs_data_array_release(passes);
		err = bstrdup("el pack no declara ningún pase");
		goto done;
	}
	pack->passes = bzalloc(sizeof(struct fx_pass) * pack->pass_count);
	for (size_t i = 0; i < pack->pass_count && !err; i++) {
		obs_data_t *pd = obs_data_array_item(passes, i);
		parse_pass(pack, i, pd, &err);
		obs_data_release(pd);
	}
	obs_data_array_release(passes);
	if (err || !link_history(pack, &err))
		goto done;

	/* presets */
	obs_data_array_t *presets = obs_data_get_array(root, "presets");
	pack->preset_count = obs_data_array_count(presets);
	if (pack->preset_count)
		pack->presets = bzalloc(sizeof(struct fx_preset) * pack->preset_count);
	for (size_t i = 0; i < pack->preset_count; i++) {
		obs_data_t *pd = obs_data_array_item(presets, i);
		pack->presets[i].name = loc_string(pd, "name");
		if (!pack->presets[i].name)
			pack->presets[i].name = fx_strdup_printf("Preset %zu", i + 1);
		pack->presets[i].values = obs_data_get_obj(pd, "values");
		if (!pack->presets[i].values)
			pack->presets[i].values = obs_data_create();
		obs_data_release(pd);
	}
	obs_data_array_release(presets);

done:
	obs_data_release(root);
	dstr_free(&path);
	if (err) {
		fx_pack_free(pack);
		pack = NULL;
		if (error)
			*error = err;
		else
			bfree(err);
	}
	return pack;
}

void fx_pack_free(struct fx_pack *pack)
{
	if (!pack)
		return;
	for (size_t i = 0; i < pack->param_count; i++) {
		struct fx_param *p = &pack->params[i];
		bfree(p->id);
		bfree(p->label);
		bfree(p->group);
		bfree(p->tooltip);
		bfree(p->suffix);
		bfree(p->hotkey);
		bfree(p->def_str);
		for (size_t j = 0; j < p->option_count; j++)
			bfree(p->options[j].label);
		bfree(p->options);
	}
	bfree(pack->params);
	for (size_t i = 0; i < pack->pass_count; i++) {
		struct fx_pass *p = &pack->passes[i];
		bfree(p->effect);
		bfree(p->technique);
		bfree(p->output);
		for (size_t j = 0; j < p->input_count; j++) {
			bfree(p->inputs[j].uniform);
			bfree(p->inputs[j].texture);
		}
		bfree(p->inputs);
	}
	bfree(pack->passes);
	for (size_t i = 0; i < pack->preset_count; i++) {
		bfree(pack->presets[i].name);
		obs_data_release(pack->presets[i].values);
	}
	bfree(pack->presets);
	bfree(pack->id);
	bfree(pack->name);
	bfree(pack->version);
	bfree(pack->author);
	bfree(pack->description);
	bfree(pack->dir);
	bfree(pack);
}

const struct fx_param *fx_pack_find_param(const struct fx_pack *pack, const char *id)
{
	for (size_t i = 0; pack && i < pack->param_count; i++)
		if (strcmp(pack->params[i].id, id) == 0)
			return &pack->params[i];
	return NULL;
}

/* un pack usa a lo más un interruptor con atajo: el primero */
const struct fx_param *fx_pack_find_switch(const struct fx_pack *pack, size_t *index)
{
	for (size_t i = 0; pack && i < pack->param_count; i++) {
		if (pack->params[i].type == FX_SWITCH) {
			if (index)
				*index = i;
			return &pack->params[i];
		}
	}
	return NULL;
}

/* índice del pase que produce name, o pass_count */
size_t fx_pack_find_output(const struct fx_pack *pack, const char *name)
{
	size_t i = 0;
	while (i < pack->pass_count && strcmp(pack->passes[i].output, name) != 0)
		i++;
	return i;
}

const struct fx_preset *fx_pack_find_preset(const struct fx_pack *pack, const char *name)
{
	for (size_t i = 0; pack && name && i < pack->preset_count; i++)
		if (strcmp(pack->presets[i].name, name) == 0)
			return &pack->presets[i];
	return NULL;
}

void fx_pack_set_defaults(const struct fx_pack *pack, obs_data_t *settings)
{
	for (size_t i = 0; pack && i < pack->param_count; i++) {
		const struct fx_param *p = &pack->params[i];
		char *key = fx_pack_key(pack, p->id);
		switch (p->type) {
		case FX_FLOAT:
		case FX_LIST:
			obs_data_set_default_double(settings, key, p->def);
			break;
		case FX_INT:
			obs_data_set_default_int(settings, key, (long long)llround(p->def));
			break;
		case FX_BOOL:
		case FX_SWITCH:
			obs_data_set_default_bool(settings, key, p->def != 0.0);
			break;
		case FX_COLOR:
			obs_data_set_default_int(settings, key, p->def_color);
			break;
		case FX_SOURCE:
		case FX_IMAGE:
			obs_data_set_default_string(settings, key, p->def_str ? p->def_str : "");
			break;
		}
		bfree(key);
	}
}

/* Huella de los archivos del pack: cambia cuando editas el manifiesto o
 * cualquier .effect, y dispara la recarga en caliente. */
static uint64_t hash_file(uint64_t h, const char *path)
{
	struct stat st;
	uint64_t f = 1469598103934665603ULL;
	if (os_stat(path, &st) == 0) {
		uint64_t parts[2] = {(uint64_t)st.st_mtime, (uint64_t)st.st_size};
		const unsigned char *b = (const unsigned char *)parts;
		for (size_t i = 0; i < sizeof(parts); i++) {
			f ^= b[i];
			f *= 1099511628211ULL;
		}
	}
	for (const char *c = path; *c; c++) {
		f ^= (unsigned char)*c;
		f *= 1099511628211ULL;
	}
	return h ^ f;
}

static uint64_t hash_dir(uint64_t h, const char *root, int depth)
{
	os_dir_t *dir = os_opendir(root);
	if (!dir)
		return h;
	struct os_dirent *ent;
	while ((ent = os_readdir(dir)) != NULL) {
		if (ent->d_name[0] == '.')
			continue;
		struct dstr path = {0};
		dstr_printf(&path, "%s/%s", root, ent->d_name);
		if (ent->directory) {
			if (depth > 0)
				h = hash_dir(h, path.array, depth - 1);
		} else {
			h = hash_file(h, path.array);
		}
		dstr_free(&path);
	}
	os_closedir(dir);
	return h;
}

uint64_t fx_dir_signature(const char *dir)
{
	if (!dir || !*dir)
		return 0;
	/* el orden de os_readdir no importa: XOR-mezcla por archivo */
	return hash_dir(14695981039346656037ULL, dir, 2);
}

/* ------------------------------------------------------------------------ */
/* registro                                                                 */

struct fx_entry {
	char *id, *name, *dir;
	enum fx_pack_kind kind;
	bool user;
};

static struct {
	pthread_mutex_t lock;
	bool initialized;
	char *builtin_dir, *user_dir;
	struct fx_entry *entries;
	size_t count;
} reg;

static void clear_entries(void)
{
	for (size_t i = 0; i < reg.count; i++) {
		bfree(reg.entries[i].id);
		bfree(reg.entries[i].name);
		bfree(reg.entries[i].dir);
	}
	bfree(reg.entries);
	reg.entries = NULL;
	reg.count = 0;
}

static void add_entry(const struct fx_pack *pack, bool user)
{
	for (size_t i = 0; i < reg.count; i++) {
		if (strcmp(reg.entries[i].id, pack->id) == 0) {
			/* un pack del usuario reemplaza al incluido */
			bfree(reg.entries[i].name);
			bfree(reg.entries[i].dir);
			reg.entries[i].name = bstrdup(pack->name);
			reg.entries[i].dir = bstrdup(pack->dir);
			reg.entries[i].kind = pack->kind;
			reg.entries[i].user = user;
			return;
		}
	}
	reg.entries = brealloc(reg.entries, sizeof(struct fx_entry) * (reg.count + 1));
	struct fx_entry *e = &reg.entries[reg.count++];
	e->id = bstrdup(pack->id);
	e->name = bstrdup(pack->name);
	e->dir = bstrdup(pack->dir);
	e->kind = pack->kind;
	e->user = user;
}

static void scan_dir(const char *root, bool user)
{
	if (!root || !*root)
		return;
	os_dir_t *dir = os_opendir(root);
	if (!dir)
		return;

	struct os_dirent *ent;
	while ((ent = os_readdir(dir)) != NULL) {
		if (!ent->directory || ent->d_name[0] == '.')
			continue;
		struct dstr sub = {0};
		dstr_printf(&sub, "%s/%s", root, ent->d_name);

		struct dstr manifest = {0};
		dstr_printf(&manifest, "%s/%s", sub.array, FX_MANIFEST_NAME);
		if (os_file_exists(manifest.array)) {
			char *err = NULL;
			struct fx_pack *pack = fx_pack_load(sub.array, &err);
			if (pack) {
				add_entry(pack, user);
				fx_pack_free(pack);
			} else {
				blog(LOG_WARNING, "[schnusky-fx] pack ignorado en %s: %s", sub.array, err);
				bfree(err);
			}
		}
		dstr_free(&manifest);
		dstr_free(&sub);
	}
	os_closedir(dir);
}

void fx_registry_init(const char *builtin_dir, const char *user_dir)
{
	if (!reg.initialized) {
		pthread_mutex_init(&reg.lock, NULL);
		reg.initialized = true;
	}
	pthread_mutex_lock(&reg.lock);
	bfree(reg.builtin_dir);
	bfree(reg.user_dir);
	reg.builtin_dir = builtin_dir ? bstrdup(builtin_dir) : NULL;
	reg.user_dir = user_dir ? bstrdup(user_dir) : NULL;
	pthread_mutex_unlock(&reg.lock);
	fx_registry_rescan();
}

void fx_registry_free(void)
{
	if (!reg.initialized)
		return;
	pthread_mutex_lock(&reg.lock);
	clear_entries();
	bfree(reg.builtin_dir);
	bfree(reg.user_dir);
	reg.builtin_dir = reg.user_dir = NULL;
	pthread_mutex_unlock(&reg.lock);
	pthread_mutex_destroy(&reg.lock);
	reg.initialized = false;
}

void fx_registry_rescan(void)
{
	pthread_mutex_lock(&reg.lock);
	clear_entries();
	scan_dir(reg.builtin_dir, false);
	scan_dir(reg.user_dir, true);
	blog(LOG_INFO, "[schnusky-fx] %zu pack(s) disponibles", reg.count);
	pthread_mutex_unlock(&reg.lock);
}

size_t fx_registry_count(void)
{
	pthread_mutex_lock(&reg.lock);
	size_t n = reg.count;
	pthread_mutex_unlock(&reg.lock);
	return n;
}

void fx_registry_enum(enum fx_pack_kind kind, fx_registry_cb cb, void *param)
{
	pthread_mutex_lock(&reg.lock);
	for (size_t i = 0; i < reg.count; i++)
		if (reg.entries[i].kind == kind)
			cb(param, reg.entries[i].id, reg.entries[i].name, reg.entries[i].user);
	pthread_mutex_unlock(&reg.lock);
}

char *fx_registry_dir_for(const char *id)
{
	char *dir = NULL;
	if (!id || !*id)
		return NULL;
	pthread_mutex_lock(&reg.lock);
	for (size_t i = 0; i < reg.count; i++) {
		if (strcmp(reg.entries[i].id, id) == 0) {
			dir = bstrdup(reg.entries[i].dir);
			break;
		}
	}
	pthread_mutex_unlock(&reg.lock);
	return dir;
}

const char *fx_registry_user_dir(void)
{
	return reg.user_dir ? reg.user_dir : "";
}
