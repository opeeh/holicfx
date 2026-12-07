// HolicFX (2026): shared kernel shapes and the downscaled separable pass for the pixel based blurs.

#include "gfx-blur-kernel.hpp"
#include "obs/gs/gs-helper.hpp"

#include "warning-disable.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include "warning-enable.hpp"

namespace streamfx::gfx::blur {
	kernel_shape box_kernel(double_t size)
	{
		return {0.f, float(size + 1.0)};
	}

	kernel_shape gaussian_kernel(double_t size)
	{
		return {float(size), float(size * 2.0)};
	}

	kernel_shape gaussian_linear_kernel(double_t size)
	{
		// StreamFX picked the smallest sigma at which the normal density at (size + 1) rises above
		// 1/640. That has no answer above ~154, so from 127 on the ratio at 127 is kept.
		constexpr double_t threshold = 1.0 / 640.0;
		constexpr double_t keep_from = 127.0;
		constexpr double_t two_pi_sq = 2.5066282746310002;

		auto density = [=](double_t x, double_t h) { return std::exp(-(x * x) / (2.0 * h * h)) / (h * two_pi_sq); };
		auto sigma   = [&](double_t s) {
			double_t x  = s + 1.0;
			double_t lo = 1e-4, hi = x; // the density at x grows with h up to h = x
			for (int i = 0; i < 60; i++) {
				double_t mid = (lo + hi) * 0.5;
				(density(x, mid) > threshold ? hi : lo) = mid;
			}
			return hi;
		};

		double_t s = std::max(size, 0.0);
		double_t h = (s <= keep_from) ? sigma(s) : sigma(keep_from) * (s + 1.0) / (keep_from + 1.0);
		return {float(h), float(s + 1.0)};
	}

	kernel_shape scale_kernel(kernel_shape const& k, uint32_t factor)
	{
		if (factor <= 1) {
			return k;
		}
		float f = float(factor);
		return {k.sigma / f, (k.radius - 1.f) / f + 1.f};
	}

	void apply_kernel(streamfx::obs::gs::effect& effect, kernel_shape const& k)
	{
		effect.get_parameter("pSigma").set_float(k.sigma);
		effect.get_parameter("pRadius").set_float(k.radius);
	}

	downscaled_blur::downscaled_blur() : _gfx_util(::streamfx::gfx::util::get())
	{
		_pass_a = std::make_shared<streamfx::obs::gs::rendertarget>(GS_RGBA, GS_ZS_NONE);
		_pass_b = std::make_shared<streamfx::obs::gs::rendertarget>(GS_RGBA, GS_ZS_NONE);
	}

	uint32_t downscaled_blur::choose_factor(float radius, float limit)
	{
		uint32_t factor = 1;
		while ((factor < 16) && ((radius / float(factor)) > limit)) {
			factor *= 2;
		}
		return factor;
	}

	void downscaled_blur::render(streamfx::obs::gs::effect& effect, kernel_shape const& k, std::shared_ptr<streamfx::obs::gs::texture> input, std::shared_ptr<streamfx::obs::gs::rendertarget> output, std::pair<double_t, double_t> step_scale, bool area, float dir_x, float dir_y, float limit)
	{
		uint32_t const width  = input->get_width();
		uint32_t const height = input->get_height();
		uint32_t const factor = choose_factor(k.radius, limit);
		gs_effect_t*   copy   = obs_get_base_effect(OBS_EFFECT_DEFAULT);

		gs_blend_state_push();
		gs_reset_blend_state();
		gs_enable_blending(false);
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		gs_set_cull_mode(GS_NEITHER);
		gs_enable_color(true, true, true, true);
		gs_enable_depth_test(false);
		gs_depth_function(GS_ALWAYS);
		gs_enable_stencil_test(false);
		gs_enable_stencil_write(false);
		gs_stencil_function(GS_STENCIL_BOTH, GS_ALWAYS);
		gs_stencil_op(GS_STENCIL_BOTH, GS_ZERO, GS_ZERO, GS_ZERO);

		auto draw_copy = [&](std::shared_ptr<streamfx::obs::gs::texture> from, std::shared_ptr<streamfx::obs::gs::rendertarget> to, uint32_t w, uint32_t h) {
			auto op = to->render(w, h);
			gs_ortho(0, 1., 0, 1., 0, 1.);
			gs_effect_set_texture(gs_effect_get_param_by_name(copy, "image"), from->get_object());
			while (gs_effect_loop(copy, "Draw")) {
				_gfx_util->draw_fullscreen_triangle();
			}
		};

		// 1. Shrink by halves: one bilinear read between four texels averages them.
		std::shared_ptr<streamfx::obs::gs::texture> source = input;
		uint32_t                                    lw     = width;
		uint32_t                                    lh     = height;
		size_t                                      level  = 0;
		for (uint32_t f = factor; f > 1; f /= 2, level++) {
			lw = std::max<uint32_t>(1, (lw + 1) / 2);
			lh = std::max<uint32_t>(1, (lh + 1) / 2);
			if (_levels.size() <= level) {
				_levels.push_back(std::make_shared<streamfx::obs::gs::rendertarget>(GS_RGBA, GS_ZS_NONE));
			}
			draw_copy(source, _levels[level], lw, lh);
			source = _levels[level]->get_texture();
		}

		// 2. Blur at that size. At full size the last pass goes straight into `output`.
		kernel_shape const scaled = scale_kernel(k, factor);

		std::vector<std::pair<float, float>> directions;
		if (area) {
			if (step_scale.first > std::numeric_limits<double_t>::epsilon()) {
				directions.emplace_back(1.f / float(lw), 0.f);
			}
			if (step_scale.second > std::numeric_limits<double_t>::epsilon()) {
				directions.emplace_back(0.f, 1.f / float(lh));
			}
		} else {
			directions.emplace_back(dir_x / float(lw), dir_y / float(lh));
		}

		std::shared_ptr<streamfx::obs::gs::rendertarget> targets[2] = {_pass_a, _pass_b};
		for (size_t idx = 0; idx < directions.size(); idx++) {
			bool last = (idx + 1 == directions.size());
			auto to   = (last && (factor == 1)) ? output : targets[idx % 2];
			{
				auto op = to->render(lw, lh);
				gs_ortho(0, 1., 0, 1., 0, 1.);
				// libobs clears all effect parameters when a technique ends: set every one for each pass.
				apply_kernel(effect, scaled);
				effect.get_parameter("pStepScale").set_float2(float(step_scale.first), float(step_scale.second));
				effect.get_parameter("pImage").set_texture(source);
				effect.get_parameter("pImageTexel").set_float2(directions[idx].first, directions[idx].second);
				while (gs_effect_loop(effect.get_object(), "Draw")) {
					_gfx_util->draw_fullscreen_triangle();
				}
			}
			source = to->get_texture();
		}

		// 3. Scale back up (or copy, if no pass ran at full size).
		if ((factor > 1) || directions.empty()) {
			draw_copy(source, output, width, height);
		}

		gs_blend_state_pop();
	}
} // namespace streamfx::gfx::blur
