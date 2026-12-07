// HolicFX - Blur and SDF benchmark (E1, version 2: stable GPU clocks).
//
// Starts libobs (D3D11, 1920x1080, 60 FPS). Creates R pairs of Shader sources with the same
// shape (test/shape.effect): "bare" and "filtered"; each "filtered" source has its OWN
// filter instance (StreamFX filters cache their result within a frame, so rendering a
// single instance several times would measure nothing). Every frame, in the main render
// callback (graphics thread, after video_tick):
//   1. "heater" (test/heater.effect), outside the measurement - a constant ~8 ms of GPU work,
//      tuned automatically so the card stays at full clocks even with light filters;
//   2. R bare sources in one GPU timer, R filtered sources in a second one.
// Cost of one filter instance = median((filtered - bare) / R) over SAMPLES frames.
// Clocks: NVML (nvml.dll from the NVIDIA driver, if present) sampled during the measurement;
// the "ok" column = median SM clock >= 80% of the card's max clock.
// VRAM: DXGI QueryVideoMemoryInfo (process usage) before the filters and after warm-up, / R.
// SDF convergence: after the filter is added, reads row y=540 and measures how far the glow
// extends past the circle edge (x=1260) over successive frames.
//
// Usage: holicfx-benchmark <holicfx.dll> <holicfx data> <libobs/data/> <shape.effect> <result.csv> [R=4]
// heater.effect must sit next to shape.effect. HOLICFX_HEATER_MS=0 disables the heater.

#include <obs.h>
#include <obs-module.h>
#include <graphics/graphics.h>
#include <util/base.h>
#include <util/platform.h>

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

static const uint32_t W = 1920, H = 1080;
static int g_errors = 0;

static void log_handler(int lvl, const char *fmt, va_list args, void *)
{
	if (lvl > LOG_WARNING)
		return;
	char buf[4096];
	vsnprintf(buf, sizeof(buf), fmt, args);
	if (lvl <= LOG_ERROR)
		g_errors++;
	printf("[%s] %s\n", lvl <= LOG_ERROR ? "ERROR" : "WARNING", buf);
	fflush(stdout);
}

// --- NVML (opcjonalnie, tylko NVIDIA) ---
typedef int (*nvml_init_t)();
typedef int (*nvml_handle_t)(unsigned, void **);
typedef int (*nvml_clock_t)(void *, int, unsigned *);
typedef int (*nvml_pstate_t)(void *, int *);
struct nvml_util_t {
	unsigned gpu, memory;
};
typedef int (*nvml_utilf_t)(void *, nvml_util_t *);
typedef int (*nvml_name_t)(void *, char *, unsigned);

static struct {
	void *dev = nullptr;
	nvml_clock_t clock = nullptr, max_clock = nullptr;
	nvml_pstate_t pstate = nullptr;
	nvml_utilf_t util = nullptr;
	char name[96] = "";
	unsigned max_sm = 0;
} g_nv;

static void init_nvml()
{
	HMODULE h = LoadLibraryA("nvml.dll");
	if (!h)
		return;
	auto init = (nvml_init_t)GetProcAddress(h, "nvmlInit_v2");
	auto handle = (nvml_handle_t)GetProcAddress(h, "nvmlDeviceGetHandleByIndex_v2");
	g_nv.clock = (nvml_clock_t)GetProcAddress(h, "nvmlDeviceGetClockInfo");
	g_nv.max_clock = (nvml_clock_t)GetProcAddress(h, "nvmlDeviceGetMaxClockInfo");
	g_nv.pstate = (nvml_pstate_t)GetProcAddress(h, "nvmlDeviceGetPerformanceState");
	g_nv.util = (nvml_utilf_t)GetProcAddress(h, "nvmlDeviceGetUtilizationRates");
	auto name = (nvml_name_t)GetProcAddress(h, "nvmlDeviceGetName");
	if (!init || !handle || !g_nv.clock || init() != 0 || handle(0, &g_nv.dev) != 0) {
		g_nv.dev = nullptr;
		return;
	}
	if (name)
		name(g_nv.dev, g_nv.name, sizeof(g_nv.name));
	if (g_nv.max_clock)
		g_nv.max_clock(g_nv.dev, 1 /*SM*/, &g_nv.max_sm);
}

