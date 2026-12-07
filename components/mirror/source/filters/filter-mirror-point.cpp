// HolicFX - Mirror Point filter.
// Copyright (C) 2026 opeeh
// Licensed under the GNU General Public License, version 2 or later.

#include "filter-mirror-point.hpp"
#include "strings.hpp"
#include "obs/gs/gs-helper.hpp"
#include "util/util-logging.hpp"

#include "warning-disable.hpp"
#include <array>
#include <cstring>
#include <stdexcept>
#include "warning-enable.hpp"

#define ST_PREFIX "<filter::mirror_point> "
#define D_LOG_ERROR(...) P_LOG_ERROR(ST_PREFIX __VA_ARGS__)
#define D_LOG_WARNING(...) P_LOG_WARN(ST_PREFIX __VA_ARGS__)
#define D_LOG_INFO(...) P_LOG_INFO(ST_PREFIX __VA_ARGS__)

#define ST_I18N "Filter.MirrorPoint"
#define ST_I18N_DESCRIPTION ST_I18N ".Description"
#define ST_KEY_DESCRIPTION "Filter.MirrorPoint.Description"
#define ST_I18N_DELAY ST_I18N ".Delay"
#define ST_KEY_DELAY "Filter.MirrorPoint.Delay"
#define ST_I18N_DELAY_DESCRIPTION ST_I18N ".Delay.Description"
#define ST_I18N_DELAY_SUFFIX ST_I18N ".Delay.Suffix"

using namespace streamfx::filter::mirror_point;

static constexpr std::string_view HELP_URL = "https://github.com/opeeh/holicfx#mirror-point";

mirror_point_instance::mirror_point_instance(obs_data_t* settings, obs_source_t* self)
	: obs::source_instance(settings, self), _ring(), _head(0), _filled(0), _frame(0), _have(false), _in_render(false), _space(GS_CS_SRGB), _format(GS_RGBA), _srgb(false), _delay(0),
	  _audio_lock(), _audio_listeners(), _audio_next(1)
{
	update(settings);
}

mirror_point_instance::~mirror_point_instance()
{
	{
		std::unique_lock<std::mutex> lock(_audio_lock);
		_audio_listeners.clear();
	}
	_ring.clear(); // render targets enter the graphics context themselves
}

void mirror_point_instance::load(obs_data_t* settings)
{
	update(settings);
}

void mirror_point_instance::migrate(obs_data_t* settings, uint64_t version) {}

void mirror_point_instance::update(obs_data_t* settings)
{
	int64_t delay = obs_data_get_int(settings, ST_KEY_DELAY);
	if (delay < 0)
		delay = 0;
	if (delay > MAX_DELAY_FRAMES)
		delay = MAX_DELAY_FRAMES;
	_delay = static_cast<uint32_t>(delay);
}

gs_color_space mirror_point_instance::video_get_color_space(size_t count, const gs_color_space* preferred_spaces)
{
	return _space;
}

void mirror_point_instance::video_tick(float seconds)
{
	obs_source_t* target = obs_filter_get_target(_self);
	if (!target)
		return;

	std::array<gs_color_space, 1> preferred = {GS_CS_SRGB};
	_space                                  = obs_source_get_color_space(target, preferred.size(), preferred.data());
	switch (_space) {
	case GS_CS_SRGB:
		_format = GS_RGBA;
		break;
	case GS_CS_SRGB_16F:
	case GS_CS_709_EXTENDED:
	case GS_CS_709_SCRGB:
		_format = GS_RGBA16F;
		break;
	default:
		_format = GS_RGBA_UNORM;
	}

	if ((obs_source_get_output_flags(target) & OBS_SOURCE_SRGB) == OBS_SOURCE_SRGB) {
		_srgb = (_space <= GS_CS_SRGB_16F);
	} else {
		_srgb = false;
	}
}

void mirror_point_instance::apply_delay()
{
	size_t want = static_cast<size_t>(_delay.load()) + 1;
	if (_ring.size() != want) {
		_ring.clear();
		_ring.resize(want);
		_head   = 0;
		_filled = 0;
		_have   = false;
	}
}

