// HolicFX (2026): audio input for the Shader filter, source and transition. See gfx-shader-audio.hpp.

#include "gfx-shader-audio.hpp"
#include "obs/gs/gs-helper.hpp"

#include "warning-disable.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <media-io/audio-io.h>
#include <util/platform.h>
#include "warning-enable.hpp"

namespace {
	constexpr float    pi             = 3.14159265358979323846f;
	constexpr float    fall_seconds   = 0.15f;      // time for a value to fall to 1/e
	constexpr uint64_t silence_ns     = 500000000ull; // no sound for this long: AudioInfo.y = 0
	constexpr float    retry_seconds  = 1.f;

	// In-place iterative radix-2 FFT, size must be a power of two.
	void fft(std::vector<std::complex<float>>& a)
	{
		size_t const n = a.size();
		for (size_t i = 1, j = 0; i < n; i++) {
			size_t bit = n >> 1;
			for (; j & bit; bit >>= 1) {
				j ^= bit;
			}
			j ^= bit;
			if (i < j) {
				std::swap(a[i], a[j]);
			}
		}
		for (size_t len = 2; len <= n; len <<= 1) {
			float const               angle = -2.f * pi / float(len);
			std::complex<float> const wlen(std::cos(angle), std::sin(angle));
			for (size_t i = 0; i < n; i += len) {
				std::complex<float> w(1.f, 0.f);
				for (size_t k = 0; k < len / 2; k++) {
					std::complex<float> u = a[i + k];
					std::complex<float> v = a[i + k + len / 2] * w;
					a[i + k]              = u + v;
					a[i + k + len / 2]    = u - v;
					w *= wlen;
				}
			}
		}
	}

	float to_unit(float amplitude)
	{
		using streamfx::gfx::shader::audio_analyzer;
		float db = 20.f * std::log10(std::max(amplitude, 1e-9f));
		return std::clamp((db - audio_analyzer::min_db) / -audio_analyzer::min_db, 0.f, 1.f);
	}
} // namespace

namespace streamfx::gfx::shader {
	void audio_analyzer::analyze(const float* samples, uint32_t sample_rate, float* bands, float* levels)
	{
		std::vector<std::complex<float>> spec(fft_size);
		float                            window_sum = 0.f;
		double                           square_sum = 0.;
		for (size_t i = 0; i < fft_size; i++) {
			float w = 0.5f - 0.5f * std::cos(2.f * pi * float(i) / float(fft_size - 1)); // Hann
			spec[i] = {samples[i] * w, 0.f};
			window_sum += w;
			square_sum += double(samples[i]) * double(samples[i]);
		}
		fft(spec);

		// Amplitude of a sine at each bin (0 dB = full scale sine).
		size_t const       bins = fft_size / 2;
		std::vector<float> amp(bins);
		for (size_t i = 0; i < bins; i++) {
			amp[i] = 2.f * std::abs(spec[i]) / window_sum;
		}
		float const bin_hz = float(sample_rate) / float(fft_size);

		// Each band takes the strongest bin between its edges; a band narrower than a bin takes the bin it falls in.
		float const ratio = std::pow(high_hz / low_hz, 1.f / float(band_count));
		for (size_t b = 0; b < band_count; b++) {
			float  lo   = low_hz * std::pow(ratio, float(b));
			float  hi   = lo * ratio;
			size_t i0   = std::min(bins - 1, size_t(std::floor(lo / bin_hz)));
			size_t i1   = std::min(bins - 1, std::max(i0, size_t(std::ceil(hi / bin_hz))));
			float  peak = 0.f;
			for (size_t i = i0; i <= i1; i++) {
				peak = std::max(peak, amp[i]);
			}
			bands[b] = to_unit(peak);
		}

		auto average = [&](float from_hz, float to_hz) {
			float  sum = 0.f;
			size_t n   = 0;
			for (size_t b = 0; b < band_count; b++) {
				float center = low_hz * std::pow(ratio, float(b) + 0.5f);
				if (center >= from_hz && center < to_hz) {
					sum += bands[b];
					n++;
				}
			}
			return n ? sum / float(n) : 0.f;
		};
		// RMS of a full scale sine is 1/sqrt(2): scale so that it reads as 0 dB.
		levels[0] = to_unit(float(std::sqrt(square_sum / double(fft_size))) * 1.41421356f);
		levels[1] = average(30.f, 250.f);
		levels[2] = average(250.f, 2000.f);
		levels[3] = average(2000.f, 16000.f);
	}

	audio_analyzer::audio_analyzer(obs_source_t* self) : _self(self), _name(), _source(nullptr), _retry(0.f), _ring(fft_size, 0.f), _write(0), _last_audio_ns(0), _sample_rate(48000), _bands(), _levels(), _upload(true), _has_audio(false)
	{
		if (audio_t* audio = obs_get_audio(); audio) {
			_sample_rate = audio_output_get_sample_rate(audio);
		}
	}

