// HolicFX (2026): shared kernel shapes and the downscaled separable pass for the pixel based blurs.

#include "gfx-blur-kernel.hpp"
#include "obs/gs/gs-helper.hpp"

#include "warning-disable.hpp"
#include <algorithm>
#include <array>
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
		if (k.sigma > 0.f) {
			// Shrinking (averages of f x f texels) and scaling back up (bilinear, a tent f texels wide) blur
			// by themselves, with a variance of about f^2 / 4 - 1/12 texels^2. A Gaussian kernel gives that
			// part up, so the result does not jump where the smaller copy takes over.
			float extra = f * f / 4.f - 1.f / 12.f;
			float var   = std::max(k.sigma * k.sigma - extra, 0.25f * k.sigma * k.sigma);
			return {std::sqrt(var) / f, (k.radius - 1.f) / f + 1.f};
		}
		return {k.sigma / f, (k.radius - 1.f) / f + 1.f};
	}

	void apply_kernel(streamfx::obs::gs::effect& effect, kernel_shape const& k)
	{
		effect.get_parameter("pSigma").set_float(k.sigma);
		effect.get_parameter("pRadius").set_float(k.radius);
	}

	void check_kernel_effect(streamfx::obs::gs::effect& effect, std::string_view file)
	{
		if (!effect) {
			return;
		}
		std::string lacks = effect.missing({"Draw", "Rotate", "Zoom"}, {"pImage", "pImageTexel", "pStepScale", "pKernel", "pSigma", "pRadius", "pTapScale", "pCells"});
		if (!lacks.empty()) {
			DLOG_ERROR("'%.*s' does not match this version of HolicFX (missing %s); blur is off. Reinstall HolicFX.", int(file.size()), file.data(), lacks.c_str());
			effect.reset();
		}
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

	void render_path(streamfx::obs::gs::effect& effect, const char* technique, kernel_shape const& k, std::shared_ptr<streamfx::obs::gs::texture> input, std::shared_ptr<streamfx::obs::gs::rendertarget> temp, std::shared_ptr<streamfx::obs::gs::rendertarget> output, std::function<void()> const& set_common)
	{
		uint32_t const width  = input->get_width();
		uint32_t const height = input->get_height();
		auto           gfx    = ::streamfx::gfx::util::get();

		// pKernel of common.effect: 32 x float4. Only the second pass of a two-pass blur fills it.
		std::array<float, 128> cells{};
		float                  cell_count = 0.f;

		auto pass = [&](std::shared_ptr<streamfx::obs::gs::texture> from, std::shared_ptr<streamfx::obs::gs::rendertarget> to, kernel_shape const& shape, float tap_scale, float count) {
			auto op = to->render(width, height);
			gs_ortho(0, 1., 0, 1., 0, 1.);
			// libobs clears all effect parameters when a technique ends: set every one for each pass.
			set_common();
			apply_kernel(effect, shape);
			effect.get_parameter("pTapScale").set_float(tap_scale);
			effect.get_parameter("pCells").set_float(count);
			effect.get_parameter("pKernel").set_value(cells.data(), cells.size());
			effect.get_parameter("pImage").set_texture(from);
			while (gs_effect_loop(effect.get_object(), technique)) {
				gfx->draw_fullscreen_triangle();
			}
		};

		if ((k.radius - 1.f) <= path_limit) {
			pass(input, output, k, 1.f, 0.f);
			return;
		}

		// The narrowest step that keeps the second pass within `path_limit` taps per side: right above
		// the limit the steps are 3 taps wide, at the largest sizes about 23.
		float const half = std::max(1.f, std::ceil(((k.radius - 1.f) / path_limit - 1.f) * 0.5f));
		float const step = half * 2.f + 1.f;
		// Weight of cell n: the summed weight of the taps n * step - half ... n * step + half, the same
		// weights as weight_at() in kernel.effect.
		auto weight = [&](float i) {
			i       = std::abs(i);
			float w = std::clamp(k.radius - i, 0.f, 1.f);
			return (k.sigma > 0.f) ? w * std::exp(-(i * i) / (2.f * k.sigma * k.sigma)) : w;
		};
		for (size_t n = 0; n < cells.size(); n++) {
			float sum = 0.f;
			for (float j = -half; j <= half; j += 1.f) {
				sum += (n == 0 && j == 0.f) ? 1.f : weight(float(n) * step + j);
			}
			if (sum <= 0.f) {
				break;
			}
			cells[n]   = sum;
			cell_count = float(n + 1);
		}

		pass(input, temp, box_kernel(half), 1.f, 0.f);
		pass(temp->get_texture(), output, k, step, cell_count);
	}
} // namespace streamfx::gfx::blur