static unsigned nv_sm_clock()
{
	unsigned v = 0;
	return (g_nv.dev && g_nv.clock(g_nv.dev, 1 /*SM*/, &v) == 0) ? v : 0;
}
static int nv_pstate()
{
	int p = -1;
	return (g_nv.dev && g_nv.pstate && g_nv.pstate(g_nv.dev, &p) == 0) ? p : -1;
}
static int nv_util()
{
	nvml_util_t u{};
	return (g_nv.dev && g_nv.util && g_nv.util(g_nv.dev, &u) == 0) ? int(u.gpu) : -1;
}

// --- state shared with the graphics thread ---
struct pending_t {
	gs_timer_range_t *range;
	gs_timer_t *heat;
	gs_timer_t *bare;
	gs_timer_t *filt;
	int cfg;
};

static int R = 4;
static std::mutex g_mtx;
static std::vector<obs_source_t *> g_bare, g_filt;
static std::atomic<bool> g_ready{false};
static std::atomic<int> g_cfg{-1};          // -1 = do not measure
static std::atomic<bool> g_converge{false}; // SDF convergence mode
static std::atomic<int> g_frame_in_cfg{0};
static std::vector<double> g_diff_ms;    // (filtered - bare) / R per frame
static std::vector<double> g_bare_ms;    // bare / R per frame
static std::vector<int> g_glow_extent;   // glow extent per frame (convergence mode)
static std::deque<pending_t> g_pending;
static gs_texrender_t *g_tr_bare = nullptr, *g_tr_filt = nullptr, *g_tr_heat = nullptr;
static gs_stagesurf_t *g_stage = nullptr;

// heater
static std::string g_heat_path;
static gs_effect_t *g_heat_fx = nullptr;
static double g_heat_target_ms = 8.0;
static std::atomic<int> g_heat_n{4};
static std::atomic<double> g_heat_ms{0.0};

static void render_into(gs_texrender_t *tr, obs_source_t *src)
{
	gs_texrender_reset(tr);
	if (gs_texrender_begin(tr, W, H)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, (float)W, 0.0f, (float)H, -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		obs_source_video_render(src);
		gs_blend_state_pop();
		gs_texrender_end(tr);
	}
}

static void heat_once()
{
	if (!g_heat_fx)
		return;
	gs_texrender_reset(g_tr_heat);
	if (gs_texrender_begin(g_tr_heat, W, H)) {
		gs_ortho(0.0f, (float)W, 0.0f, (float)H, -100.0f, 100.0f);
		gs_blend_state_push();
		gs_reset_blend_state();
		while (gs_effect_loop(g_heat_fx, "Draw"))
			gs_draw_sprite(nullptr, 0, W, H);
		gs_blend_state_pop();
		gs_texrender_end(g_tr_heat);
	}
}

static void collect_ready()
{
	while (!g_pending.empty()) {
		pending_t &p = g_pending.front();
		bool disjoint = false;
		uint64_t freq = 0, th = 0, tb = 0, tf = 0;
		if (!gs_timer_range_get_data(p.range, &disjoint, &freq))
			break;
		bool okh = gs_timer_get_data(p.heat, &th);
		bool ok = gs_timer_get_data(p.bare, &tb) && gs_timer_get_data(p.filt, &tf);
		if (!disjoint && freq > 0) {
			if (okh && g_heat_fx && g_heat_target_ms > 0) {
				// Tune the number of heater draws to hit the target in ms.
				double ms = double(th) * 1000.0 / double(freq);
				g_heat_ms = ms;
				int n = g_heat_n.load();
				if (ms > 0.01) {
					double want = double(n) * g_heat_target_ms / ms;
					int nn = int(double(n) * 0.7 + want * 0.3 + 0.5);
					g_heat_n = std::clamp(nn, 1, 2000);
				}
			}
			if (ok && p.cfg >= 0 && p.cfg == g_cfg.load()) {
				std::lock_guard<std::mutex> lk(g_mtx);
				double b = double(tb) * 1000.0 / double(freq) / R;
				double f = double(tf) * 1000.0 / double(freq) / R;
				g_bare_ms.push_back(b);
				g_diff_ms.push_back(f - b);
			}
		}
		gs_timer_destroy(p.heat);
		gs_timer_destroy(p.bare);
		gs_timer_destroy(p.filt);
		gs_timer_range_destroy(p.range);
		g_pending.pop_front();
	}
}

