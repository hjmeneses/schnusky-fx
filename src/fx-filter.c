/*
 * Schnusky FX Engine — filtro y transición multipase que ejecutan packs.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Flujo por cuadro:
 *   1. La fuente de destino se renderiza a una textura ("source_full"); con
 *      resolución de proceso se reduce a mitades y esa copia es "source".
 *   2. Las texturas de parámetros (otras fuentes, imágenes) se preparan.
 *   3. Cada pase del pack dibuja a su propia textura (con su escala y
 *      formato); el último pase dibuja directamente en la salida.
 *
 * La transición hace lo mismo, pero en el paso 1 OBS le entrega las dos
 * escenas ("source_a" y "source_b") y los pases leen transition_time.
 *
 * Uniforms que el motor llena automáticamente si el .effect los declara:
 *   uv_size, uv_pixel_interval   tamaño del pase actual
 *   source_size                  tamaño de la fuente original
 *   elapsed_time                 segundos desde que se creó el filtro
 *   <tex>_texel, <tex>_size      para cada textura enlazada
 *   <tex>_valid                  1.0 si la textura opcional existe
 *   frame_time                   segundos desde el cuadro anterior de este filtro
 *   <interruptor>_time           segundos desde que cambió el interruptor
 *   <interruptor>_before         segundos que duró el estado anterior
 *   transition_time              avance de la transición, de 0 a 1
 */
#include <obs-module.h>
#include <graphics/image-file.h>
#include <graphics/vec2.h>
#include <graphics/vec3.h>
#include <graphics/vec4.h>
#include <util/dstr.h>
#include <util/platform.h>
#include <util/threading.h>

#include <math.h>
#include <string.h>

#include "pack.h"
#include "source-color.h"

#define S_PACK "pack"
#define S_PRESET "preset"
#define S_MAX_RES "max_resolution"
#define S_DEPTH_LAYOUT "depth_layout"
#define DEFAULT_PACK "optical-bokeh"
#define DEFAULT_TRANSITION "spinning-emblem"
#define GROUP_PREFIX "grp."
#define HOT_RELOAD_INTERVAL 0.75f
#define RELEASE_AFTER 10.0f /* segundos sin dibujarse antes de soltar la memoria de video */
/* un interruptor que no ha cambiado desde que se cargó: la animación ya terminó */
#define SWITCH_SETTLED 1.0e6f
#define T(s) obs_module_text(s)

struct fx_value {
	/* lado de settings (protegido por lock) */
	double num;
	long long color;
	char *str;
	float since;  /* interruptor: segundos desde el último cambio */
	float before; /* interruptor: lo que duró el estado anterior */
	bool known;   /* interruptor: ya se leyó una vez */

	/* runtime: solo se toca en el hilo de gráficos */
	obs_weak_source_t *weak;
	char *weak_name;
	gs_texrender_t *tr;
	gs_image_file_ex_t image;
	char *image_path;
	gs_texture_t *tex;
};

struct fx_trash {
	struct fx_value *values;
	size_t count;
	struct fx_trash *next;
};

/* un video que trae su mapa de profundidad en gris (blanco = cerca) en la otra mitad */
enum depth_layout { DEPTH_NONE = 0, DEPTH_RIGHT = 1, DEPTH_BELOW = 2 };

struct fx_filter {
	obs_source_t *context;
	enum fx_pack_kind kind; /* filtro o transición: es la misma estructura */
	pthread_mutex_t lock;

	char *pack_id;
	char *pack_dir; /* se conserva aunque el manifiesto falle */
	struct fx_pack *pack;
	struct fx_value *values;
	uint64_t signature;
	char *status; /* NULL = OK */

	/* runtime */
	bool compile_dirty;
	bool compiled_ok;
	gs_effect_t **effects;
	gs_texrender_t **pass_tr;
	gs_texrender_t **prev_tr; /* cuadro anterior de los pases con keep_prev */
	bool *drawn, *prev_ok;    /* pass_tr / prev_tr tienen algo dibujado */
	size_t runtime_passes;
	gs_texrender_t *src_tr;
	gs_texrender_t *out_tr;     /* salida reducida, con resolución de proceso */
	gs_texrender_t *down_tr[8]; /* cadena de reducciones de la fuente */
	gs_texture_t *full_tex;     /* fuente a tamaño original, solo durante fx_render */
	struct fx_trash *trash;
	int max_res; /* lado corto máximo de proceso; 0 = original */

	/* video con su profundidad al lado (enum depth_layout) */
	int depth_layout;
	gs_texrender_t *half_tr[2]; /* imagen y profundidad, ya separadas */
	gs_texture_t *split_depth;  /* solo durante fx_render */

	/* transición */
	gs_texture_t *scene[2]; /* las dos escenas, solo durante el dibujo */
	gs_texture_t *blank;    /* transparente, por si falta una de las dos */
	float progress;
	bool restart;      /* empezó otra: sin memoria de la anterior */
	bool images_dirty; /* imágenes por cargar antes de que haga falta dibujarlas */

	/* la copia que OBS hace para la vista previa de Propiedades (ver preview_tick) */
	bool preview, preview_button;
	obs_weak_source_t *preview_scene[2];
	gs_texrender_t *preview_tr[2];
	float preview_time, preview_search;

	float elapsed;
	float check_timer;

	/* memoria: avanza una vez por tick aunque OBS dibuje la fuente varias veces */
	uint64_t tick_id, render_tick;
	float since_render, frame_time;

	/* texturas sin usar: se sueltan solas (ver release_unused) */
	bool holds_textures, holds_passes;
	float since_passes; /* segundos desde que se dibujaron los pases intermedios */

	/* atajo del interruptor; se registra en la fuente: OBS carga los filtros como privados */
	pthread_mutex_t hotkey_lock;
	obs_weak_source_t *parent;
	obs_hotkey_id hotkey;
	char *hotkey_text;
};

/* ------------------------------------------------------------------------ */
/* valores y recursos                                                       */

static void free_value_runtime(struct fx_value *v)
{
	obs_weak_source_release(v->weak);
	v->weak = NULL;
	bfree(v->weak_name);
	v->weak_name = NULL;
	gs_texrender_destroy(v->tr);
	v->tr = NULL;
	gs_image_file_ex_free(&v->image);
	memset(&v->image, 0, sizeof(v->image));
	bfree(v->image_path);
	v->image_path = NULL;
	v->tex = NULL;
}

/* requiere contexto de gráficos */
static void free_values(struct fx_value *values, size_t count)
{
	for (size_t i = 0; values && i < count; i++) {
		free_value_runtime(&values[i]);
		bfree(values[i].str);
	}
	bfree(values);
}

/* requiere contexto de gráficos */
static void empty_trash(struct fx_filter *f)
{
	while (f->trash) {
		struct fx_trash *t = f->trash;
		f->trash = t->next;
		free_values(t->values, t->count);
		bfree(t);
	}
}

/* los valores viejos se liberan en el hilo de gráficos, no aquí */
static void trash_values(struct fx_filter *f)
{
	if (!f->values)
		return;
	struct fx_trash *t = bzalloc(sizeof(*t));
	t->values = f->values;
	t->count = f->pack ? f->pack->param_count : 0;
	t->next = f->trash;
	f->trash = t;
	f->values = NULL;
}

static void free_runtime(struct fx_filter *f)
{
	for (size_t i = 0; i < f->runtime_passes; i++) {
		gs_effect_destroy(f->effects[i]);
		gs_texrender_destroy(f->pass_tr[i]);
		gs_texrender_destroy(f->prev_tr[i]);
	}
	bfree(f->effects);
	bfree(f->pass_tr);
	bfree(f->prev_tr);
	bfree(f->drawn);
	bfree(f->prev_ok);
	f->effects = NULL;
	f->pass_tr = NULL;
	f->prev_tr = NULL;
	f->drawn = NULL;
	f->prev_ok = NULL;
	f->runtime_passes = 0;
	f->compiled_ok = false;
}

/* Vacía un texrender: la textura se vuelve a crear sola cuando se dibuje en él */
static void drop_texture(gs_texrender_t **tr, enum gs_color_format format)
{
	if (!*tr)
		return;
	gs_texrender_destroy(*tr);
	*tr = gs_texrender_create(format, GS_ZS_NONE);
}