	audio_analyzer::~audio_analyzer()
	{
		detach();
		auto gctx = streamfx::obs::gs::context();
		_texture.reset();
	}

	void audio_analyzer::detach()
	{
		if (_source) {
			if (obs_source_t* src = obs_weak_source_get_source(_source); src) {
				obs_source_remove_audio_capture_callback(src, on_audio, this);
				obs_source_release(src);
			}
			obs_weak_source_release(_source);
			_source = nullptr;
		}
	}

	void audio_analyzer::set_source(std::string const& name)
	{
		if (name == _name) {
			return;
		}
		detach();
		_name  = name;
		_retry = 0.f;
		std::lock_guard<std::mutex> lk(_lock);
		std::fill(_ring.begin(), _ring.end(), 0.f);
	}

	void audio_analyzer::on_audio(void* param, obs_source_t*, const struct audio_data* data, bool muted)
	{
		auto*       self     = reinterpret_cast<audio_analyzer*>(param);
		audio_t*    audio    = obs_get_audio();
		size_t      channels = audio ? audio_output_get_channels(audio) : 2;
		std::lock_guard<std::mutex> lk(self->_lock);
		for (uint32_t f = 0; f < data->frames; f++) {
			float sum = 0.f;
			size_t used = 0;
			for (size_t c = 0; c < channels && c < MAX_AV_PLANES; c++) {
				if (data->data[c]) {
					sum += reinterpret_cast<const float*>(data->data[c])[f];
					used++;
				}
			}
			self->_ring[self->_write] = (muted || !used) ? 0.f : sum / float(used);
			self->_write              = (self->_write + 1) % fft_size;
		}
		if (!muted) {
			self->_last_audio_ns = os_gettime_ns();
		}
	}

	void audio_analyzer::tick(float seconds)
	{
		// Attach (again) when the source exists, at most once per second.
		bool attached = false;
		if (_source) {
			if (obs_source_t* src = obs_weak_source_get_source(_source); src) {
				attached = true;
				obs_source_release(src);
			} else {
				detach();
			}
		}
		if (!attached && !_name.empty()) {
			_retry -= seconds;
			if (_retry <= 0.f) {
				_retry            = retry_seconds;
				obs_source_t* src = nullptr;
				if (_name == parent_name) {
					if (obs_source_t* parent = _self ? obs_filter_get_parent(_self) : nullptr; parent) {
						src = obs_source_get_ref(parent);
					}
				} else {
					src = obs_get_source_by_name(_name.c_str());
				}
				if (src) {
					obs_source_add_audio_capture_callback(src, on_audio, this);
					_source  = obs_source_get_weak_source(src);
					attached = true;
					obs_source_release(src);
				}
			}
		}

		std::vector<float> samples(fft_size);
		uint64_t           last = 0;
		{
			std::lock_guard<std::mutex> lk(_lock);
			for (size_t i = 0; i < fft_size; i++) {
				samples[i] = _ring[(_write + i) % fft_size];
			}
			last = _last_audio_ns;
		}
		_has_audio = attached && last && (os_gettime_ns() - last) < silence_ns;

		std::array<float, band_count> bands{};
		std::array<float, 4>          levels{};
		if (_has_audio) {
			analyze(samples.data(), _sample_rate, bands.data(), levels.data());
		}
		float const keep = std::exp(-std::max(seconds, 0.f) / fall_seconds);
		for (size_t b = 0; b < band_count; b++) {
			_bands[b] = std::max(bands[b], _bands[b] * keep);
		}
		for (size_t l = 0; l < 4; l++) {
			_levels[l] = std::max(levels[l], _levels[l] * keep);
		}
		_upload = true;
	}

	std::shared_ptr<streamfx::obs::gs::texture> audio_analyzer::spectrum()
	{
		if (!_texture) {
			_texture = std::make_shared<streamfx::obs::gs::texture>(uint32_t(band_count), 1u, GS_R32F, 1u, nullptr, streamfx::obs::gs::texture::flags::Dynamic);
			_upload  = true;
		}
		if (_upload) {
			uint8_t* ptr      = nullptr;
			uint32_t linesize = 0;
			if (gs_texture_map(_texture->get_object(), &ptr, &linesize)) {
				std::memcpy(ptr, _bands.data(), sizeof(float) * band_count);
				gs_texture_unmap(_texture->get_object());
			}
			_upload = false;
		}
		return _texture;
	}

	std::array<float, 4> audio_analyzer::levels()
	{
		return _levels;
	}

	std::array<float, 4> audio_analyzer::info()
	{
		return {float(band_count), _has_audio ? 1.f : 0.f, float(_sample_rate), 0.f};
	}
} // namespace streamfx::gfx::shader