bool mirror_point_instance::capture(uint32_t width, uint32_t height)
{
	// Next slot of the ring; with no delay the ring has one slot.
	_head = (_filled == 0) ? 0 : ((_head + 1) % _ring.size());
	slot_t& slot = _ring[_head];
	slot.valid   = false;
	if (!slot.rt || (slot.rt->get_color_format() != _format)) {
		slot.rt = std::make_shared<streamfx::obs::gs::rendertarget>(_format, GS_ZS_NONE);
	}

	gs_effect_t* default_effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	bool         previous_srgb  = gs_framebuffer_srgb_enabled();
	bool         previous_lsrgb = gs_get_linear_srgb();
	gs_set_linear_srgb(_srgb);
	gs_enable_framebuffer_srgb(false);

	bool ok = false;
	if (obs_source_process_filter_begin_with_color_space(_self, _format, _space, OBS_NO_DIRECT_RENDERING)) {
		try {
			auto op = slot.rt->render(width, height, _space);

			gs_blend_state_push();
			gs_reset_blend_state();
			gs_enable_blending(false);
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
			gs_enable_color(true, true, true, true);
			gs_set_cull_mode(GS_NEITHER);
			gs_enable_depth_test(false);
			gs_depth_function(GS_ALWAYS);
			gs_enable_stencil_test(false);
			gs_enable_stencil_write(false);
			gs_stencil_function(GS_STENCIL_BOTH, GS_ALWAYS);
			gs_stencil_op(GS_STENCIL_BOTH, GS_KEEP, GS_KEEP, GS_KEEP);
			gs_ortho(0, static_cast<float>(width), 0, static_cast<float>(height), -1., 1.);
			vec4 clr = {0., 0., 0., 0.};
			gs_clear(GS_CLEAR_COLOR, &clr, 0., 0);

			obs_source_process_filter_end(_self, default_effect, width, height);
			gs_blend_state_pop();
			ok = true;
		} catch (const std::exception& ex) {
			D_LOG_ERROR("Failed to capture '%s': %s", obs_source_get_name(_self), ex.what());
		} catch (...) {
			D_LOG_ERROR("Failed to capture '%s'.", obs_source_get_name(_self));
		}
	}

	gs_set_linear_srgb(previous_lsrgb);
	gs_enable_framebuffer_srgb(previous_srgb);

	if (ok) {
		slot.width  = width;
		slot.height = height;
		slot.valid  = true;
		if (_filled < _ring.size())
			_filled++;
	}
	return ok;
}

const mirror_point_instance::slot_t* mirror_point_instance::published_slot()
{
	if (!_have || _filled == 0 || _ring.empty())
		return nullptr;
	// With a delay of N frames publish the frame captured N frames ago; until the ring is full,
	// publish the oldest frame there is.
	size_t back = std::min<size_t>(static_cast<size_t>(_ring.size() - 1), _filled - 1);
	size_t idx  = (_head + _ring.size() - back) % _ring.size();
	const slot_t& s = _ring[idx];
	return s.valid ? &s : nullptr;
}

bool mirror_point_instance::draw_texture(gs_effect_t* effect, gs_texture_t* tex, uint32_t width, uint32_t height)
{
	if (!tex)
		return false;

	gs_effect_t* default_effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_t* final_effect   = effect ? effect : default_effect;
	gs_eparam_t* param          = gs_effect_get_param_by_name(final_effect, "image");
	if (!param)
		return false;

	// Do not touch the blend state: it is set by whoever draws us.
	gs_set_cull_mode(GS_NEITHER);
	gs_enable_color(true, true, true, true);
	gs_enable_depth_test(false);
	gs_depth_function(GS_ALWAYS);
	gs_enable_stencil_test(false);
	gs_enable_stencil_write(false);
	gs_stencil_function(GS_STENCIL_BOTH, GS_ALWAYS);
	gs_stencil_op(GS_STENCIL_BOTH, GS_ZERO, GS_ZERO, GS_ZERO);

	const bool previous_srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(gs_get_linear_srgb());
	if (gs_get_linear_srgb()) {
		gs_effect_set_texture_srgb(param, tex);
	} else {
		gs_effect_set_texture(param, tex);
	}
	while (gs_effect_loop(final_effect, "Draw")) {
		gs_draw_sprite(nullptr, 0, width, height);
	}
	gs_enable_framebuffer_srgb(previous_srgb);
	return true;
}

void mirror_point_instance::video_render(gs_effect_t* effect)
{
	obs_source_t* parent = obs_filter_get_parent(_self);
	obs_source_t* target = obs_filter_get_target(_self);
	uint32_t      width  = target ? obs_source_get_base_width(target) : 0;
	uint32_t      height = target ? obs_source_get_base_height(target) : 0;

	if (!parent || !target || !width || !height) {
		obs_source_skip_video_filter(_self);
		return;
	}

	// Re-entered while capturing: the image loops back into itself (a mirror of this point is
	// somewhere above it in the chain). Draw nothing instead of recursing forever.
	if (_in_render) {
		return;
	}

#if defined(ENABLE_PROFILING) && !defined(D_PLATFORM_MAC) && _DEBUG
	streamfx::obs::gs::debug_marker gdmp{streamfx::obs::gs::debug_color_source, "Mirror Point '%s' on '%s'", obs_source_get_name(_self), obs_source_get_name(parent)};
#endif

	apply_delay();

	// Capture once per video frame. Later renders in the same frame (the source shown in several
	// places, or a Source Mirror asking for this point) reuse the capture, so the filters above the
	// point run once per frame.
	uint64_t frame = obs_get_video_frame_time();
	if (!_have || (_frame != frame)) {
		_in_render = true;
		bool ok    = capture(width, height);
		_in_render = false;
		_have      = ok;
		_frame     = frame;
		if (!ok) {
			obs_source_skip_video_filter(_self);
			return;
		}
	}

	// Pass the current (not delayed) image down the chain.
	const slot_t& cur = _ring[_head];
	if (!cur.valid || !draw_texture(effect, cur.rt->get_object(), cur.width, cur.height)) {
		obs_source_skip_video_filter(_self);
	}
}

