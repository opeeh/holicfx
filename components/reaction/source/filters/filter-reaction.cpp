// HolicFX - Reaction filter.
// Copyright (C) 2026 opeeh
// Licensed under the GNU General Public License, version 2 or later.

#include "filter-reaction.hpp"
#include "strings.hpp"
#include "obs/gs/gs-helper.hpp"
#include "util/util-logging.hpp"

#include "warning-disable.hpp"
#include <cmath>
#include <stdexcept>
#include <util/platform.h>
#include "warning-enable.hpp"

#define ST_PREFIX "<filter::reaction> "
#define D_LOG_ERROR(...) P_LOG_ERROR(ST_PREFIX __VA_ARGS__)
#define D_LOG_WARNING(...) P_LOG_WARN(ST_PREFIX __VA_ARGS__)
#define D_LOG_INFO(...) P_LOG_INFO(ST_PREFIX __VA_ARGS__)

#define ST_I18N "Filter.Reaction"
#define ST_I18N_DESCRIPTION ST_I18N ".Description"
#define ST_KEY_DESCRIPTION "Filter.Reaction.Description"
#define ST_I18N_CHANNELS ST_I18N ".Channels"
#define ST_KEY_CHANNELS "Filter.Reaction.Channels"
#define ST_I18N_TEST ST_I18N ".Test"
#define ST_KEY_TEST "Filter.Reaction.Test"
#define ST_I18N_SHAKE ST_I18N ".Shake"
#define ST_I18N_SHAKE_AMPLITUDE ST_I18N ".Shake.Amplitude"
#define ST_KEY_SHAKE_AMPLITUDE "Filter.Reaction.Shake.Amplitude"
#define ST_I18N_SHAKE_FREQUENCY ST_I18N ".Shake.Frequency"
#define ST_KEY_SHAKE_FREQUENCY "Filter.Reaction.Shake.Frequency"
#define ST_I18N_SHAKE_ROTATION ST_I18N ".Shake.Rotation"
#define ST_KEY_SHAKE_ROTATION "Filter.Reaction.Shake.Rotation"
#define ST_I18N_SPLIT ST_I18N ".Split"
#define ST_KEY_SPLIT "Filter.Reaction.Split"
#define ST_I18N_FLASH ST_I18N ".Flash"
#define ST_I18N_FLASH_COLOR ST_I18N ".Flash.Color"
#define ST_KEY_FLASH_COLOR "Filter.Reaction.Flash.Color"
#define ST_I18N_FLASH_STRENGTH ST_I18N ".Flash.Strength"
#define ST_KEY_FLASH_STRENGTH "Filter.Reaction.Flash.Strength"
#define ST_I18N_CURVE ST_I18N ".Curve"
#define ST_KEY_CURVE "Filter.Reaction.Curve"
#define ST_I18N_CURVE_LINEAR ST_I18N ".Curve.Linear"
#define ST_I18N_CURVE_SMOOTH ST_I18N ".Curve.Smooth"
#define ST_I18N_CURVE_HOLD ST_I18N ".Curve.Hold"

using namespace streamfx::filter::reaction;

static constexpr std::string_view HELP_URL         = "https://github.com/opeeh/holicfx#reaction";
static constexpr double           PI               = 3.14159265358979323846;
static constexpr double           TEST_STRENGTH    = 1.0;
static constexpr int64_t          TEST_DURATION_MS = 1500;

// Deterministic noise in [0, 1) for (impulse, step, salt): every instance on a channel moves the same way.
static float noise(uint64_t serial, int64_t step, uint64_t salt)
{
	uint64_t z = serial * 0x9E3779B97F4A7C15ull + static_cast<uint64_t>(step) * 0xBF58476D1CE4E5B9ull + salt * 0x94D049BB133111EBull;
	z          = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
	z          = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
	z          = z ^ (z >> 31);
	return static_cast<float>(static_cast<double>(z >> 11) / 9007199254740992.0);
}