/* Suelta la memoria de video que lleva rato sin usarse: toda si el filtro no se dibuja (otra escena, fuente
 * oculta, filtro apagado), o solo la de los pases si el interruptor del pack está apagado. Los efectos
 * compilados se quedan: ocupan poco y compilarlos otra vez sí se notaría al volver.
 * Requiere contexto de gráficos y lock. */
static void release_unused(struct fx_filter *f)
{
	const bool all = f->holds_textures && f->since_render > RELEASE_AFTER;
	if (f->holds_passes && (all || f->since_passes > RELEASE_AFTER)) {
		/* cambió el pack sin dibujarse: estos pases son del anterior, y al volver se compila de todos modos */
		if (f->compile_dirty || !f->pack)
			free_runtime(f);
		for (size_t i = 0; i < f->runtime_passes; i++) {
			drop_texture(&f->pass_tr[i], f->pack->passes[i].format);
			drop_texture(&f->prev_tr[i], f->pack->passes[i].format);
			f->drawn[i] = false;
			f->prev_ok[i] = false;
		}
		f->holds_passes = false;
	}
	if (!all)
		return;
	empty_trash(f);
	drop_texture(&f->src_tr, GS_RGBA);
	drop_texture(&f->out_tr, GS_RGBA);
	for (size_t k = 0; k < 2; k++)
		drop_texture(&f->half_tr[k], GS_RGBA);
	for (size_t k = 0; k < 8; k++)
		drop_texture(&f->down_tr[k], GS_RGBA);
	for (size_t i = 0; f->pack && f->values && i < f->pack->param_count; i++)
		drop_texture(&f->values[i].tr, GS_RGBA);
	f->holds_textures = false;
}

static void set_status(struct fx_filter *f, const char *status)
{
	bfree(f->status);
	f->status = status ? bstrdup(status) : NULL;
}

/* ------------------------------------------------------------------------ */
/* settings                                                                 */

static void read_values(struct fx_filter *f, obs_data_t *settings)
{
	struct fx_pack *pack = f->pack;
	for (size_t i = 0; i < pack->param_count; i++) {
		const struct fx_param *p = &pack->params[i];
		struct fx_value *v = &f->values[i];
		char *key = fx_pack_key(pack, p->id);
		switch (p->type) {
		case FX_FLOAT:
		case FX_LIST:
			v->num = obs_data_get_double(settings, key);
			break;
		case FX_INT:
			v->num = (double)obs_data_get_int(settings, key);
			break;
		case FX_BOOL:
			v->num = obs_data_get_bool(settings, key) ? 1.0 : 0.0;
			break;
		case FX_SWITCH: {
			double on = obs_data_get_bool(settings, key) ? 1.0 : 0.0;
			if (!v->known) {
				v->since = v->before = SWITCH_SETTLED;
			} else if (on != v->num) {
				v->before = v->since;
				v->since = 0.0f;
			}
			v->known = true;
			v->num = on;
			break;
		}
		case FX_COLOR:
			v->color = obs_data_get_int(settings, key);
			break;
		case FX_SOURCE:
		case FX_IMAGE:
			bfree(v->str);
			v->str = bstrdup(obs_data_get_string(settings, key));
			break;
		}
		bfree(key);
	}
}

/* lock tomado */
static void apply_settings(struct fx_filter *f, obs_data_t *settings, bool force_reload)
{
	const char *pack_id = obs_data_get_string(settings, S_PACK);
	f->max_res = (int)obs_data_get_int(settings, S_MAX_RES);
	f->depth_layout = (int)obs_data_get_int(settings, S_DEPTH_LAYOUT);
	bool changed = force_reload || !f->pack_id || strcmp(f->pack_id, pack_id) != 0;

	if (changed) {
		char *err = NULL;
		char *dir = fx_registry_dir_for(pack_id);
		struct fx_pack *pack = NULL;
		if (dir)
			pack = fx_pack_load(dir, &err);
		else {
			struct dstr d = {0};
			dstr_printf(&d, "%s '%s'", T("Status.PackNotFound"), pack_id);
			err = d.array;
		}
		if (pack && pack->kind != f->kind) {
			struct dstr d = {0};
			dstr_printf(&d, "'%s': %s", pack_id, T("Status.WrongKind"));
			err = d.array;
			fx_pack_free(pack);
			pack = NULL;
		}
		bfree(f->pack_dir);
		f->pack_dir = dir;

		trash_values(f);
		fx_pack_free(f->pack);
		f->pack = pack;
		bfree(f->pack_id);
		f->pack_id = bstrdup(pack_id);
		f->compile_dirty = true;
		f->signature = fx_dir_signature(f->pack_dir);
		set_status(f, err);
		if (err)
			blog(LOG_WARNING, "[schnusky-fx] %s", err);
		bfree(err);

		if (pack)
			f->values = bzalloc(sizeof(struct fx_value) * (pack->param_count ? pack->param_count : 1));
	}

	if (f->pack) {
		fx_pack_set_defaults(f->pack, settings);
		read_values(f, settings);
		f->images_dirty = true;
	}
}

/* ------------------------------------------------------------------------ */
/* atajo del interruptor                                                    */

static void switch_hotkey(void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed)
{
	UNUSED_PARAMETER(id);
	UNUSED_PARAMETER(hotkey);
	struct fx_filter *f = data;
	if (!pressed)
		return;

	pthread_mutex_lock(&f->lock);
	const struct fx_param *p = fx_pack_find_switch(f->pack, NULL);
	char *key = p ? fx_pack_key(f->pack, p->id) : NULL;
	pthread_mutex_unlock(&f->lock);
	if (!key)
		return;

	/* por settings, para que el estado se guarde con la colección y se vea en las propiedades */
	obs_data_t *settings = obs_source_get_settings(f->context);
	obs_data_t *change = obs_data_create();
	obs_data_set_bool(change, key, !obs_data_get_bool(settings, key));
	obs_source_update(f->context, change);
	obs_source_update_properties(f->context);
	obs_data_release(change);
	obs_data_release(settings);
	bfree(key);
}

