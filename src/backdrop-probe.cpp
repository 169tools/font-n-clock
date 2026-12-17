#include "backdrop-probe.hpp"

#include <graphics/graphics.h>
#include <obs-module.h>

#include "plugin-support.h"

#include <cstdint>
#include <set>
#include <tuple>

namespace {
constexpr std::uint32_t probe_width = 400;
constexpr std::uint32_t probe_height = 200;

constexpr const char *effect_source = R"(
uniform float4x4 ViewProj;
uniform texture2d backdrop;

struct VertData {
	float4 pos : POSITION;
};

VertData VSDefault(VertData v)
{
	VertData o;
	o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
	return o;
}

float4 PSDraw(VertData v) : TARGET
{
	float4 c = backdrop.Load(int3(v.pos.xy, 0));
	return float4(c.rgb * c.rgb, 1.0);
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(v);
		pixel_shader = PSDraw(v);
	}
}
)";

using target_signature = std::tuple<std::uint32_t, std::uint32_t, int>;

struct backdrop_probe {
	gs_effect_t *effect = nullptr;
	gs_texture_t *backdrop_copy = nullptr;
	std::set<target_signature> logged_targets;
};

// video_render はプレビューやプロジェクターの分だけ毎フレーム呼ばれるので、同じ描画先は 1 回だけ記録する
void log_target_once(backdrop_probe *probe, gs_texture_t *target)
{
	const target_signature signature = target ? target_signature{gs_texture_get_width(target),
								     gs_texture_get_height(target),
								     gs_texture_get_color_format(target)}
						  : target_signature{0, 0, -1};
	if (!probe->logged_targets.insert(signature).second) {
		return;
	}

	if (!target) {
		obs_log(LOG_INFO, "backdrop probe: render target is NULL");
		return;
	}
	obs_log(LOG_INFO, "backdrop probe: render target %ux%u format=%d srgb_fb=%d", std::get<0>(signature),
		std::get<1>(signature), std::get<2>(signature), gs_framebuffer_srgb_enabled());
}

bool matches_target(gs_texture_t *copy, gs_texture_t *target)
{
	return copy && gs_texture_get_width(copy) == gs_texture_get_width(target) &&
	       gs_texture_get_height(copy) == gs_texture_get_height(target) &&
	       gs_texture_get_color_format(copy) == gs_texture_get_color_format(target);
}

const char *probe_get_name(void *)
{
	return "Backdrop Probe";
}

void *probe_create(obs_data_t *, obs_source_t *)
{
	auto *probe = new backdrop_probe;

	char *error = nullptr;
	obs_enter_graphics();
	probe->effect = gs_effect_create(effect_source, "backdrop-probe.effect", &error);
	obs_leave_graphics();
	if (!probe->effect) {
		obs_log(LOG_ERROR, "backdrop probe: effect error: %s", error ? error : "(unknown)");
	}
	bfree(error);

	return probe;
}

void probe_destroy(void *data)
{
	auto *probe = static_cast<backdrop_probe *>(data);

	obs_enter_graphics();
	if (probe->backdrop_copy) {
		gs_texture_destroy(probe->backdrop_copy);
	}
	if (probe->effect) {
		gs_effect_destroy(probe->effect);
	}
	obs_leave_graphics();

	delete probe;
}

std::uint32_t probe_get_width(void *)
{
	return probe_width;
}

std::uint32_t probe_get_height(void *)
{
	return probe_height;
}

void probe_render(void *data, gs_effect_t *)
{
	auto *probe = static_cast<backdrop_probe *>(data);
	if (!probe->effect) {
		return;
	}

	gs_texture_t *target = gs_get_render_target();
	log_target_once(probe, target);
	if (!target) {
		return;
	}

	if (!matches_target(probe->backdrop_copy, target)) {
		if (probe->backdrop_copy) {
			gs_texture_destroy(probe->backdrop_copy);
		}
		probe->backdrop_copy = gs_texture_create(gs_texture_get_width(target), gs_texture_get_height(target),
							 gs_texture_get_color_format(target), 1, nullptr, 0);
	}
	// 描画中のテクスチャはシェーダーから読めないので、コピーを経由する
	gs_copy_texture(probe->backdrop_copy, target);

	gs_effect_set_texture(gs_effect_get_param_by_name(probe->effect, "backdrop"), probe->backdrop_copy);
	while (gs_effect_loop(probe->effect, "Draw")) {
		gs_draw_sprite(nullptr, 0, probe_width, probe_height);
	}
}
} // namespace

void register_backdrop_probe()
{
	obs_source_info info = {
		.id = "font-n-clock-backdrop-probe",
		.type = OBS_SOURCE_TYPE_INPUT,
		.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
		.get_name = probe_get_name,
		.create = probe_create,
		.destroy = probe_destroy,
		.get_width = probe_get_width,
		.get_height = probe_get_height,
		.video_render = probe_render,
	};
	obs_register_source(&info);
}