static float envelope(curve c, float t)
{
	t = std::clamp(t, 0.f, 1.f);
	switch (c) {
	case curve::Linear:
		return 1.f - t;
	case curve::Hold:
		return t < 0.85f ? 1.f : (1.f - t) / 0.15f;
	case curve::Smooth:
	default:
		return (1.f - t) * (1.f - t);
	}
}

reaction_instance::reaction_instance(obs_data_t* settings, obs_source_t* self)
	: obs::source_instance(settings, self), _effect(), _lock(), _channels(), _amplitude(0), _frequency(1), _rotation(0), _split(0), _flash_color{1, 1, 1}, _flash_strength(0), _curve(curve::Smooth),
	  _active(false), _offset{0, 0}, _angle(0), _split_now(0), _flash_now(0)
{
	try {
		auto gctx = streamfx::obs::gs::context();
		_effect   = streamfx::obs::gs::effect::create(streamfx::data_file_path("effects/reaction.effect"));
	} catch (const std::exception& ex) {
		D_LOG_ERROR("Failed to load the Reaction effect: %s", ex.what());
	}
	update(settings);
}

reaction_instance::~reaction_instance() {}

void reaction_instance::load(obs_data_t* settings)
{
	update(settings);
}

void reaction_instance::migrate(obs_data_t* settings, uint64_t version) {}

void reaction_instance::update(obs_data_t* settings)
{
	auto     channels = streamfx::impulse::parse_channels(obs_data_get_string(settings, ST_KEY_CHANNELS));
	uint32_t color    = static_cast<uint32_t>(obs_data_get_int(settings, ST_KEY_FLASH_COLOR));
	int64_t  c        = obs_data_get_int(settings, ST_KEY_CURVE);

	std::unique_lock<std::mutex> lock(_lock);
	_channels       = std::move(channels);
	_amplitude      = static_cast<float>(std::max(0., obs_data_get_double(settings, ST_KEY_SHAKE_AMPLITUDE)));
	_frequency      = static_cast<float>(std::clamp(obs_data_get_double(settings, ST_KEY_SHAKE_FREQUENCY), 0.5, 60.));
	_rotation       = static_cast<float>(std::max(0., obs_data_get_double(settings, ST_KEY_SHAKE_ROTATION)));
	_split          = static_cast<float>(std::max(0., obs_data_get_double(settings, ST_KEY_SPLIT)));
	_flash_color[0] = static_cast<float>(color & 0xFF) / 255.f;
	_flash_color[1] = static_cast<float>((color >> 8) & 0xFF) / 255.f;
	_flash_color[2] = static_cast<float>((color >> 16) & 0xFF) / 255.f;
	_flash_strength = static_cast<float>(std::clamp(obs_data_get_double(settings, ST_KEY_FLASH_STRENGTH) / 100., 0., 1.));
	_curve          = (c >= 0 && c <= 2) ? static_cast<curve>(c) : curve::Smooth;
}

gs_color_space reaction_instance::video_get_color_space(size_t count, const gs_color_space* preferred_spaces)
{
	obs_source_t* target = obs_filter_get_target(_self);
	return target ? obs_source_get_color_space(target, count, preferred_spaces) : GS_CS_SRGB;
}