/* hotkey_lock tomado */
static void drop_hotkey(struct fx_filter *f)
{
	if (f->hotkey != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(f->hotkey);
	f->hotkey = OBS_INVALID_HOTKEY_ID;
	bfree(f->hotkey_text);
	f->hotkey_text = NULL;
}

/* Deja registrado el atajo del pack actual, o ninguno. Se llama sin f->lock: libobs llama a switch_hotkey
 * con su propio mutex tomado, y pedirlos en el orden contrario trabaría los dos hilos. */
static void sync_hotkey(struct fx_filter *f)
{
	char *text = NULL;
	pthread_mutex_lock(&f->lock);
	const struct fx_param *p = fx_pack_find_switch(f->pack, NULL);
	if (p) {
		struct dstr d = {0};
		dstr_printf(&d, "%s: %s", f->pack->name, p->hotkey ? p->hotkey : p->label);
		text = d.array;
	}
	pthread_mutex_unlock(&f->lock);

	pthread_mutex_lock(&f->hotkey_lock);
	obs_source_t *parent = obs_weak_source_get_source(f->parent);
	bool same = text && f->hotkey_text && strcmp(text, f->hotkey_text) == 0;
	if (!parent || !same)
		drop_hotkey(f);
	if (parent && text && !same) {
		f->hotkey = obs_hotkey_register_source(parent, "SchnuskyFX.Switch", text, switch_hotkey, f);
		f->hotkey_text = bstrdup(text);
	}
	obs_source_release(parent);
	pthread_mutex_unlock(&f->hotkey_lock);
	bfree(text);
}

static void set_parent(struct fx_filter *f, obs_source_t *parent)
{
	pthread_mutex_lock(&f->hotkey_lock);
	drop_hotkey(f);
	obs_weak_source_release(f->parent);
	f->parent = parent ? obs_source_get_weak_source(parent) : NULL;
	pthread_mutex_unlock(&f->hotkey_lock);
}

static void fx_filter_add(void *data, obs_source_t *parent)
{
	set_parent(data, parent);
	sync_hotkey(data);
}

static void fx_filter_remove(void *data, obs_source_t *parent)
{
	UNUSED_PARAMETER(parent);
	set_parent(data, NULL);
}

static void fx_update(void *data, obs_data_t *settings)
{
	struct fx_filter *f = data;
	pthread_mutex_lock(&f->lock);
	apply_settings(f, settings, false);
	pthread_mutex_unlock(&f->lock);
	sync_hotkey(f);
}

/* ------------------------------------------------------------------------ */
/* compilación                                                              */

static void compile_pack(struct fx_filter *f)
{
	f->compile_dirty = false;
	free_runtime(f);
	if (!f->pack)
		return;

	struct fx_pack *pack = f->pack;
	size_t n = pack->pass_count;
	f->effects = bzalloc(sizeof(gs_effect_t *) * n);
	f->pass_tr = bzalloc(sizeof(gs_texrender_t *) * n);
	f->prev_tr = bzalloc(sizeof(gs_texrender_t *) * n);
	f->drawn = bzalloc(sizeof(bool) * n);
	f->prev_ok = bzalloc(sizeof(bool) * n);
	f->runtime_passes = n;

	for (size_t i = 0; i < n; i++) {
		char *path = fx_pack_path(pack, pack->passes[i].effect);
		char *src = os_quick_read_utf8_file(path);
		char *errors = NULL;
		gs_effect_t *e = NULL;

		/* gs_effect_create (no _from_file): las versiones de archivo
		 * quedan en caché dentro de libobs y romperían el hot reload */
		if (src)
			e = gs_effect_create(src, path, &errors);

		if (!e) {
			struct dstr msg = {0};
			dstr_printf(&msg, "%s %s:\n%s", T("Status.CompileError"), pack->passes[i].effect,
				    errors ? errors : (src ? "?" : "no se pudo leer"));
			blog(LOG_WARNING, "[schnusky-fx] %s", msg.array);
			set_status(f, msg.array);
			dstr_free(&msg);
			bfree(errors);
			bfree(src);
			bfree(path);
			free_runtime(f);
			return;
		}
		f->effects[i] = e;
		if (i + 1 < n)
			f->pass_tr[i] = gs_texrender_create(pack->passes[i].format, GS_ZS_NONE);
		if (pack->passes[i].keep_prev)
			f->prev_tr[i] = gs_texrender_create(pack->passes[i].format, GS_ZS_NONE);
		bfree(errors);
		bfree(src);
		bfree(path);
	}

	f->compiled_ok = true;
	set_status(f, NULL);
	blog(LOG_INFO, "[schnusky-fx] pack '%s' compilado (%zu pases)", pack->id, n);
}

/* ------------------------------------------------------------------------ */
/* render                                                                   */

static void set_float(gs_effect_t *e, const char *name, float v)
{
	gs_eparam_t *p = gs_effect_get_param_by_name(e, name);
	if (p)
		gs_effect_set_float(p, v);
}

static void set_vec2(gs_effect_t *e, const char *name, float x, float y)
{
	gs_eparam_t *p = gs_effect_get_param_by_name(e, name);
	if (p) {
		struct vec2 v;
		vec2_set(&v, x, y);
		gs_effect_set_vec2(p, &v);
	}
}

/* blank: lo que se lee si no hay textura (sin ella, OpenGL da negro opaco y D3D transparente) */
static void bind_texture(gs_effect_t *e, const char *name, gs_texture_t *tex, gs_texture_t *blank)
{
	char buf[160];
	gs_eparam_t *p = gs_effect_get_param_by_name(e, name);
	if (p)
		gs_effect_set_texture(p, tex ? tex : blank);

	float w = tex ? (float)gs_texture_get_width(tex) : 1.0f;
	float h = tex ? (float)gs_texture_get_height(tex) : 1.0f;

	snprintf(buf, sizeof(buf), "%s_texel", name);
	set_vec2(e, buf, 1.0f / w, 1.0f / h);
	snprintf(buf, sizeof(buf), "%s_size", name);
	set_vec2(e, buf, w, h);
	snprintf(buf, sizeof(buf), "%s_valid", name);
	set_float(e, buf, tex ? 1.0f : 0.0f);
}

static void bind_params(struct fx_filter *f, gs_effect_t *e)
{
	struct fx_pack *pack = f->pack;
	for (size_t i = 0; i < pack->param_count; i++) {
		const struct fx_param *p = &pack->params[i];
		struct fx_value *v = &f->values[i];

		if (p->type == FX_SOURCE || p->type == FX_IMAGE) {
			bind_texture(e, p->id, v->tex, f->blank);
			continue;
		}

		if (p->type == FX_SWITCH) {
			char name[160];
			snprintf(name, sizeof(name), "%s_time", p->id);
			set_float(e, name, v->since);
			snprintf(name, sizeof(name), "%s_before", p->id);
			set_float(e, name, v->before);
		}

		gs_eparam_t *ep = gs_effect_get_param_by_name(e, p->id);
		if (!ep)
			continue;
		struct gs_effect_param_info info;
		gs_effect_get_param_info(ep, &info);

		if (p->type == FX_COLOR) {
			struct vec4 c;
			vec4_from_rgba(&c, (uint32_t)v->color);
			if (info.type == GS_SHADER_PARAM_VEC4) {
				gs_effect_set_vec4(ep, &c);
			} else if (info.type == GS_SHADER_PARAM_VEC3) {
				struct vec3 c3;
				vec3_set(&c3, c.x, c.y, c.z);
				gs_effect_set_vec3(ep, &c3);
			}
			continue;
		}

		/* el tipo lo decide el .effect: float, int o bool */
		switch (info.type) {
		case GS_SHADER_PARAM_FLOAT:
			gs_effect_set_float(ep, (float)v->num);
			break;
		case GS_SHADER_PARAM_INT:
			gs_effect_set_int(ep, (int)lround(v->num));
			break;
		case GS_SHADER_PARAM_BOOL:
			gs_effect_set_bool(ep, v->num != 0.0);
			break;
		default:
			break;
		}
	}
}

static gs_texture_t *render_into(gs_texrender_t *tr, obs_source_t *src, uint32_t w, uint32_t h, bool default_render)
{
	gs_texture_t *tex = NULL;
	const bool prev_linear = source_color_begin(src);
	gs_texrender_reset(tr);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	if (gs_texrender_begin(tr, w, h)) {
		struct vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
		if (default_render)
			obs_source_default_render(src);
		else
			obs_source_video_render(src);
		gs_texrender_end(tr);
		tex = gs_texrender_get_texture(tr);
	}
	gs_blend_state_pop();
	gs_set_linear_srgb(prev_linear);
	return tex;
}

static gs_texture_t *render_target(struct fx_filter *f, obs_source_t *target, obs_source_t *parent, uint32_t w,
				   uint32_t h)
{
	if (!f->src_tr)
		f->src_tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	uint32_t flags = obs_source_get_output_flags(target);
	bool custom = (flags & OBS_SOURCE_CUSTOM_DRAW) != 0;
	bool async = (flags & OBS_SOURCE_ASYNC) != 0;
	return render_into(f->src_tr, target, w, h, target == parent && !custom && !async);
}

/* Pasa una mitad del video (k = 0 la imagen, 1 la profundidad) a su propia textura de w x h, para que ningún pase
 * mezcle las dos al leer cerca de la costura. */
static gs_texture_t *take_half(struct fx_filter *f, int k, gs_texture_t *tex, uint32_t w, uint32_t h)
{
	if (!f->half_tr[k])
		f->half_tr[k] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_texture_t *half = NULL;
	const bool prev_srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	gs_texrender_reset(f->half_tr[k]);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	if (gs_texrender_begin(f->half_tr[k], w, h)) {
		const uint32_t x = k && f->depth_layout == DEPTH_RIGHT ? w : 0;
		const uint32_t y = k && f->depth_layout == DEPTH_BELOW ? h : 0;
		gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
		gs_effect_set_texture(gs_effect_get_param_by_name(def, "image"), tex);
		while (gs_effect_loop(def, "Draw"))
			gs_draw_sprite_subregion(tex, 0, x, y, w, h);
		gs_texrender_end(f->half_tr[k]);
		half = gs_texrender_get_texture(f->half_tr[k]);
	}
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(prev_srgb);
	return half;
}

/* el parámetro del Depth Contract */
static bool is_depth_map(const struct fx_param *p)
{
	return p->type == FX_IMAGE && strcmp(p->id, "depth_map") == 0;
}

static bool uses_depth(const struct fx_pack *pack)
{
	for (size_t i = 0; i < pack->param_count; i++)
		if (is_depth_map(&pack->params[i]))
			return true;
	return false;
}

/* Reduce tex (w x h) a pw x ph a mitades: cada paso bilineal a la mitad promedia
 * 2x2 exactos, así una luz pequeña no se pierde como en un salto de 3x. */
static gs_texture_t *downscale(struct fx_filter *f, gs_texture_t *tex, uint32_t w, uint32_t h, uint32_t pw, uint32_t ph)
{
	gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *img = gs_effect_get_param_by_name(def, "image");
	uint32_t cw = w, ch = h;
	for (size_t k = 0; k < 8 && tex && (cw != pw || ch != ph); k++) {
		uint32_t nw = cw / 2 >= pw ? cw / 2 : pw;
		uint32_t nh = ch / 2 >= ph ? ch / 2 : ph;
		if (!f->down_tr[k])
			f->down_tr[k] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		gs_texrender_reset(f->down_tr[k]);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		gs_texture_t *next = NULL;
		if (gs_texrender_begin(f->down_tr[k], nw, nh)) {
			gs_ortho(0.0f, (float)nw, 0.0f, (float)nh, -100.0f, 100.0f);
			gs_effect_set_texture(img, tex);
			while (gs_effect_loop(def, "Draw"))
				gs_draw_sprite(tex, 0, nw, nh);
			gs_texrender_end(f->down_tr[k]);
			next = gs_texrender_get_texture(f->down_tr[k]);
		}
		gs_blend_state_pop();
		tex = next;
		cw = nw;
		ch = nh;
	}
	return tex;
}

static void load_image_param(const struct fx_pack *pack, struct fx_value *v)
{
	char *path = fx_pack_path(pack, v->str ? v->str : "");
	if (!v->image_path || strcmp(v->image_path, path) != 0) {
		gs_image_file_ex_free(&v->image);
		memset(&v->image, 0, sizeof(v->image));
		bfree(v->image_path);
		v->image_path = bstrdup(path);
		if (*path) {
			gs_image_file_ex_init(&v->image, path, GS_IMAGE_ALPHA_PREMULTIPLY);
			gs_image_file_ex_init_texture(&v->image);
			if (!v->image.loaded)
				blog(LOG_WARNING, "[schnusky-fx] no se pudo cargar la imagen %s", path);
		}
	}
	if (v->image.loaded)
		v->tex = v->image.texture;
	bfree(path);
}

static void prepare_param_textures(struct fx_filter *f, obs_source_t *parent)
{
	struct fx_pack *pack = f->pack;
	for (size_t i = 0; i < pack->param_count; i++) {
		const struct fx_param *p = &pack->params[i];
		struct fx_value *v = &f->values[i];
		v->tex = NULL;

		if (p->type == FX_SOURCE) {
			const char *name = v->str ? v->str : "";
			if (!*name) {
				free_value_runtime(v);
				continue;
			}
			if (!v->weak_name || strcmp(v->weak_name, name) != 0) {
				obs_weak_source_release(v->weak);
				obs_source_t *s = obs_get_source_by_name(name);
				v->weak = s ? obs_source_get_weak_source(s) : NULL;
				obs_source_release(s);
				bfree(v->weak_name);
				v->weak_name = bstrdup(name);
			}
			obs_source_t *s = obs_weak_source_get_source(v->weak);
			if (!s)
				continue;
			/* evita recursión: no podemos muestrearnos a nosotros */
			if (s != parent && s != f->context) {
				uint32_t sw = obs_source_get_width(s);
				uint32_t sh = obs_source_get_height(s);
				if (sw && sh) {
					if (!v->tr)
						v->tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
					v->tex = render_into(v->tr, s, sw, sh, false);
				}
			}
			obs_source_release(s);

		} else if (f->split_depth && is_depth_map(p)) {
			/* un gris (R = G = d) cumple la fórmula del contrato: (R * 65280 + G * 255) / 65535 = d */
			v->tex = f->split_depth;
		} else if (p->type == FX_IMAGE) {
			load_image_param(pack, v);
		}
	}
}

static gs_texture_t *lookup_texture(struct fx_filter *f, size_t pass_idx, const char *name, gs_texture_t *src_tex,
				    gs_texture_t **outs)
{
	if (f->kind == FX_KIND_TRANSITION && strcmp(name, FX_SOURCE_A_TEXTURE) == 0)
		return f->scene[0];
	if (f->kind == FX_KIND_TRANSITION && strcmp(name, FX_SOURCE_B_TEXTURE) == 0)
		return f->scene[1];
	if (strcmp(name, FX_SOURCE_TEXTURE) == 0)
		return src_tex;
	if (strcmp(name, FX_SOURCE_FULL_TEXTURE) == 0)
		return f->full_tex;
	if (strncmp(name, FX_PREV_PREFIX, strlen(FX_PREV_PREFIX)) == 0) {
		size_t j = fx_pack_find_output(f->pack, name + strlen(FX_PREV_PREFIX));
		return j < f->runtime_passes && f->prev_ok[j] ? gs_texrender_get_texture(f->prev_tr[j]) : NULL;
	}
	for (size_t j = pass_idx; j-- > 0;)
		if (strcmp(f->pack->passes[j].output, name) == 0)
			return outs[j];
	return NULL;
}

static void setup_pass(struct fx_filter *f, size_t i, gs_effect_t *e, uint32_t ow, uint32_t oh, uint32_t w, uint32_t h,
		       gs_texture_t *src_tex, gs_texture_t **outs)
{
	const struct fx_pass *pass = &f->pack->passes[i];
	set_vec2(e, "uv_size", (float)ow, (float)oh);
	set_vec2(e, "uv_pixel_interval", 1.0f / (float)ow, 1.0f / (float)oh);
	set_vec2(e, "source_size", (float)w, (float)h);
	set_float(e, "elapsed_time", f->elapsed);
	set_float(e, "frame_time", f->frame_time);
	if (f->kind == FX_KIND_TRANSITION)
		set_float(e, "transition_time", f->progress);
	for (size_t k = 0; k < pass->input_count; k++)
		bind_texture(e, pass->inputs[k].uniform, lookup_texture(f, i, pass->inputs[k].texture, src_tex, outs),
			     f->blank);
	bind_params(f, e);
}

static void draw_pass(gs_effect_t *e, const char *technique, uint32_t w, uint32_t h)
{
	while (gs_effect_loop(e, technique))
		gs_draw_sprite(NULL, 0, w, h);
}

/* Pasa lo dibujado a "cuadro anterior". Solo la primera vez en cada tick: la vista previa, el programa y
 * los proyectores dibujan la misma fuente, y todos deben partir del mismo cuadro. */
static void advance_history(struct fx_filter *f)
{
	if (f->render_tick == f->tick_id)
		return;
	f->render_tick = f->tick_id;
	f->frame_time = f->since_render;
	f->since_render = 0.0f;
	for (size_t i = 0; i < f->runtime_passes; i++) {
		if (!f->pack->passes[i].keep_prev)
			continue;
		gs_texrender_t *tr = f->prev_tr[i];
		f->prev_tr[i] = f->pass_tr[i];
		f->pass_tr[i] = tr;
		f->prev_ok[i] = f->drawn[i];
		f->drawn[i] = false;
	}
}

/* apagado hace rato: solo hace falta el último pase */
static bool switched_off(const struct fx_filter *f)
{
	size_t i = 0;
	const struct fx_param *p = fx_pack_find_switch(f->pack, &i);
	return p && p->settle > 0.0 && f->values[i].num == 0.0 && f->values[i].since > (float)p->settle;
}

/* de una textura sRGB a la salida; en un lienzo de 10 bits o HDR, convertida a luz lineal */
static void draw_output(gs_texture_t *tex, uint32_t w, uint32_t h)
{
	const bool linear = gs_get_color_space() != GS_CS_SRGB;
	const bool prev_srgb = gs_framebuffer_srgb_enabled();
	gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *image = gs_effect_get_param_by_name(def, "image");
	gs_enable_framebuffer_srgb(linear);
	if (linear)
		gs_effect_set_texture_srgb(image, tex);
	else
		gs_effect_set_texture(image, tex);
	while (gs_effect_loop(def, "Draw"))
		gs_draw_sprite(tex, 0, w, h);
	gs_enable_framebuffer_srgb(prev_srgb);
}

/* Dibuja la cadena de pases. w x h es la salida; pw x ph, el tamaño de proceso. Los packs escriben sRGB: en
 * un lienzo de 10 bits o HDR, que guarda luz lineal, el último pase va a una textura y de ahí se convierte. */
static void run_passes(struct fx_filter *f, gs_texture_t *src_tex, uint32_t w, uint32_t h, uint32_t pw, uint32_t ph,
		       bool idle)
{
	const struct fx_pack *pack = f->pack;
	size_t n = pack->pass_count;
	gs_texture_t *outs[32] = {0};
	if (n > 32)
		n = 32;

	const bool linear = gs_get_color_space() != GS_CS_SRGB;
	const bool indirect = linear || pw != w || ph != h;
	const bool prev_srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);

	for (size_t i = 0; i < n; i++) {
		const struct fx_pass *pass = &pack->passes[i];
		gs_effect_t *e = f->effects[i];
		bool last = i + 1 == n;

		if (idle && !last)
			continue;

		if (last && !indirect) {
			/* el último pase dibuja directo en la salida */
			setup_pass(f, i, e, w, h, w, h, src_tex, outs);
			draw_pass(e, pass->technique, w, h);
			break;
		}

		/* indirecto: el último pase va a out_tr a pw x ph y se pasa a la salida abajo */
		float scale = last ? 1.0f : pass->scale;
		uint32_t ow = (uint32_t)fmaxf(1.0f, roundf(pw * scale));
		uint32_t oh = (uint32_t)fmaxf(1.0f, roundf(ph * scale));
		if (last && !f->out_tr)
			f->out_tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		gs_texrender_t *tr = last ? f->out_tr : f->pass_tr[i];
		gs_texrender_reset(tr);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		if (gs_texrender_begin(tr, ow, oh)) {
			struct vec4 clear;
			vec4_zero(&clear);
			gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
			gs_ortho(0.0f, (float)ow, 0.0f, (float)oh, -100.0f, 100.0f);
			setup_pass(f, i, e, ow, oh, pw, ph, src_tex, outs);
			draw_pass(e, pass->technique, ow, oh);
			gs_texrender_end(tr);
			outs[i] = gs_texrender_get_texture(tr);
			f->drawn[i] = true;
		}
		gs_blend_state_pop();
	}

	if (indirect && n > 0 && outs[n - 1])
		draw_output(outs[n - 1], w, h);
	gs_enable_framebuffer_srgb(prev_srgb);
}

