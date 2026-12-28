/* Video de 10 bits y HDR: OBS lo guarda en luz lineal. A un filtro que lee sRGB se lo entrega tal cual, y sale
 * oscuro, si no se le pide la conversión con gs_set_linear_srgb(true). Con todo lo demás no hace nada.
 *
 *   const bool previous = source_color_begin(target);
 *   ...obs_source_video_render(target), obs_source_process_filter_begin() u obs_source_skip_video_filter()...
 *   gs_set_linear_srgb(previous);
 */

#pragma once

#include <obs-module.h>

static inline bool source_color_begin(obs_source_t *source)
{
	const enum gs_color_space spaces[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED, GS_CS_709_SCRGB};
	const bool linear = source && (obs_source_get_output_flags(source) & OBS_SOURCE_ASYNC) != 0 &&
			    obs_source_get_color_space(source, 4, spaces) != GS_CS_SRGB;
	return gs_set_linear_srgb(linear || gs_get_linear_srgb());
}
