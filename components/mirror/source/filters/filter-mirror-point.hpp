// HolicFX - Mirror Point filter.
// Copyright (C) 2026 opeeh
// Licensed under the GNU General Public License, version 2 or later.
//
// A Mirror Point sits anywhere in the filter chain of a source and publishes the image (and sound)
// at that position. Source Mirror can pick the point and show that image. The point itself passes
// the image through unchanged.

#pragma once
#include "common.hpp"
#include "obs/gs/gs-rendertarget.hpp"
#include "obs/obs-source-factory.hpp"

#include "warning-disable.hpp"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>
#include "warning-enable.hpp"

namespace streamfx::filter::mirror_point {
	// Filter ID, also used by Source Mirror to recognize points in a filter chain.
	constexpr const char* FILTER_ID = S_PREFIX "filter-mirror-point";

	// Largest frame delay; each delayed frame keeps one full-size texture in video memory.
	constexpr uint32_t MAX_DELAY_FRAMES = 60;

	class mirror_point_instance : public obs::source_instance {
		struct slot_t {
			std::shared_ptr<streamfx::obs::gs::rendertarget> rt;
			uint32_t                                         width  = 0;
			uint32_t                                         height = 0;
			bool                                             valid  = false;
		};

		// Capture state (graphics thread only).
		std::vector<slot_t> _ring;
		size_t              _head;
		size_t              _filled;
		uint64_t            _frame;
		bool                _have;
		bool                _in_render;

		gs_color_space  _space;
		gs_color_format _format;
		bool            _srgb;

		std::atomic<uint32_t> _delay;

		// Audio listeners (Source Mirror instances), called on the audio thread.
		using audio_listener_t = std::function<void(const struct obs_audio_data*)>;
		std::mutex                           _audio_lock;
		std::map<uint64_t, audio_listener_t> _audio_listeners;
		uint64_t                             _audio_next;

		public:
		mirror_point_instance(obs_data_t* settings, obs_source_t* self);
		virtual ~mirror_point_instance();

		virtual void load(obs_data_t* settings) override;
		virtual void migrate(obs_data_t* settings, uint64_t version) override;
		virtual void update(obs_data_t* settings) override;

		virtual gs_color_space video_get_color_space(size_t count, const gs_color_space* preferred_spaces) override;
		virtual void           video_tick(float seconds) override;
		virtual void           video_render(gs_effect_t* effect) override;

		virtual struct obs_audio_data* filter_audio(struct obs_audio_data* audio) override;

		public /* For Source Mirror (graphics thread) */:
		// True if the point captured an image in the current video frame.
		bool is_fresh();

		// True while the point is capturing (re-entering it would be a loop).
		bool is_rendering();

		// Size of the published (possibly delayed) image; 0x0 if there is none.
		std::pair<uint32_t, uint32_t> published_size();

		// Draws the published (possibly delayed) image at 0,0. False if there is nothing to draw.
		bool draw_published(gs_effect_t* effect);

		public /* For Source Mirror (any thread) */:
		uint64_t add_audio_listener(audio_listener_t listener);
		void     remove_audio_listener(uint64_t token);

		// Returns the instance behind a filter source, or nullptr if it is not a Mirror Point.
		static mirror_point_instance* from_source(obs_source_t* filter);

		private:
		void        apply_delay();
		bool        capture(uint32_t width, uint32_t height);
		const slot_t* published_slot();
		bool        draw_texture(gs_effect_t* effect, gs_texture_t* tex, uint32_t width, uint32_t height);
	};

	class mirror_point_factory : public obs::source_factory<filter::mirror_point::mirror_point_factory, filter::mirror_point::mirror_point_instance> {
		public:
		mirror_point_factory();
		virtual ~mirror_point_factory() override;

		virtual const char* get_name() override;

		virtual void get_defaults2(obs_data_t* data) override;

		virtual obs_properties_t* get_properties2(filter::mirror_point::mirror_point_instance* data) override;

		static bool on_manual_open(obs_properties_t* props, obs_property_t* property, void* data);

		public: // Singleton
		static std::shared_ptr<mirror_point_factory> instance();
	};
} // namespace streamfx::filter::mirror_point