/* Sin nada que dibujar, la fuente pasa como está; si trae su profundidad al lado, solo la imagen. */
static void pass_through(struct fx_filter *f, obs_source_t *target, obs_source_t *parent, uint32_t w, uint32_t h)
{
	if (f->depth_layout == DEPTH_NONE || !target || !parent || !w || !h) {
		const bool prev_linear = source_color_begin(target);
		obs_source_skip_video_filter(f->context);
		gs_set_linear_srgb(prev_linear);
		return;
	}
	f->holds_textures = true;
	f->since_render = 0.0f;
	gs_texture_t *tex = render_target(f, target, parent, f->depth_layout == DEPTH_RIGHT ? w * 2 : w,
					  f->depth_layout == DEPTH_BELOW ? h * 2 : h);
	tex = tex ? take_half(f, 0, tex, w, h) : NULL;
	if (tex)
		draw_output(tex, w, h);
}

static uint32_t fx_width(void *data)
{
	const struct fx_filter *f = data;
	obs_source_t *target = obs_filter_get_target(f->context);
	const uint32_t w = target ? obs_source_get_base_width(target) : 0;
	return f->depth_layout == DEPTH_RIGHT ? w / 2 : w;
}

static uint32_t fx_height(void *data)
{
	const struct fx_filter *f = data;
	obs_source_t *target = obs_filter_get_target(f->context);
	const uint32_t h = target ? obs_source_get_base_height(target) : 0;
	return f->depth_layout == DEPTH_BELOW ? h / 2 : h;
}

