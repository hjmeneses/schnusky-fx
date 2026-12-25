/*
 * Schnusky FX Engine — descriptor de "packs" de efectos.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Un pack es una carpeta con un pack.json y uno o más archivos .effect.
 * El manifiesto declara parámetros (que se convierten en UI y uniforms)
 * y una cadena de pases. Nada de esto requiere recompilar el plugin.
 */
#pragma once

#include <obs-module.h>
#include <graphics/graphics.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FX_MANIFEST_NAME "pack.json"
#define FX_SOURCE_TEXTURE "source"
/* la fuente a su tamaño original, aunque haya resolución de proceso */
#define FX_SOURCE_FULL_TEXTURE "source_full"
/* "prev:<output>": lo que ese pase dibujó en el cuadro anterior */
#define FX_PREV_PREFIX "prev:"
/* packs de transición: la escena que se va y la que llega */
#define FX_SOURCE_A_TEXTURE "source_a"
#define FX_SOURCE_B_TEXTURE "source_b"

/* dónde corre el pack ("type" en el manifiesto) */
enum fx_pack_kind {
	FX_KIND_FILTER,
	FX_KIND_TRANSITION,
};

enum fx_param_type {
	FX_FLOAT,
	FX_INT,
	FX_BOOL,
	FX_COLOR,
	FX_LIST,
	FX_SOURCE, /* textura renderizada desde otra fuente de OBS */
	FX_IMAGE,  /* textura cargada desde un archivo de imagen */
	FX_SWITCH, /* interruptor con atajo; el .effect recibe también <id>_time y <id>_before */
};

struct fx_option {
	char *label;
	double value;
};

struct fx_param {
	char *id; /* nombre del uniform en los .effect */
	char *label;
	char *group;
	char *tooltip;
	char *suffix;
	enum fx_param_type type;
	double min, max, step, def;
	long long def_color; /* formato OBS: 0xAABBGGRR */
	char *def_str;       /* fuente por nombre / ruta de imagen (absoluta) */
	struct fx_option *options;
	size_t option_count;
	char *hotkey;  /* interruptor: texto del atajo (NULL = label) */
	double settle; /* interruptor: segundos apagado tras los que solo corre el último pase; 0 = nunca */
};

struct fx_input {
	char *uniform; /* nombre del texture2d en el .effect */
	char *texture; /* "source" (o "source_a"/"source_b"), el "output" de un pase anterior o "prev:<output>" */
};

struct fx_pass {
	char *effect;    /* ruta relativa al pack */
	char *technique; /* por defecto "Draw" */
	char *output;    /* nombre de la textura que produce */
	float scale;     /* resolución relativa a la fuente */
	enum gs_color_format format;
	struct fx_input *inputs;
	size_t input_count;
	bool keep_prev; /* algún pase lee su cuadro anterior */
};

struct fx_preset {
	char *name;
	obs_data_t *values; /* { "param_id": valor, ... } */
};

struct fx_pack {
	enum fx_pack_kind kind;
	char *id, *name, *version, *author, *description, *dir;
	struct fx_param *params;
	size_t param_count;
	struct fx_pass *passes;
	size_t pass_count;
	struct fx_preset *presets;
	size_t preset_count;
};

/* ---- descriptor ---- */
void fx_pack_set_locale(const char *locale);
struct fx_pack *fx_pack_load(const char *dir, char **error);
void fx_pack_free(struct fx_pack *pack);
const struct fx_param *fx_pack_find_param(const struct fx_pack *pack, const char *id);
const struct fx_preset *fx_pack_find_preset(const struct fx_pack *pack, const char *name);
void fx_pack_set_defaults(const struct fx_pack *pack, obs_data_t *settings);
char *fx_pack_key(const struct fx_pack *pack, const char *param_id);
char *fx_pack_path(const struct fx_pack *pack, const char *relative);
uint64_t fx_dir_signature(const char *dir);
long long fx_parse_color(obs_data_t *d, const char *key);
const struct fx_param *fx_pack_find_switch(const struct fx_pack *pack, size_t *index);
size_t fx_pack_find_output(const struct fx_pack *pack, const char *name);

/* ---- registro de packs instalados ---- */
typedef void (*fx_registry_cb)(void *param, const char *id, const char *name, bool user);

void fx_registry_init(const char *builtin_dir, const char *user_dir);
void fx_registry_free(void);
void fx_registry_rescan(void);
size_t fx_registry_count(void);
void fx_registry_enum(enum fx_pack_kind kind, fx_registry_cb cb, void *param);
char *fx_registry_dir_for(const char *id);
const char *fx_registry_user_dir(void);

#ifdef __cplusplus
}
#endif