void reaction_instance::video_tick(float seconds)
{
	_active = false;

	uint64_t                       now = os_gettime_ns();
	streamfx::impulse::state       st;
	float                          env = 0.f;
	float                          amplitude, frequency, rotation, split, flash;
	curve                          crv;
	{
		std::unique_lock<std::mutex> lock(_lock);
		if (_channels.empty())
			return;
		amplitude = _amplitude;
		frequency = _frequency;
		rotation  = _rotation;
		split     = _split;
		flash     = _flash_strength;
		crv       = _curve;
		if (!streamfx::impulse::strongest(
				_channels, now, [now, crv](const streamfx::impulse::state& s) { return s.strength * envelope(crv, s.progress(now)); }, st, env))
			return;
	}
	if (env <= 0.f)
		return;

	// Shake: every 1/frequency seconds a new target point on the other side of the center (with a
	// random angle and length), eased in between. Rotation follows its own random targets.
	double  steps = st.elapsed(now) * frequency;
	int64_t k     = static_cast<int64_t>(std::floor(steps));
	float   fr    = static_cast<float>(steps - static_cast<double>(k));
	float   ease  = fr * fr * (3.f - 2.f * fr);
	float   base  = noise(st.serial, -1, 7) * static_cast<float>(2. * PI);
	auto    point = [&](int64_t i, float& x, float& y) {
        float a = static_cast<float>(static_cast<double>(i) * PI) + (noise(st.serial, i, 1) - 0.5f) * 1.6f + base;
        float m = 0.6f + 0.4f * noise(st.serial, i, 2);
        x       = std::cos(a) * m;
        y       = std::sin(a) * m;
	};
	float x0, y0, x1, y1;
	point(k, x0, y0);
	point(k + 1, x1, y1);
	float r0 = noise(st.serial, k, 3) * 2.f - 1.f;
	float r1 = noise(st.serial, k + 1, 3) * 2.f - 1.f;

	_offset[0] = (x0 + (x1 - x0) * ease) * amplitude * env;
	_offset[1] = (y0 + (y1 - y0) * ease) * amplitude * env;
	_angle     = (r0 + (r1 - r0) * ease) * rotation * env * static_cast<float>(PI / 180.);
	_split_now = split * env;
	_flash_now = std::clamp(flash * env, 0.f, 1.f);

	// Nothing visible (all effects off): stay skipped.
	_active = (std::abs(_offset[0]) >= 0.01f) || (std::abs(_offset[1]) >= 0.01f) || (std::abs(_angle) >= 1e-5f) || (_split_now >= 0.01f) || (_flash_now >= 1.f / 512.f);
}