static void fx_render(void *data, gs_effect_t *unused)
{
	UNUSED_PARAMETER(unused);
	struct fx_filter *f = data;

	obs_source_t *target = obs_filter_get_target(f->context);
	obs_source_t *parent = obs_filter_get_parent(f->context);
	const uint32_t full_w = target ? obs_source_get_base_width(target) : 0;
	const uint32_t full_h = target ? obs_source_get_base_height(target) : 0;

	pthread_mutex_lock(&f->lock);
	const uint32_t w = f->depth_layout == DEPTH_RIGHT ? full_w / 2 : full_w;
	const uint32_t h = f->depth_layout == DEPTH_BELOW ? full_h / 2 : full_h;
	empty_trash(f);
	if (f->compile_dirty)
		compile_pack(f);

	if (!target || !parent || !w || !h || !f->pack || !f->compiled_ok || !f->values) {
		pass_through(f, target, parent, w, h);
		pthread_mutex_unlock(&f->lock);
		return;
	}

	/* Resolución de proceso: con una fuente enorme (una imagen de 6K escalada
	 * en la escena) todos los pases trabajan a un lado corto de max_res, y la
	 * salida se estira al final al tamaño de la fuente. */
	uint32_t pw = w, ph = h;
	uint32_t short_side = w < h ? w : h;
	bool reduced = f->max_res > 0 && short_side > (uint32_t)f->max_res;
	if (reduced) {
		float k = (float)f->max_res / (float)short_side;
		pw = (uint32_t)fmaxf(1.0f, roundf((float)w * k));
		ph = (uint32_t)fmaxf(1.0f, roundf((float)h * k));
	}

	f->holds_textures = true;
	gs_texture_t *src_tex = render_target(f, target, parent, full_w, full_h);
	if (src_tex && f->depth_layout != DEPTH_NONE) {
		if (uses_depth(f->pack))
			f->split_depth = take_half(f, 1, src_tex, w, h);
		src_tex = take_half(f, 0, src_tex, w, h);
	}
	if (!src_tex) {
		f->split_depth = NULL;
		pthread_mutex_unlock(&f->lock);
		obs_source_skip_video_filter(f->context);
		return;
	}

	prepare_param_textures(f, parent);
	f->split_depth = NULL;
	advance_history(f);
	const bool idle = switched_off(f);
	if (!idle) {
		f->holds_passes = true;
		f->since_passes = 0.0f;
	}

	f->full_tex = src_tex;
	if (reduced) {
		const bool prev_srgb = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(false);
		src_tex = downscale(f, src_tex, w, h, pw, ph);
		gs_enable_framebuffer_srgb(prev_srgb);
	}
	if (src_tex)
		run_passes(f, src_tex, w, h, pw, ph, idle);
	f->full_tex = NULL;
	pthread_mutex_unlock(&f->lock);
	if (!src_tex)
		obs_source_skip_video_filter(f->context);
}

/* ------------------------------------------------------------------------ */
/* transición                                                               */

/* mientras corre, OBS llama aquí con las dos escenas ya dibujadas; puede faltar una (mostrar u ocultar una fuente) */
static void draw_transition(void *data, gs_texture_t *a, gs_texture_t *b, float t, uint32_t cx, uint32_t cy)
{
	struct fx_filter *f = data;
	const bool prev_linear = gs_set_linear_srgb(false);

	pthread_mutex_lock(&f->lock);
	empty_trash(f);
	if (f->compile_dirty)
		compile_pack(f);
	const bool ready = f->pack && f->compiled_ok && f->values;
	if (ready) {
		if (!f->blank) {
			const uint8_t zero[4] = {0};
			const uint8_t *data_ptr = zero;
			f->blank = gs_texture_create(1, 1, GS_RGBA, 1, &data_ptr, 0);
		}
		if (f->restart) {
			f->restart = false;
			f->elapsed = 0.0f;
			f->since_render = 0.0f;
			for (size_t i = 0; i < f->runtime_passes; i++)
				f->drawn[i] = f->prev_ok[i] = false;
		}
		f->scene[0] = a;
		f->scene[1] = b;
		f->progress = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
		f->holds_textures = f->holds_passes = true;
		f->since_passes = 0.0f;
		prepare_param_textures(f, f->context);
		advance_history(f);
		run_passes(f, NULL, cx, cy, cx, cy, false);
		f->scene[0] = f->scene[1] = NULL;
	}
	pthread_mutex_unlock(&f->lock);

	/* sin pack que dibujar, un corte a la mitad */
	gs_texture_t *plain = t < 0.5f ? a : b;
	if (!ready && plain) {
		const bool prev_srgb = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(true);
		gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(def, "image"), plain);
		while (gs_effect_loop(def, "Draw"))
			gs_draw_sprite(plain, 0, cx, cy);
		gs_enable_framebuffer_srgb(prev_srgb);
	}
	gs_set_linear_srgb(prev_linear);
}

