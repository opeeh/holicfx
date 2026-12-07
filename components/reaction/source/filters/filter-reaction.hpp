// HolicFX - Reaction filter.
// Copyright (C) 2026 opeeh
// Licensed under the GNU General Public License, version 2 or later.
//
// Shakes, splits the colors of and flashes a source when an impulse arrives on one of its channels
// (see impulse.hpp). Without an impulse the filter is skipped, so it costs nothing.

#pragma once
#include "common.hpp"
#include "impulse.hpp"
#include "obs/gs/gs-effect.hpp"
#include "obs/obs-source-factory.hpp"

#include "warning-disable.hpp"
#include <mutex>
#include <string>
#include <vector>
#include "warning-enable.hpp"

namespace streamfx::filter::reaction {
	constexpr const char* FILTER_ID = S_PREFIX "filter-reaction";

	enum class curve : int64_t {
		Linear = 0, // 1 - t
		Smooth = 1, // (1 - t)^2, a fast start that settles softly
		Hold   = 2, // full strength, then a short fade over the last 15 %
	};

	class reaction_instance : public obs::source_instance {
		streamfx::obs::gs::effect _effect;

		// Settings (written by update(), read on the graphics thread).
		std::mutex               _lock;
		std::vector<std::string> _channels;
		float                    _amplitude; // px
		float                    _frequency; // Hz
		float                    _rotation;  // degrees
		float                    _split;     // px
		float                    _flash_color[3];
		float                    _flash_strength; // 0..1
		curve                    _curve;

		// State for the current frame (graphics thread).
		bool  _active;
		float _offset[2]; // px
		float _angle;     // radians
		float _split_now; // px
		float _flash_now; // 0..1

		public:
		reaction_instance(obs_data_t* settings, obs_source_t* self);
		virtual ~reaction_instance();

		virtual void load(obs_data_t* settings) override;
		virtual void migrate(obs_data_t* settings, uint64_t version) override;
		virtual void update(obs_data_t* settings) override;

		virtual gs_color_space video_get_color_space(size_t count, const gs_color_space* preferred_spaces) override;
		virtual void           video_tick(float seconds) override;
		virtual void           video_render(gs_effect_t* effect) override;

		// Starts a test impulse on the filter's channels.
		void test_impulse();
	};

	class reaction_factory : public obs::source_factory<filter::reaction::reaction_factory, filter::reaction::reaction_instance> {
		public:
		reaction_factory();
		virtual ~reaction_factory() override;

		virtual const char* get_name() override;

		virtual void get_defaults2(obs_data_t* data) override;

		virtual obs_properties_t* get_properties2(filter::reaction::reaction_instance* data) override;

		static bool on_manual_open(obs_properties_t* props, obs_property_t* property, void* data);
		static bool on_test(obs_properties_t* props, obs_property_t* property, void* data);

		public: // Singleton
		static std::shared_ptr<reaction_factory> instance();
	};
} // namespace streamfx::filter::reaction