void reaction_instance::video_render(gs_effect_t* effect)
{
	obs_source_t* parent = obs_filter_get_parent(_self);
	obs_source_t* target = obs_filter_get_target(_self);
	uint32_t      width  = target ? obs_source_get_base_width(target) : 0;
	uint32_t      height = target ? obs_source_get_base_height(target) : 0;

	// No impulse (the usual case): pass the source through at no cost.
	if (!_active || !_effect || !parent || !target || !width || !height) {
		obs_source_skip_video_filter(_self);
		return;
	}

#if defined(ENABLE_PROFILING) && !defined(D_PLATFORM_MAC) && _DEBUG
	streamfx::obs::gs::debug_marker gdmp{streamfx::obs::gs::debug_color_source, "Reaction '%s' on '%s'", obs_source_get_name(_self), obs_source_get_name(parent)};
#endif

	const gs_color_space preferred[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
	const gs_color_space space       = obs_source_get_color_space(target, sizeof(preferred) / sizeof(preferred[0]), preferred);
	const gs_color_format format     = gs_get_format_from_space(space);
	if (!obs_source_process_filter_begin_with_color_space(_self, format, space, OBS_NO_DIRECT_RENDERING)) {
		return;
	}

	gs_effect_t* fx = _effect.get_object();
	if (auto p = gs_effect_get_param_by_name(fx, "Size"); p) {
		vec2 v;
		vec2_set(&v, static_cast<float>(width), static_cast<float>(height));
		gs_effect_set_vec2(p, &v);
	}
	if (auto p = gs_effect_get_param_by_name(fx, "Offset"); p) {
		vec2 v;
		vec2_set(&v, _offset[0], _offset[1]);
		gs_effect_set_vec2(p, &v);
	}
	if (auto p = gs_effect_get_param_by_name(fx, "Rotation"); p) {
		vec2 v;
		vec2_set(&v, std::cos(_angle), std::sin(_angle));
		gs_effect_set_vec2(p, &v);
	}
	if (auto p = gs_effect_get_param_by_name(fx, "Split"); p) {
		vec2 v;
		vec2_set(&v, _split_now, 0.f);
		gs_effect_set_vec2(p, &v);
	}
	if (auto p = gs_effect_get_param_by_name(fx, "Flash"); p) {
		vec4 v;
		{
			std::unique_lock<std::mutex> lock(_lock);
			vec4_set(&v, _flash_color[0], _flash_color[1], _flash_color[2], _flash_now);
		}
		gs_effect_set_vec4(p, &v);
	}

	// The blend state is set by whoever draws us (the image is premultiplied, like every filter input).
	obs_source_process_filter_tech_end(_self, fx, width, height, "Draw");
}

void reaction_instance::test_impulse()
{
	std::vector<std::string> channels;
	{
		std::unique_lock<std::mutex> lock(_lock);
		channels = _channels;
	}
	if (channels.empty()) {
		D_LOG_WARNING("'%s' listens to no channel; set one before testing.", obs_source_get_name(_self));
		return;
	}
	for (const auto& ch : channels) {
		if (ch == streamfx::impulse::ANY_CHANNEL)
			continue;
		streamfx::impulse::trigger(ch, TEST_STRENGTH, TEST_DURATION_MS);
	}
	if (channels.size() == 1 && channels[0] == streamfx::impulse::ANY_CHANNEL)
		streamfx::impulse::trigger("test", TEST_STRENGTH, TEST_DURATION_MS);
}

reaction_factory::reaction_factory() : obs::source_factory<reaction_factory, reaction_instance>(OBS_SOURCE_TYPE_FILTER)
{
	_info.id           = FILTER_ID;
	_info.type         = OBS_SOURCE_TYPE_FILTER;
	_info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;

	support_color_space(true);
	finish_setup();
}

reaction_factory::~reaction_factory() {}

const char* reaction_factory::get_name()
{
	return D_TRANSLATE(ST_I18N);
}

void reaction_factory::get_defaults2(obs_data_t* data)
{
	obs_data_set_default_string(data, ST_KEY_CHANNELS, "donate");
	obs_data_set_default_double(data, ST_KEY_SHAKE_AMPLITUDE, 12.);
	obs_data_set_default_double(data, ST_KEY_SHAKE_FREQUENCY, 14.);
	obs_data_set_default_double(data, ST_KEY_SHAKE_ROTATION, 1.5);
	obs_data_set_default_double(data, ST_KEY_SPLIT, 6.);
	obs_data_set_default_int(data, ST_KEY_FLASH_COLOR, 0xFFFFFFFF);
	obs_data_set_default_double(data, ST_KEY_FLASH_STRENGTH, 25.);
	obs_data_set_default_int(data, ST_KEY_CURVE, static_cast<int64_t>(curve::Smooth));
}

obs_properties_t* reaction_factory::get_properties2(reaction_instance* data)
{
	obs_properties_t* pr = obs_properties_create();

	obs_properties_add_button2(pr, S_MANUAL_OPEN, D_TRANSLATE(S_MANUAL_OPEN), on_manual_open, nullptr);

	{
		auto p = obs_properties_add_text(pr, ST_KEY_DESCRIPTION, D_TRANSLATE(ST_I18N_DESCRIPTION), OBS_TEXT_INFO);
		obs_property_text_set_info_word_wrap(p, true);
	}

	{
		auto p = obs_properties_add_text(pr, ST_KEY_CHANNELS, D_TRANSLATE(ST_I18N_CHANNELS), OBS_TEXT_DEFAULT);
		obs_property_set_long_description(p, D_TRANSLATE(ST_I18N_CHANNELS ".Description"));
	}

	if (data) {
		obs_properties_add_button2(pr, ST_KEY_TEST, D_TRANSLATE(ST_I18N_TEST), on_test, data);
	}

	{
		obs_properties_t* grp = obs_properties_create();
		obs_properties_add_group(pr, ST_I18N_SHAKE, D_TRANSLATE(ST_I18N_SHAKE), OBS_GROUP_NORMAL, grp);

		auto p = obs_properties_add_float_slider(grp, ST_KEY_SHAKE_AMPLITUDE, D_TRANSLATE(ST_I18N_SHAKE_AMPLITUDE), 0., 200., 0.5);
		obs_property_float_set_suffix(p, " px");
		p = obs_properties_add_float_slider(grp, ST_KEY_SHAKE_FREQUENCY, D_TRANSLATE(ST_I18N_SHAKE_FREQUENCY), 0.5, 60., 0.5);
		obs_property_float_set_suffix(p, " Hz");
		p = obs_properties_add_float_slider(grp, ST_KEY_SHAKE_ROTATION, D_TRANSLATE(ST_I18N_SHAKE_ROTATION), 0., 45., 0.1);
		obs_property_float_set_suffix(p, " °");
	}

	{
		auto p = obs_properties_add_float_slider(pr, ST_KEY_SPLIT, D_TRANSLATE(ST_I18N_SPLIT), 0., 100., 0.5);
		obs_property_float_set_suffix(p, " px");
		obs_property_set_long_description(p, D_TRANSLATE(ST_I18N_SPLIT ".Description"));
	}

	{
		obs_properties_t* grp = obs_properties_create();
		obs_properties_add_group(pr, ST_I18N_FLASH, D_TRANSLATE(ST_I18N_FLASH), OBS_GROUP_NORMAL, grp);

		obs_properties_add_color(grp, ST_KEY_FLASH_COLOR, D_TRANSLATE(ST_I18N_FLASH_COLOR));
		auto p = obs_properties_add_float_slider(grp, ST_KEY_FLASH_STRENGTH, D_TRANSLATE(ST_I18N_FLASH_STRENGTH), 0., 100., 1.);
		obs_property_float_set_suffix(p, " %");
	}

	{
		auto p = obs_properties_add_list(pr, ST_KEY_CURVE, D_TRANSLATE(ST_I18N_CURVE), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
		obs_property_list_add_int(p, D_TRANSLATE(ST_I18N_CURVE_SMOOTH), static_cast<int64_t>(curve::Smooth));
		obs_property_list_add_int(p, D_TRANSLATE(ST_I18N_CURVE_LINEAR), static_cast<int64_t>(curve::Linear));
		obs_property_list_add_int(p, D_TRANSLATE(ST_I18N_CURVE_HOLD), static_cast<int64_t>(curve::Hold));
		obs_property_set_long_description(p, D_TRANSLATE(ST_I18N_CURVE ".Description"));
	}

	return pr;
}

bool reaction_factory::on_manual_open(obs_properties_t* props, obs_property_t* property, void* data)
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

bool reaction_factory::on_test(obs_properties_t* props, obs_property_t* property, void* data)
{
	try {
		if (data)
			static_cast<reaction_instance*>(data)->test_impulse();
	} catch (...) {
		D_LOG_ERROR("Test impulse failed.", "");
	}
	return false;
}

std::shared_ptr<reaction_factory> reaction_factory::instance()
{
	static std::weak_ptr<reaction_factory> winst;
	static std::mutex                      mtx;

	std::unique_lock<decltype(mtx)> lock(mtx);
	auto                            instance = winst.lock();
	if (!instance) {
		instance = std::shared_ptr<reaction_factory>(new reaction_factory());
		winst    = instance;
	}
	return instance;
}

static std::shared_ptr<reaction_factory> loader_instance;

static auto loader = streamfx::loader(
	[]() { // Initializer
		loader_instance = reaction_factory::instance();
	},
	[]() { // Finalizer
		loader_instance.reset();
	},
	streamfx::loader_priority::NORMAL);