obs_audio_data* mirror_point_instance::filter_audio(obs_audio_data* audio)
{
	if (!audio)
		return audio;
	std::unique_lock<std::mutex> lock(_audio_lock);
	for (auto& kv : _audio_listeners) {
		try {
			kv.second(audio);
		} catch (...) {
		}
	}
	return audio;
}

bool mirror_point_instance::is_fresh()
{
	return _have && (_frame == obs_get_video_frame_time());
}

bool mirror_point_instance::is_rendering()
{
	return _in_render;
}

std::pair<uint32_t, uint32_t> mirror_point_instance::published_size()
{
	auto s = published_slot();
	if (!s)
		return {0, 0};
	return {s->width, s->height};
}

bool mirror_point_instance::draw_published(gs_effect_t* effect)
{
	auto s = published_slot();
	if (!s)
		return false;
	return draw_texture(effect, s->rt->get_object(), s->width, s->height);
}

uint64_t mirror_point_instance::add_audio_listener(audio_listener_t listener)
{
	std::unique_lock<std::mutex> lock(_audio_lock);
	uint64_t                     token = _audio_next++;
	_audio_listeners.emplace(token, std::move(listener));
	return token;
}

void mirror_point_instance::remove_audio_listener(uint64_t token)
{
	std::unique_lock<std::mutex> lock(_audio_lock);
	_audio_listeners.erase(token);
}

mirror_point_instance* mirror_point_instance::from_source(obs_source_t* filter)
{
	if (!filter)
		return nullptr;
	const char* id = obs_source_get_unversioned_id(filter);
	if (!id || (strcmp(id, FILTER_ID) != 0))
		return nullptr;
	return static_cast<mirror_point_instance*>(obs_obj_get_data(filter));
}

mirror_point_factory::mirror_point_factory() : obs::source_factory<mirror_point_factory, mirror_point_instance>(OBS_SOURCE_TYPE_FILTER)
{
	_info.id           = FILTER_ID;
	_info.type         = OBS_SOURCE_TYPE_FILTER;
	_info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;

	// Sound passes through filter_audio for every filter that has it, whatever its flags. Not
	// setting OBS_SOURCE_AUDIO keeps the point in the "Effect Filters" list of video sources.
	_info.filter_audio = _filter_audio;

	support_color_space(true);
	finish_setup();
}

mirror_point_factory::~mirror_point_factory() {}

const char* mirror_point_factory::get_name()
{
	return D_TRANSLATE(ST_I18N);
}

void mirror_point_factory::get_defaults2(obs_data_t* data)
{
	obs_data_set_default_int(data, ST_KEY_DELAY, 0);
}

obs_properties_t* mirror_point_factory::get_properties2(mirror_point_instance* data)
{
	obs_properties_t* pr = obs_properties_create();

	obs_properties_add_button2(pr, S_MANUAL_OPEN, D_TRANSLATE(S_MANUAL_OPEN), on_manual_open, nullptr);

	{
		auto p = obs_properties_add_text(pr, ST_KEY_DESCRIPTION, D_TRANSLATE(ST_I18N_DESCRIPTION), OBS_TEXT_INFO);
		obs_property_text_set_info_word_wrap(p, true);
	}

	{
		auto p = obs_properties_add_int_slider(pr, ST_KEY_DELAY, D_TRANSLATE(ST_I18N_DELAY), 0, MAX_DELAY_FRAMES, 1);
		obs_property_int_set_suffix(p, D_TRANSLATE(ST_I18N_DELAY_SUFFIX));
		obs_property_set_long_description(p, D_TRANSLATE(ST_I18N_DELAY_DESCRIPTION));
	}

	return pr;
}

bool mirror_point_factory::on_manual_open(obs_properties_t* props, obs_property_t* property, void* data)
{
	try {
		streamfx::open_url(HELP_URL);
		return false;
	} catch (const std::exception& ex) {
		D_LOG_ERROR("Failed to open manual due to error: %s", ex.what());
		return false;
	} catch (...) {
		D_LOG_ERROR("Failed to open manual due to unknown error.", "");
		return false;
	}
}

std::shared_ptr<mirror_point_factory> mirror_point_factory::instance()
{
	static std::weak_ptr<mirror_point_factory> winst;
	static std::mutex                          mtx;

	std::unique_lock<decltype(mtx)> lock(mtx);
	auto                            instance = winst.lock();
	if (!instance) {
		instance = std::shared_ptr<mirror_point_factory>(new mirror_point_factory());
		winst    = instance;
	}
	return instance;
}

static std::shared_ptr<mirror_point_factory> loader_instance;

static auto loader = streamfx::loader(
	[]() { // Initializer
		loader_instance = mirror_point_factory::instance();
	},
	[]() { // Finalizer
		loader_instance.reset();
	},
	streamfx::loader_priority::NORMAL);