/* ------------------------------------------------------------------------ */
/* vista previa en Propiedades
 *
 * OBS la hace con una copia privada de la transición, llamada "clone", y dos escenas privadas, "sourceA" y
 * "sourceB". Solo corre al pulsar su botón, y cada ajuste la regresa a la escena A: no se ve lo que cambia
 * mientras se mueve un control. Aquí esa copia corre en bucle, A -> B -> A, sin reiniciarse con los ajustes.
 * Si otra versión de OBS usara otros nombres, la vista previa queda como la de siempre. */

#define PREVIEW_HOLD 0.6f
#define PREVIEW_RUN 1.5f
#define PREVIEW_HALF (PREVIEW_HOLD + PREVIEW_RUN)

static bool is_preview_copy(obs_source_t *source)
{
	const char *name = obs_source_get_name(source);
	return name && strcmp(name, "clone") == 0 && obs_obj_is_private(source);
}

static int preview_scene_index(obs_source_t *source)
{
	const char *name = obs_source_get_name(source);
	if (!name || !obs_obj_is_private(source))
		return -1;
	return strcmp(name, "sourceA") == 0 ? 0 : (strcmp(name, "sourceB") == 0 ? 1 : -1);
}

static bool find_preview_scene(void *param, obs_source_t *source)
{
	struct fx_filter *f = param;
	const int i = preview_scene_index(source);
	if (i >= 0) { /* la última es la de la ventana más nueva */
		obs_weak_source_release(f->preview_scene[i]);
		f->preview_scene[i] = obs_source_get_weak_source(source);
	}
	return true;
}

static bool preview_scene_gone(struct fx_filter *f, int i)
{
	return !f->preview_scene[i] || obs_weak_source_expired(f->preview_scene[i]);
}

/* el botón de OBS está corriendo la transición. Al acabar sigue "activa": nadie procesa el audio de la copia */
static bool preview_button_running(struct fx_filter *f)
{
	return obs_transition_is_active(f->context) && obs_transition_get_time(f->context) < 1.0f;
}

/* en el tick, fuera del contexto de gráficos: recorre las fuentes de OBS */
static void preview_tick(struct fx_filter *f, float seconds)
{
	f->preview_search -= seconds;
	if (f->preview_search <= 0.0f && (preview_scene_gone(f, 0) || preview_scene_gone(f, 1))) {
		f->preview_search = 1.0f;
		obs_enum_all_sources(find_preview_scene, f);
	}

	if (preview_button_running(f)) {
		f->preview_button = true;
		return;
	}
	if (f->preview_button) { /* al acabar, el bucle sigue desde la escena en que quedó */
		f->preview_button = false;
		obs_source_t *now = obs_transition_get_active_source(f->context);
		f->preview_time = now && preview_scene_index(now) == 1 ? PREVIEW_HALF : 0.0f;
		obs_source_release(now);
		return;
	}

	const bool was_holding = fmodf(f->preview_time, PREVIEW_HALF) < PREVIEW_HOLD;
	f->preview_time = fmodf(f->preview_time + seconds, 2.0f * PREVIEW_HALF);
	if (was_holding && fmodf(f->preview_time, PREVIEW_HALF) >= PREVIEW_HOLD) {
		pthread_mutex_lock(&f->lock);
		f->restart = true;
		pthread_mutex_unlock(&f->lock);
	}
}

static gs_texture_t *render_preview_scene(struct fx_filter *f, int i, uint32_t cx, uint32_t cy)
{
	obs_source_t *scene = obs_weak_source_get_source(f->preview_scene[i]);
	if (!scene)
		return NULL;
	if (!f->preview_tr[i])
		f->preview_tr[i] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_texrender_reset(f->preview_tr[i]);
	const bool ok = gs_texrender_begin(f->preview_tr[i], cx, cy);
	if (ok) {
		struct vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, (float)cx, 0.0f, (float)cy, -100.0f, 100.0f);
		obs_source_video_render(scene);
		gs_texrender_end(f->preview_tr[i]);
	}
	obs_source_release(scene);
	return ok ? gs_texrender_get_texture(f->preview_tr[i]) : NULL;
}

static bool draw_preview(struct fx_filter *f)
{
	if (preview_button_running(f) || preview_scene_gone(f, 0) || preview_scene_gone(f, 1))
		return false;
	/* el tamaño, de la escena: con cada ajuste OBS vacía la copia un instante y ahí mide cero */
	obs_source_t *scene = obs_weak_source_get_source(f->preview_scene[0]);
	const uint32_t cx = obs_source_get_width(scene), cy = obs_source_get_height(scene);
	obs_source_release(scene);
	if (!cx || !cy)
		return false;
	gs_texture_t *a = render_preview_scene(f, 0, cx, cy);
	gs_texture_t *b = render_preview_scene(f, 1, cx, cy);
	if (!a || !b)
		return false;

	const bool back = f->preview_time >= PREVIEW_HALF;
	const float t = (fmodf(f->preview_time, PREVIEW_HALF) - PREVIEW_HOLD) / PREVIEW_RUN;
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	draw_transition(f, back ? b : a, back ? a : b, t < 0.0f ? 0.0f : t, cx, cy);
	gs_blend_state_pop();
	return true;
}

static void fx_transition_render(void *data, gs_effect_t *unused)
{
	UNUSED_PARAMETER(unused);
	struct fx_filter *f = data;
	if (f->preview && draw_preview(f))
		return;
	/* quieta, OBS dibuja la escena a través de la transición: como las suyas, en luz lineal */
	const bool previous = gs_set_linear_srgb(true);
	obs_transition_video_render2(f->context, draw_transition, NULL);
	gs_set_linear_srgb(previous);
}

/* Quieta, el espacio de color es el de la escena: el programa siempre pasa por la transición elegida, y
 * declarar otro cambiaría la imagen todo el tiempo. Los packs trabajan en SDR, así que corriendo es sRGB. */
static enum gs_color_space fx_transition_color_space(void *data, size_t count, const enum gs_color_space *preferred)
{
	struct fx_filter *f = data;
	if (obs_transition_is_active(f->context) && obs_transition_get_time(f->context) < 1.0f)
		return GS_CS_SRGB;

	const enum gs_color_space scene_space = obs_transition_video_get_color_space(f->context);
	enum gs_color_space space = scene_space;
	for (size_t i = 0; i < count; i++) {
		space = preferred[i];
		if (space == scene_space)
			break;
	}
	return space;
}

static float mix_a(void *data, float t)
{
	UNUSED_PARAMETER(data);
	return 1.0f - t;
}

static float mix_b(void *data, float t)
{
	UNUSED_PARAMETER(data);
	return t;
}

static bool fx_transition_audio(void *data, uint64_t *ts_out, struct obs_source_audio_mix *audio, uint32_t mixers,
				size_t channels, size_t sample_rate)
{
	struct fx_filter *f = data;
	return obs_transition_audio_render(f->context, ts_out, audio, mixers, channels, sample_rate, mix_a, mix_b);
}

static void fx_transition_start(void *data)
{
	struct fx_filter *f = data;
	pthread_mutex_lock(&f->lock);
	f->restart = true;
	pthread_mutex_unlock(&f->lock);
}

/* La transición se deja lista en cuanto se carga o cambia: compilar el pack o abrir su imagen en el primer
 * cuadro trabaría justo el cambio de escena. Requiere contexto de gráficos y lock. */
static void warm_up(struct fx_filter *f)
{
	empty_trash(f);
	if (f->compile_dirty)
		compile_pack(f);
	for (size_t i = 0; f->pack && f->values && i < f->pack->param_count; i++)
		if (f->pack->params[i].type == FX_IMAGE)
			load_image_param(f->pack, &f->values[i]);
	f->images_dirty = false;
}

