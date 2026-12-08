// HolicFX (2026): shared kernel shapes and the downscaled separable pass for the pixel based blurs.
// See data/effects/blur/kernel.effect for the shader side.

#pragma once
#include "common.hpp"
#include "gfx/gfx-util.hpp"
#include "obs/gs/gs-effect.hpp"
#include "obs/gs/gs-rendertarget.hpp"
#include "obs/gs/gs-texture.hpp"

#include "warning-disable.hpp"
#include <functional>
#include <memory>
#include <utility>
#include <vector>
#include "warning-enable.hpp"

namespace streamfx::gfx::blur {
	// Size range of Box, Box Linear, Gaussian and Gaussian Linear (pixels, continuous).
	static constexpr double_t kernel_min_size  = 0.0;
	static constexpr double_t kernel_max_size  = 256.0;
	static constexpr double_t kernel_size_step = 0.01;
	// Sizes below this are drawn without blurring.
	static constexpr double_t kernel_no_blur = 0.01;

	struct kernel_shape {
		float sigma;  // Gaussian sigma in texels, 0 for a box
		float radius; // tap i has full weight up to radius - 1 and none from radius on
	};

	// Box: radius `size`, 2 * size + 1 equal taps.
	kernel_shape box_kernel(double_t size);
	// Gaussian: sigma `size`, cut off at 2 * size (as in StreamFX).
	kernel_shape gaussian_kernel(double_t size);
	// Gaussian Linear: cut off at `size`, sigma chosen as in StreamFX (and kept proportional above 127).
	kernel_shape gaussian_linear_kernel(double_t size);

	// The same kernel on an image `factor` times smaller.
	kernel_shape scale_kernel(kernel_shape const& k, uint32_t factor);

	void apply_kernel(streamfx::obs::gs::effect& effect, kernel_shape const& k);

	// Empties `effect` and logs once when the loaded file is not the kernel.effect of this version (an older or
	// newer install): the blur then leaves the image unchanged instead of failing in every frame.
	void check_kernel_effect(streamfx::obs::gs::effect& effect, std::string_view file);

	// Separable blur ("Draw" technique of kernel.effect) in one pass (directional) or two (area).
	// A kernel that reaches further than `limit` texels is computed on a copy of the input shrunk by
	// a power of two (2..16) and scaled back up with bilinear filtering: a wide blur removes the
	// detail the smaller copy loses, and the cost stays almost the same for any size.
	class downscaled_blur {
		std::vector<std::shared_ptr<streamfx::obs::gs::rendertarget>> _levels;
		std::shared_ptr<streamfx::obs::gs::rendertarget>              _pass_a;
		std::shared_ptr<streamfx::obs::gs::rendertarget>              _pass_b;
		std::shared_ptr<streamfx::gfx::util>                          _gfx_util;

		public:
		downscaled_blur();

		// Power of two (1 = full size, at most 16) that brings `radius` down to `limit` texels or less.
		static uint32_t choose_factor(float radius, float limit);

		// Area: two passes along X and Y (a pass is skipped when its step scale is 0).
		// Directional: one pass along (dir_x, dir_y).
		// The result is written to `output` at the size of `input`.
		void render(streamfx::obs::gs::effect& effect, kernel_shape const& k, std::shared_ptr<streamfx::obs::gs::texture> input, std::shared_ptr<streamfx::obs::gs::rendertarget> output, std::pair<double_t, double_t> step_scale, bool area, float dir_x, float dir_y, float limit);
	};

	// Rotational and Zoom blurs ("Rotate" / "Zoom" techniques of kernel.effect): taps follow a path
	// (an arc or a ray), and moving along the path twice adds the two moves. A kernel that reaches
	// further than `path_limit` taps is split in two passes: a short box of m = 2h + 1 taps, then the
	// kernel itself sampled every m taps (at most `path_limit` per side). Together they cover every
	// tap, so the result is the kernel as a staircase of m-wide steps and the cost stays almost flat.
	// `set_common` sets the parameters other than pImage, pSigma, pRadius and pTapScale.
	void render_path(streamfx::obs::gs::effect& effect, const char* technique, kernel_shape const& k, std::shared_ptr<streamfx::obs::gs::texture> input, std::shared_ptr<streamfx::obs::gs::rendertarget> temp, std::shared_ptr<streamfx::obs::gs::rendertarget> output, std::function<void()> const& set_common);

	static constexpr float path_limit = 24.f;

	// Reach limits for choose_factor(): area blurs read 2 x (limit / 2) samples per pass.
	static constexpr float area_limit        = 24.f;
	// Gaussian kernels fade out smoothly, so they lose almost nothing on the half-size copy (at most
	// 3.6/255 on sharp test edges, vs 5/255 for a box at area_limit) and switch to it earlier.
	static constexpr float gaussian_area_limit = 12.f;
	static constexpr float directional_limit = 64.f;
} // namespace streamfx::gfx::blur