static void draw_cb(void *, uint32_t, uint32_t)
{
	if (!g_tr_bare) {
		g_tr_bare = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		g_tr_filt = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		g_tr_heat = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		g_stage = gs_stagesurface_create(W, H, GS_RGBA);
		if (g_heat_target_ms > 0) {
			char *err = nullptr;
			g_heat_fx = gs_effect_create_from_file(g_heat_path.c_str(), &err);
			if (!g_heat_fx)
				printf("[WARNING] heater not loaded (%s): %s\n", g_heat_path.c_str(), err ? err : "?");
			bfree(err);
		}
	}
	collect_ready();
	if (!g_ready.load())
		return;

	int cfg = g_cfg.load();
	pending_t p{gs_timer_range_create(), gs_timer_create(), gs_timer_create(), gs_timer_create(), cfg};
	gs_timer_range_begin(p.range);

	gs_timer_begin(p.heat);
	int n = g_heat_fx ? g_heat_n.load() : 0;
	for (int i = 0; i < n; i++)
		heat_once();
	gs_timer_end(p.heat);

	gs_timer_begin(p.bare);
	if (cfg >= 0)
		for (obs_source_t *s : g_bare)
			render_into(g_tr_bare, s);
	gs_timer_end(p.bare);
	gs_timer_begin(p.filt);
	if (cfg >= 0)
		for (obs_source_t *s : g_filt)
			render_into(g_tr_filt, s);
	gs_timer_end(p.filt);
	gs_timer_range_end(p.range);
	g_pending.push_back(p);

	if (cfg >= 0 && g_converge.load()) {
		gs_stage_texture(g_stage, gs_texrender_get_texture(g_tr_filt));
		uint8_t *data = nullptr;
		uint32_t linesize = 0;
		int extent = -1;
		if (gs_stagesurface_map(g_stage, &data, &linesize)) {
			const uint8_t *row = data + size_t(540) * linesize;
			extent = 0;
			for (uint32_t x = 1261; x < W; x++) {
				if (row[x * 4 + 3] > 5) // alpha > ~2%
					extent = int(x - 1260);
				else
					break;
			}
			gs_stagesurface_unmap(g_stage);
		}
		std::lock_guard<std::mutex> lk(g_mtx);
		g_glow_extent.push_back(extent);
	}
	if (cfg >= 0)
		g_frame_in_cfg++;
}

// --- VRAM via DXGI ---
static IDXGIAdapter3 *g_adapter3 = nullptr;
static char g_adapter_name[128] = "";

static void init_dxgi()
{
	obs_enter_graphics();
	auto *dev = reinterpret_cast<ID3D11Device *>(gs_get_device_obj());
	obs_leave_graphics();
	if (!dev)
		return;
	IDXGIDevice *dxgi_dev = nullptr;
	if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgi_dev))) {
		IDXGIAdapter *ad = nullptr;
		if (SUCCEEDED(dxgi_dev->GetAdapter(&ad))) {
			DXGI_ADAPTER_DESC d{};
			if (SUCCEEDED(ad->GetDesc(&d)))
				WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, g_adapter_name, sizeof(g_adapter_name), nullptr,
						    nullptr);
			ad->QueryInterface(__uuidof(IDXGIAdapter3), (void **)&g_adapter3);
			ad->Release();
		}
		dxgi_dev->Release();
	}
}