static void fx_tick(void *data, float seconds)
{
	struct fx_filter *f = data;
	f->elapsed += seconds;
	f->check_timer += seconds;
	if (f->preview)
		preview_tick(f, seconds);

	pthread_mutex_lock(&f->lock);
	f->tick_id++;
	f->since_render += seconds;
	f->since_passes += seconds;
	const bool unused = (f->holds_textures && f->since_render > RELEASE_AFTER) ||
			    (f->holds_passes && f->since_passes > RELEASE_AFTER);
	const bool cold = f->kind == FX_KIND_TRANSITION && (f->compile_dirty || f->images_dirty);
	for (size_t i = 0; f->pack && f->values && i < f->pack->param_count; i++)
		if (f->pack->params[i].type == FX_SWITCH && f->values[i].since < SWITCH_SETTLED)
			f->values[i].since += seconds;
	pthread_mutex_unlock(&f->lock);

	if (unused || cold) {
		/* en este orden, como fx_render: primero gráficos y después el lock */
		obs_enter_graphics();
		pthread_mutex_lock(&f->lock);
		if (unused)
			release_unused(f);
		if (cold)
			warm_up(f);
		pthread_mutex_unlock(&f->lock);
		obs_leave_graphics();
	}

	if (f->check_timer < HOT_RELOAD_INTERVAL)
		return;
	f->check_timer = 0.0f;

	bool reloaded = false;
	pthread_mutex_lock(&f->lock);
	if (f->pack_dir && fx_dir_signature(f->pack_dir) != f->signature) {
		blog(LOG_INFO, "[schnusky-fx] cambios en '%s': recargando", f->pack_id);
		obs_data_t *settings = obs_source_get_settings(f->context);
		apply_settings(f, settings, true);
		obs_data_release(settings);
		reloaded = true;
	}
	pthread_mutex_unlock(&f->lock);
	if (reloaded)
		sync_hotkey(f);
}

/* ------------------------------------------------------------------------ */
/* propiedades                                                              */

static void add_pack_item(void *param, const char *id, const char *name, bool user)
{
	obs_property_t *list = param;
	struct dstr label = {0};
	dstr_printf(&label, "%s%s", name, user ? T("UserPackSuffix") : "");
	obs_property_list_add_string(list, label.array, id);
	dstr_free(&label);
}

static bool add_source_item(void *param, obs_source_t *source)
{
	obs_property_t *list = param;
	if (obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO) {
		const char *name = obs_source_get_name(source);
		if (name && *name)
			obs_property_list_add_string(list, name, name);
	}
	return true;
}

static void remove_pack_props(obs_properties_t *props)
{
	char *names[256];
	size_t count = 0;
	obs_property_t *p = obs_properties_first(props);
	while (p && count < 256) {
		const char *name = obs_property_name(p);
		if (strncmp(name, GROUP_PREFIX, strlen(GROUP_PREFIX)) == 0 || strcmp(name, S_PRESET) == 0 ||
		    strcmp(name, "apply_preset") == 0 || strcmp(name, "pack_info") == 0 || strcmp(name, "status") == 0)
			names[count++] = bstrdup(name);
		if (!obs_property_next(&p))
			break;
	}
	for (size_t i = 0; i < count; i++) {
		obs_properties_remove_by_name(props, names[i]);
		bfree(names[i]);
	}
}

static void add_param_prop(obs_properties_t *sub, const struct fx_pack *pack, const struct fx_param *p)
{
	char *key = fx_pack_key(pack, p->id);
	obs_property_t *prop = NULL;

	switch (p->type) {
	case FX_FLOAT:
		prop = obs_properties_add_float_slider(sub, key, p->label, p->min, p->max, p->step);
		if (p->suffix)
			obs_property_float_set_suffix(prop, p->suffix);
		break;
	case FX_INT:
		prop = obs_properties_add_int_slider(sub, key, p->label, (int)p->min, (int)p->max,
						     (int)fmax(1.0, p->step));
		if (p->suffix)
			obs_property_int_set_suffix(prop, p->suffix);
		break;
	case FX_BOOL:
	case FX_SWITCH:
		prop = obs_properties_add_bool(sub, key, p->label);
		break;
	case FX_COLOR:
		prop = obs_properties_add_color_alpha(sub, key, p->label);
		break;
	case FX_LIST:
		prop = obs_properties_add_list(sub, key, p->label, OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_FLOAT);
		for (size_t i = 0; i < p->option_count; i++)
			obs_property_list_add_float(prop, p->options[i].label, p->options[i].value);
		break;
	case FX_SOURCE:
		prop = obs_properties_add_list(sub, key, p->label, OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
		obs_property_list_add_string(prop, T("None"), "");
		obs_enum_scenes(add_source_item, prop);
		obs_enum_sources(add_source_item, prop);
		break;
	case FX_IMAGE:
		prop = obs_properties_add_path(sub, key, p->label, OBS_PATH_FILE,
					       "Images (*.png *.jpg *.jpeg *.bmp *.tga *.gif *.webp)", pack->dir);
		break;
	}

	if (prop && p->tooltip)
		obs_property_set_long_description(prop, p->tooltip);
	bfree(key);
}

static bool on_apply_preset(obs_properties_t *props, obs_property_t *property, void *data);

static void build_pack_props(obs_properties_t *props, obs_data_t *settings, struct fx_filter *f)
{
	remove_pack_props(props);

	const char *id = obs_data_get_string(settings, S_PACK);
	char *dir = fx_registry_dir_for(id);
	char *err = NULL;
	struct fx_pack *pack = dir ? fx_pack_load(dir, &err) : NULL;
	bfree(dir);

	/* estado: error de carga, de compilación u OK */
	char *status = NULL;
	if (err) {
		status = bstrdup(err);
	} else if (!pack) {
		status = bstrdup(T("Status.PackNotFound"));
	} else if (f) {
		pthread_mutex_lock(&f->lock);
		if (f->status && f->pack_id && strcmp(f->pack_id, id) == 0)
			status = bstrdup(f->status);
		pthread_mutex_unlock(&f->lock);
	}
	obs_property_t *st = obs_properties_add_text(props, "status", status ? status : T("Status.OK"), OBS_TEXT_INFO);
	obs_property_text_set_info_type(st, status ? OBS_TEXT_INFO_ERROR : OBS_TEXT_INFO_NORMAL);
	bfree(status);
	bfree(err);

	if (!pack)
		return;

	fx_pack_set_defaults(pack, settings);

	struct dstr info = {0};
	dstr_printf(&info, "%s %s", pack->name, pack->version ? pack->version : "");
	if (pack->author && *pack->author)
		dstr_catf(&info, " — %s", pack->author);
	if (pack->description && *pack->description)
		dstr_catf(&info, "\n%s", pack->description);
	obs_properties_add_text(props, "pack_info", info.array, OBS_TEXT_INFO);
	dstr_free(&info);

	if (pack->preset_count) {
		obs_property_t *pl = obs_properties_add_list(props, S_PRESET, T("Preset"), OBS_COMBO_TYPE_LIST,
							     OBS_COMBO_FORMAT_STRING);
		obs_property_list_add_string(pl, "—", "");
		for (size_t i = 0; i < pack->preset_count; i++)
			obs_property_list_add_string(pl, pack->presets[i].name, pack->presets[i].name);
		if (f)
			obs_properties_add_button2(props, "apply_preset", T("ApplyPreset"), on_apply_preset, f);
	}

	/* grupos en el orden en que aparecen en el manifiesto */
	const char *group_names[64];
	obs_properties_t *groups[64];
	size_t group_count = 0;

	for (size_t i = 0; i < pack->param_count; i++) {
		const struct fx_param *p = &pack->params[i];
		const char *g = p->group ? p->group : T("Parameters");
		obs_properties_t *sub = NULL;
		for (size_t k = 0; k < group_count; k++)
			if (strcmp(group_names[k], g) == 0)
				sub = groups[k];
		if (!sub && group_count < 64) {
			sub = obs_properties_create();
			struct dstr gname = {0};
			dstr_printf(&gname, GROUP_PREFIX "%s.%zu", pack->id, group_count);
			obs_properties_add_group(props, gname.array, g, OBS_GROUP_NORMAL, sub);
			dstr_free(&gname);
			group_names[group_count] = g;
			groups[group_count] = sub;
			group_count++;
		}
		if (sub)
			add_param_prop(sub, pack, p);
	}

	fx_pack_free(pack);
}

static bool on_pack_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	build_pack_props(props, settings, obs_properties_get_param(props));
	return true;
}

static void fill_pack_list(obs_property_t *list, enum fx_pack_kind kind)
{
	obs_property_list_clear(list);
	fx_registry_enum(kind, add_pack_item, list);
}

static bool on_reload(obs_properties_t *props, obs_property_t *property, void *data)
{
	UNUSED_PARAMETER(property);
	struct fx_filter *f = data;
	if (!f)
		return false;
	fx_registry_rescan();
	fill_pack_list(obs_properties_get(props, S_PACK), f->kind);

	obs_data_t *settings = obs_source_get_settings(f->context);
	pthread_mutex_lock(&f->lock);
	apply_settings(f, settings, true);
	pthread_mutex_unlock(&f->lock);
	sync_hotkey(f);
	build_pack_props(props, settings, f);
	obs_data_release(settings);
	return true;
}

