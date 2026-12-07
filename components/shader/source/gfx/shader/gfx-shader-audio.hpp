// HolicFX (2026): audio input for the Shader filter, source and transition.
//
// A shader that declares any of these parameters gets the sound of a chosen source:
//   texture2d AudioSpectrum;  // band_count x 1, R32F: loudness of each band, 0 (-60 dB or less) to 1 (0 dB)
//   float4    AudioLevels;    // x: overall level, y: bass (30-250 Hz), z: mid (250-2000 Hz), w: treble (2-16 kHz), 0..1
//   float4    AudioInfo;      // x: band count, y: 1 if sound arrived in the last half second, z: sample rate, w: 0
// Bands are spaced evenly on a logarithmic frequency scale from 30 Hz to 16 kHz. Values rise at once
// and fall back over about 0.15 s, which keeps pulsing effects calm.

#pragma once
#include "common.hpp"
#include "obs/gs/gs-texture.hpp"

#include "warning-disable.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "warning-enable.hpp"

namespace streamfx::gfx::shader {
	class audio_analyzer {
		public:
		static constexpr size_t   fft_size    = 2048;
		static constexpr size_t   band_count  = 64;
		static constexpr float    min_db      = -60.f;
		static constexpr float    low_hz      = 30.f;
		static constexpr float    high_hz     = 16000.f;
		static constexpr char     parent_name[] = "@parent";

		// Pure analysis of fft_size mono samples, used by the analyzer and by the tests.
		// bands: band_count values 0..1, levels: 4 values 0..1 (see AudioLevels above).
		static void analyze(const float* samples, uint32_t sample_rate, float* bands, float* levels);

		audio_analyzer(obs_source_t* self);
		~audio_analyzer();

		// "" for none, parent_name for the source a filter sits on, otherwise the name of a source.
		void set_source(std::string const& name);

		// Video thread: (re)attach to the source when needed, analyze the newest samples, smooth.
		void tick(float seconds);

		// Graphics thread: the spectrum as a texture (updated on the first call after tick()).
		std::shared_ptr<streamfx::obs::gs::texture> spectrum();

		std::array<float, 4> levels();
		std::array<float, 4> info();

		private:
		static void on_audio(void* param, obs_source_t* source, const struct audio_data* data, bool muted);
		void        detach();

		obs_source_t*      _self;
		std::string        _name;
		obs_weak_source_t* _source;
		float              _retry;

		std::mutex         _lock; // guards the fields below that the audio thread writes
		std::vector<float> _ring;
		size_t             _write;
		uint64_t           _last_audio_ns;
		uint32_t           _sample_rate;

		std::array<float, band_count> _bands;
		std::array<float, 4>          _levels;
		bool                          _upload;
		bool                          _has_audio;

		std::shared_ptr<streamfx::obs::gs::texture> _texture;
	};
} // namespace streamfx::gfx::shader