static double vram_mb()
{
	if (!g_adapter3)
		return -1;
	DXGI_QUERY_VIDEO_MEMORY_INFO info{};
	if (FAILED(g_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
		return -1;
	return double(info.CurrentUsage) / (1024.0 * 1024.0);
}

// --- configurations ---
struct cfg_t {
	std::string name;
	std::string filter_id;
	std::string json; // filter settings
	bool converge = false;
};

static double median(std::vector<double> v)
{
	if (v.empty())
		return -1;
	std::sort(v.begin(), v.end());
	return v[v.size() / 2];
}

static double pct(std::vector<double> v, double p)
{
	if (v.empty())
		return -1;
	std::sort(v.begin(), v.end());
	size_t i = std::min(v.size() - 1, size_t(p * double(v.size() - 1) + 0.5));
	return v[i];
}

static bool wait_frames(int n, int timeout_ms)
{
	int start = g_frame_in_cfg.load();
	int waited = 0;
	while (g_frame_in_cfg.load() - start < n) {
		os_sleep_ms(5);
		waited += 5;
		if (waited > timeout_ms)
			return false;
	}
	return true;
}

int main(int argc, char **argv)
{
	if (argc < 6) {
		printf("usage: holicfx-benchmark <holicfx.dll> <holicfx data> <libobs/data/> <shape.effect> <result.csv> [R=4]\n");
		return 2;
	}
	if (argc >= 7)
		R = std::clamp(atoi(argv[6]), 1, 32);
	if (const char *e = getenv("HOLICFX_HEATER_MS"))
		g_heat_target_ms = atof(e);
	{
		std::string shape = argv[4];
		size_t cut = shape.find_last_of("/\\");
		g_heat_path = (cut == std::string::npos ? std::string() : shape.substr(0, cut + 1)) + "heater.effect";
	}
	init_nvml();

	// Foreign GPU load, measured before we start anything ourselves.
	int bg_util = -1;
	if (g_nv.dev) {
		std::vector<double> u;
		for (int i = 0; i < 15; i++) {
			u.push_back(nv_util());
			os_sleep_ms(100);
		}
		bg_util = int(median(u));
	}

	base_set_log_handler(log_handler, nullptr);
	if (!obs_startup("en-US", nullptr, nullptr))
		return 3;
	obs_add_data_path(argv[3]);

	obs_video_info ovi = {};
	ovi.graphics_module = "libobs-d3d11";
	ovi.fps_num = 60;
	ovi.fps_den = 1;
	ovi.base_width = ovi.output_width = W;
	ovi.base_height = ovi.output_height = H;
	ovi.output_format = VIDEO_FORMAT_NV12;
	ovi.colorspace = VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	ovi.scale_type = OBS_SCALE_BICUBIC;
	ovi.gpu_conversion = true;
	if (obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS)
		return 4;
	obs_audio_info oai = {};
	oai.samples_per_sec = 48000;
	oai.speakers = SPEAKERS_STEREO;
	if (!obs_reset_audio(&oai))
		return 4;

	obs_module_t *mod = nullptr;
	if (obs_open_module(&mod, argv[1], argv[2]) != MODULE_SUCCESS || !obs_init_module(mod))
		return 5;
	init_dxgi();

	// Sources with the shape.
	auto make_shape = [&](const std::string &name) {
		obs_data_t *s = obs_data_create();
		obs_data_set_string(s, "Shader.Shader.File", argv[4]);
		obs_data_set_string(s, "Shader.Shader.Technique", "Draw");
		obs_data_set_string(s, "Shader.Shader.Size.Width", "1920 px");
		obs_data_set_string(s, "Shader.Shader.Size.Height", "1080 px");
		obs_source_t *src = obs_source_create("streamfx-source-shader", name.c_str(), s, nullptr);
		obs_data_release(s);
		obs_source_inc_showing(src);
		obs_source_inc_active(src);
		return src;
	};
	for (int i = 0; i < R; i++) {
		g_bare.push_back(make_shape("bare-" + std::to_string(i)));
		g_filt.push_back(make_shape("filtered-" + std::to_string(i)));
	}
	obs_add_main_render_callback(draw_cb, nullptr);
	g_ready = true;
	os_sleep_ms(3000); // the heater tunes the load, the card ramps up to full clocks

	printf("Card: %s | NVML: %s, max SM clock %u MHz | foreign load before start: %d%%\n", g_adapter_name,
	       g_nv.dev ? g_nv.name : "none", g_nv.max_sm, bg_util);
	printf("Filter instances per measurement (R): %d | heater: target %.1f ms, %d draws, now %.2f ms\n", R,
	       g_heat_target_ms, g_heat_n.load(), g_heat_ms.load());
	printf("Shape size: %ux%u\n", obs_source_get_width(g_bare[0]), obs_source_get_height(g_bare[0]));

	std::vector<cfg_t> cfgs;
	// Blur: types x sizes (area). Up to 0.9.0 the size was clamped (box 128 px, gaussian 64 px) and
	// truncated to whole pixels; since HolicFX 0.9.1 it is continuous from 0 to 256 px.
	for (const char *t : {"box", "box_linear", "gaussian", "gaussian_linear"})
		for (const char *sz : {"4", "12.5", "16", "32", "64", "128", "256"})
			cfgs.push_back({std::string("blur ") + t + " " + sz + "px", "streamfx-filter-blur",
					std::string("{\"Filter.Blur.Type\":\"") + t +
						"\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":" + sz + "}"});
	for (const char *t : {"box", "gaussian"})
		for (const char *sz : {"16", "64"})
			cfgs.push_back({std::string("blur ") + t + " directional " + sz + "px", "streamfx-filter-blur",
					std::string("{\"Filter.Blur.Type\":\"") + t +
						"\",\"Filter.Blur.SubType\":\"directional\",\"Filter.Blur.Angle\":30,"
						"\"Filter.Blur.Size\":" + sz + "}"});
	// Rotational and Zoom: up to 0.9.0 one pass with every tap; since 0.9.1 two shorter passes above 24 taps.
	for (const char *t : {"box", "gaussian"})
		for (const char *sub : {"rotational", "zoom"})
			for (const char *sz : {"16", "64", "256"})
				cfgs.push_back({std::string("blur ") + t + " " + sub + " " + sz + "px", "streamfx-filter-blur",
						std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"" + sub +
							"\",\"Filter.Blur.Angle\":10,\"Filter.Blur.Size\":" + sz + "}"});
	for (int lv : {1, 4, 8, 16})
		cfgs.push_back({"blur dual_filtering " + std::to_string(lv) + " lvl", "streamfx-filter-blur",
				"{\"Filter.Blur.Type\":\"dual_filtering\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":" +
					std::to_string(lv) + "}"});
	// SDF: outer glow, outline, outer shadow, all at once. Up to 0.9.0 the UI maximum was 16 px.
	for (int w : {4, 16, 64, 256}) {
		std::string ws = std::to_string(w);
		cfgs.push_back({"sdf outer glow " + ws + "px", "streamfx-filter-sdf-effects",
				"{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":" + ws +
					",\"Filter.SDFEffects.Glow.Outer.Sharpness\":0}"});
		cfgs.push_back({"sdf outline " + ws + "px", "streamfx-filter-sdf-effects",
				"{\"Filter.SDFEffects.Outline\":true,\"Filter.SDFEffects.Outline.Width\":" + ws +
					",\"Filter.SDFEffects.Outline.Color\":4294967295}"});
		cfgs.push_back({"sdf outer shadow " + ws + "px", "streamfx-filter-sdf-effects",
				"{\"Filter.SDFEffects.Shadow.Outer\":true,\"Filter.SDFEffects.Shadow.Outer.Range.Maximum\":" + ws +
					",\"Filter.SDFEffects.Shadow.Outer.Color\":4278190080}"});
	}
	// 3D Transform: since 0.9.1 the output target and the mip-mapped texture come from a shared pool
	cfgs.push_back({"transform perspective rot 30", "streamfx-filter-transform", "{\"Camera.Mode\":1,\"Rotation.Y\":30.0}"});
	cfgs.push_back({"transform mipmapping scale 50%", "streamfx-filter-transform",
			"{\"Camera.Mode\":0,\"Scale.X\":50.0,\"Scale.Y\":50.0,\"Mipmapping\":true}"});
	cfgs.push_back({"sdf glow+outline+shadow 16px", "streamfx-filter-sdf-effects",
			"{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,"
			"\"Filter.SDFEffects.Glow.Outer.Sharpness\":0,\"Filter.SDFEffects.Outline\":true,"
			"\"Filter.SDFEffects.Outline.Width\":16,\"Filter.SDFEffects.Outline.Color\":4294967295,"
			"\"Filter.SDFEffects.Shadow.Outer\":true,\"Filter.SDFEffects.Shadow.Outer.Range.Maximum\":16,"
			"\"Filter.SDFEffects.Shadow.Outer.Color\":4278190080}"});
	// SDF field convergence for a 16 px glow.
	cfgs.push_back({"CONVERGENCE sdf outer glow 16px", "streamfx-filter-sdf-effects",
			"{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,"
			"\"Filter.SDFEffects.Glow.Outer.Sharpness\":0}",
			true});

	// HOLICFX_ONLY=<text>: measure only the configurations whose name contains the text.
	if (const char *only = getenv("HOLICFX_ONLY"); only && *only)
		cfgs.erase(std::remove_if(cfgs.begin(), cfgs.end(), [&](const cfg_t &c) { return c.name.find(only) == std::string::npos; }), cfgs.end());

	FILE *csv = fopen(argv[5], "w");
	if (!csv)
		return 6;
	fprintf(csv, "# card=%s;nvml=%s;max_sm_clock_mhz=%u;foreign_load_pct=%d;instances_R=%d;heater_target_ms=%.1f\n",
		g_adapter_name, g_nv.dev ? g_nv.name : "none", g_nv.max_sm, bg_util, R, g_heat_target_ms);
	fprintf(csv, "configuration;median_ms;p95_ms;bare_median_ms;samples;vram_per_instance_mb;clock_median_mhz;"
		     "clock_min_mhz;pstate_worst;heater_draws;heater_ms;ok\n");
	printf("\n%-30s %9s %8s %8s %7s %6s %7s %4s %3s\n", "configuration", "cost ms", "p95 ms", "VRAM MB", "MHz", "minMHz",
	       "samples", "P", "ok");

	const int WARMUP = 30, SAMPLES = 300;
	int bad = 0;
	for (size_t i = 0; i < cfgs.size(); i++) {
		cfg_t &c = cfgs[i];
		g_cfg = -1;
		os_sleep_ms(300); // let the previous filter release its resources
		double vram_before = vram_mb();

		std::vector<obs_source_t *> flts;
		for (int k = 0; k < R; k++) {
			obs_data_t *s = obs_data_create_from_json(c.json.c_str());
			obs_source_t *flt = obs_source_create_private(c.filter_id.c_str(), c.name.c_str(), s);
			obs_data_release(s);
			if (flt)
				flts.push_back(flt);
		}
		if (int(flts.size()) != R) {
			printf("[ERROR] failed to create %s\n", c.name.c_str());
			g_errors++;
			for (obs_source_t *f : flts)
				obs_source_release(f);
			continue;
		}
		{
			std::lock_guard<std::mutex> lk(g_mtx);
			g_diff_ms.clear();
			g_bare_ms.clear();
			g_glow_extent.clear();
		}
		g_converge = c.converge;
		for (int k = 0; k < R; k++)
			obs_source_filter_add(g_filt[k], flts[k]);
		g_cfg = int(i);

		if (c.converge) {
			wait_frames(40, 10000);
			std::lock_guard<std::mutex> lk(g_mtx);
			printf("\nSDF field convergence (16 px glow), glow extent past the circle edge over successive frames:\n  ");
			fprintf(csv, "\nsdf_glow16_convergence;frame;extent_px\n");
			for (size_t f = 0; f < g_glow_extent.size(); f++) {
				printf("%d ", g_glow_extent[f]);
				fprintf(csv, "sdf_glow16_convergence;%zu;%d\n", f + 1, g_glow_extent[f]);
			}
			printf("\n");
		} else {
			wait_frames(WARMUP, 10000);
			double vram_after = vram_mb();
			{
				std::lock_guard<std::mutex> lk(g_mtx);
				g_diff_ms.clear();
				g_bare_ms.clear();
			}
			std::vector<double> clocks;
			int worst_p = -1;
			int waited = 0;
			for (;;) {
				size_t n;
				{
					std::lock_guard<std::mutex> lk(g_mtx);
					n = g_diff_ms.size();
				}
				if (n >= SAMPLES || waited > 60000)
					break;
				if (g_nv.dev && waited % 100 == 0) {
					clocks.push_back(nv_sm_clock());
					worst_p = std::max(worst_p, nv_pstate());
				}
				os_sleep_ms(20);
				waited += 20;
			}
			std::vector<double> diff, b;
			{
				std::lock_guard<std::mutex> lk(g_mtx);
				diff = g_diff_ms;
				b = g_bare_ms;
			}
			double med = median(diff), p95 = pct(diff, 0.95);
			double clk = clocks.empty() ? -1 : median(clocks);
			double clk_min = clocks.empty() ? -1 : *std::min_element(clocks.begin(), clocks.end());
			bool ok = !g_nv.dev || (g_nv.max_sm > 0 && clk >= 0.8 * g_nv.max_sm);
			if (!ok)
				bad++;
			double vram = (vram_after - vram_before) / R;
			printf("%-30s %9.3f %8.3f %8.1f %7.0f %6.0f %7zu %4d %3s\n", c.name.c_str(), med, p95, vram, clk, clk_min,
			       diff.size(), worst_p, ok ? "yes" : "NO");
			fprintf(csv, "%s;%.4f;%.4f;%.4f;%zu;%.1f;%.0f;%.0f;%d;%d;%.2f;%s\n", c.name.c_str(), med, p95, median(b),
				diff.size(), vram, clk, clk_min, worst_p, g_heat_n.load(), g_heat_ms.load(), ok ? "yes" : "NO");
		}
		fflush(csv);

		g_cfg = -1;
		g_converge = false;
		os_sleep_ms(100);
		for (int k = 0; k < R; k++) {
			obs_source_filter_remove(g_filt[k], flts[k]);
			obs_source_release(flts[k]);
		}
	}
	fclose(csv);

	g_ready = false;
	g_cfg = -1;
	obs_remove_main_render_callback(draw_cb, nullptr);
	os_sleep_ms(200);
	obs_enter_graphics();
	while (!g_pending.empty()) {
		gs_timer_destroy(g_pending.front().heat);
		gs_timer_destroy(g_pending.front().bare);
		gs_timer_destroy(g_pending.front().filt);
		gs_timer_range_destroy(g_pending.front().range);
		g_pending.pop_front();
	}
	gs_texrender_destroy(g_tr_bare);
	gs_texrender_destroy(g_tr_filt);
	gs_texrender_destroy(g_tr_heat);
	gs_stagesurface_destroy(g_stage);
	if (g_heat_fx)
		gs_effect_destroy(g_heat_fx);
	obs_leave_graphics();
	if (g_adapter3)
		g_adapter3->Release();

	for (auto *list : {&g_bare, &g_filt})
		for (obs_source_t *s : *list) {
			obs_source_dec_active(s);
			obs_source_dec_showing(s);
			obs_source_remove(s);
			obs_source_release(s);
		}
	obs_wait_for_destroy_queue();
	obs_shutdown();
	printf("\nMeasurements with the card below 80%% of max clock: %d\n", bad);
	printf("Done. Log errors: %d\n", g_errors);
	return g_errors == 0 ? 0 : 1;
}