static bool on_apply_preset(obs_properties_t *props, obs_property_t *property, void *data)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);
	struct fx_filter *f = data;
	if (!f)
		return false;
	obs_data_t *settings = obs_source_get_settings(f->context);
	const char *preset_name = obs_data_get_string(settings, S_PRESET);
	obs_data_t *changes = obs_data_create();

	pthread_mutex_lock(&f->lock);
	const struct fx_preset *preset = fx_pack_find_preset(f->pack, preset_name);
	for (obs_data_item_t *it = preset ? obs_data_first(preset->values) : NULL; it; obs_data_item_next(&it)) {
		const struct fx_param *p = fx_pack_find_param(f->pack, obs_data_item_get_name(it));
		if (!p)
			continue;
		char *key = fx_pack_key(f->pack, p->id);
		switch (p->type) {
		case FX_FLOAT:
		case FX_LIST:
			obs_data_set_double(changes, key, obs_data_item_get_double(it));
			break;
		case FX_INT:
			obs_data_set_int(changes, key, (long long)llround(obs_data_item_get_double(it)));
			break;
		case FX_BOOL:
		case FX_SWITCH:
			obs_data_set_bool(changes, key, obs_data_item_get_bool(it));
			break;
		case FX_COLOR:
			obs_data_set_int(changes, key, fx_parse_color(preset->values, p->id));
			break;
		case FX_SOURCE:
			obs_data_set_string(changes, key, obs_data_item_get_string(it));
			break;
		case FX_IMAGE: {
			char *path = fx_pack_path(f->pack, obs_data_item_get_string(it));
			obs_data_set_string(changes, key, path);
			bfree(path);
			break;
		}
		}
		bfree(key);
	}
	pthread_mutex_unlock(&f->lock);

	if (preset)
		obs_source_update(f->context, changes);
	obs_data_release(changes);
	obs_data_release(settings);
	return preset != NULL;
}

/* f puede ser NULL: OBS también pide las propiedades sin una fuente creada */
static obs_properties_t *make_properties(struct fx_filter *f, enum fx_pack_kind kind)
{
	obs_properties_t *props = obs_properties_create();
	obs_properties_set_param(props, f, NULL);

	obs_property_t *list =
		obs_properties_add_list(props, S_PACK, T("Pack"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	fill_pack_list(list, kind);
	obs_property_set_modified_callback(list, on_pack_modified);

	/* una transición no se reduce: al empezar y al terminar se notaría el salto de definición */
	if (kind == FX_KIND_FILTER) {
		obs_property_t *res = obs_properties_add_list(props, S_MAX_RES, T("MaxResolution"), OBS_COMBO_TYPE_LIST,
							      OBS_COMBO_FORMAT_INT);
		obs_property_list_add_int(res, T("MaxResolution.Original"), 0);
		obs_property_list_add_int(res, "2160p", 2160);
		obs_property_list_add_int(res, "1440p", 1440);
		obs_property_list_add_int(res, "1080p", 1080);
		obs_property_list_add_int(res, "720p", 720);
		obs_property_set_long_description(res, T("MaxResolution.Description"));

		obs_property_t *depth = obs_properties_add_list(props, S_DEPTH_LAYOUT, T("DepthLayout"),
								OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
		obs_property_list_add_int(depth, T("DepthLayout.None"), DEPTH_NONE);
		obs_property_list_add_int(depth, T("DepthLayout.Right"), DEPTH_RIGHT);
		obs_property_list_add_int(depth, T("DepthLayout.Below"), DEPTH_BELOW);
		obs_property_set_long_description(depth, T("DepthLayout.Description"));
	}

	if (f)
		obs_properties_add_button2(props, "reload", T("ReloadPacks"), on_reload, f);

	struct dstr dir = {0};
	dstr_printf(&dir, "%s\n%s", T("UserPacksDir"), fx_registry_user_dir());
	obs_properties_add_text(props, "packs_dir", dir.array, OBS_TEXT_INFO);
	dstr_free(&dir);

	if (f) {
		obs_data_t *settings = obs_source_get_settings(f->context);
		build_pack_props(props, settings, f);
		obs_data_release(settings);
	}
	return props;
}

static obs_properties_t *fx_filter_properties(void *data)
{
	return make_properties(data, FX_KIND_FILTER);
}

static obs_properties_t *fx_transition_properties(void *data)
{
	return make_properties(data, FX_KIND_TRANSITION);
}

/* ------------------------------------------------------------------------ */
/* ciclo de vida                                                            */

static const char *fx_get_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return T("SchnuskyFX");
}

static void set_defaults(obs_data_t *settings, const char *pack_id)
{
	obs_data_set_default_string(settings, S_PACK, pack_id);
	obs_data_set_default_string(settings, S_PRESET, "");
	obs_data_set_default_int(settings, S_MAX_RES, 0);
	obs_data_set_default_int(settings, S_DEPTH_LAYOUT, DEPTH_NONE);
	char *dir = fx_registry_dir_for(pack_id);
	if (dir) {
		struct fx_pack *pack = fx_pack_load(dir, NULL);
		fx_pack_set_defaults(pack, settings);
		fx_pack_free(pack);
	}
	bfree(dir);
}

static void fx_filter_defaults(obs_data_t *settings)
{
	set_defaults(settings, DEFAULT_PACK);
}

static void fx_transition_defaults(obs_data_t *settings)
{
	set_defaults(settings, DEFAULT_TRANSITION);
}

static void *create(obs_data_t *settings, obs_source_t *source, enum fx_pack_kind kind)
{
	struct fx_filter *f = bzalloc(sizeof(*f));
	f->context = source;
	f->kind = kind;
	f->preview = kind == FX_KIND_TRANSITION && is_preview_copy(source);
	f->hotkey = OBS_INVALID_HOTKEY_ID;
	pthread_mutex_init(&f->lock, NULL);
	pthread_mutex_init(&f->hotkey_lock, NULL);
	fx_update(f, settings);
	return f;
}

static void *fx_filter_create(obs_data_t *settings, obs_source_t *source)
{
	return create(settings, source, FX_KIND_FILTER);
}

static void *fx_transition_create(obs_data_t *settings, obs_source_t *source)
{
	return create(settings, source, FX_KIND_TRANSITION);
}

static void fx_destroy(void *data)
{
	struct fx_filter *f = data;
	set_parent(f, NULL);
	obs_enter_graphics();
	pthread_mutex_lock(&f->lock);
	empty_trash(f);
	free_runtime(f);
	gs_texrender_destroy(f->src_tr);
	gs_texrender_destroy(f->out_tr);
	gs_texture_destroy(f->blank);
	for (size_t i = 0; i < 2; i++) {
		gs_texrender_destroy(f->half_tr[i]);
		gs_texrender_destroy(f->preview_tr[i]);
		obs_weak_source_release(f->preview_scene[i]);
	}
	for (size_t k = 0; k < 8; k++)
		gs_texrender_destroy(f->down_tr[k]);
	if (f->pack)
		free_values(f->values, f->pack->param_count);
	pthread_mutex_unlock(&f->lock);
	obs_leave_graphics();

	fx_pack_free(f->pack);
	bfree(f->pack_id);
	bfree(f->pack_dir);
	bfree(f->status);
	pthread_mutex_destroy(&f->lock);
	pthread_mutex_destroy(&f->hotkey_lock);
	bfree(f);
}

struct obs_source_info schnusky_fx_filter = {
	.id = "schnusky_fx_filter",
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO,
	.get_name = fx_get_name,
	.create = fx_filter_create,
	.destroy = fx_destroy,
	.update = fx_update,
	.get_defaults = fx_filter_defaults,
	.get_properties = fx_filter_properties,
	.get_width = fx_width,
	.get_height = fx_height,
	.video_render = fx_render,
	.video_tick = fx_tick,
	.filter_add = fx_filter_add,
	.filter_remove = fx_filter_remove,
};

struct obs_source_info schnusky_fx_transition = {
	.id = "schnusky_fx_transition",
	.type = OBS_SOURCE_TYPE_TRANSITION,
	.get_name = fx_get_name,
	.create = fx_transition_create,
	.destroy = fx_destroy,
	.update = fx_update,
	.get_defaults = fx_transition_defaults,
	.get_properties = fx_transition_properties,
	.video_render = fx_transition_render,
	.video_get_color_space = fx_transition_color_space,
	.audio_render = fx_transition_audio,
	.video_tick = fx_tick,
	.transition_start = fx_transition_start,
};
