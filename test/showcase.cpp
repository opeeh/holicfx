// HolicFX: renders the README demo images without the OBS window.
//
// Draws the procedural scene and logo from test/showcase.effect through each filter (Direct3D 11) and writes every
// result as raw premultiplied RGBA (1920x1080, 8 bits per channel, top row first) to <output folder>\<case>.rgba.
// docs/images/make-images.py turns them into the PNG files used in README.md.
//
// Usage: holicfx-showcase <holicfx.dll> <holicfx data> <libobs/data/> <showcase.effect> <output folder>
//        [examples/shaders/filter folder, default: <holicfx data>\examples\shadersilter]
// Exit: code 0 = every case was written and libobs logged no errors.
#include <obs.h>
#include <obs-module.h>
#include <graphics/graphics.h>
#include <util/base.h>
#include <util/platform.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

static const int W = 1920, H = 1080;
static const int FRAMES = 240; // SDF Effects needs a few frames to reach its full width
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
}

// ---------- rendering and readback on the graphics thread ----------
static std::mutex g_mtx;
static obs_source_t *g_src = nullptr;
static int g_count = 0;
static std::atomic<bool> g_done{false};
static std::vector<uint8_t> g_pixels;
static gs_texrender_t *g_tr = nullptr;
static gs_stagesurf_t *g_stage = nullptr;

static void draw_cb(void *, uint32_t, uint32_t)
{
	if (!g_tr) {
		g_tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		g_stage = gs_stagesurface_create(W, H, GS_RGBA);
	}
	std::lock_guard<std::mutex> lk(g_mtx);
	if (!g_src || g_done.load())
		return;
	gs_texrender_reset(g_tr);
	if (gs_texrender_begin(g_tr, W, H)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, (float)W, 0.0f, (float)H, -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		obs_source_video_render(g_src);
		gs_blend_state_pop();
		gs_texrender_end(g_tr);
	}
	if (++g_count >= FRAMES) {
		gs_stage_texture(g_stage, gs_texrender_get_texture(g_tr));
		uint8_t *data = nullptr;
		uint32_t linesize = 0;
		if (gs_stagesurface_map(g_stage, &data, &linesize)) {
			g_pixels.resize(size_t(W) * H * 4);
			for (int y = 0; y < H; y++)
				memcpy(&g_pixels[size_t(y) * W * 4], data + size_t(y) * linesize, size_t(W) * 4);
			gs_stagesurface_unmap(g_stage);
		}
		g_done = true;
	}
}

static bool render(obs_source_t *src, std::vector<uint8_t> &pixels)
{
	{
		std::lock_guard<std::mutex> lk(g_mtx);
		g_count = 0;
		g_done = false;
		g_pixels.clear();
		g_src = src;
	}
	for (int waited = 0; !g_done.load() && waited < 60000; waited += 10)
		os_sleep_ms(10);
	std::lock_guard<std::mutex> lk(g_mtx);
	g_src = nullptr;
	if (!g_done.load() || g_pixels.empty())
		return false;
	pixels = g_pixels;
	return true;
}

// ---------- a sound for the audio example: 80 Hz (bass) sine at 70% of full scale ----------
static std::atomic<bool> g_tone_run{false};
static const char *tone_name(void *)
{
	return "HolicFX showcase tone";
}
static void *tone_create(obs_data_t *, obs_source_t *src)
{
	return src;
}
static void tone_destroy(void *) {}
static void tone_thread(obs_source_t *src)
{
	const uint32_t rate = 48000, block = 480;
	std::vector<float> buf(block);
	uint64_t n = 0, next = os_gettime_ns();
	while (g_tone_run.load()) {
		for (uint32_t i = 0; i < block; i++, n++)
			buf[i] = 0.7f * float(std::sin(2.0 * 3.14159265358979323846 * 80.0 * double(n) / double(rate)));
		obs_source_audio a = {};
		a.data[0] = reinterpret_cast<const uint8_t *>(buf.data());
		a.frames = block;
		a.speakers = SPEAKERS_MONO;
		a.format = AUDIO_FORMAT_FLOAT_PLANAR;
		a.samples_per_sec = rate;
		a.timestamp = next;
		obs_source_output_audio(src, &a);
		next += 10000000ull;
		if (next > os_gettime_ns())
			os_sleepto_ns(next);
	}
}

// ---------- cases ----------
struct demo_case {
	const char *name;      // output file name without extension
	const char *technique; // "Scene" or "Logo"
	const char *filter_id; // nullptr = the source without a filter
	const char *settings;  // filter settings as JSON; %EX% = folder of the example filter shaders
};

// Colors are 0xAABBGGRR.
static const demo_case CASES[] = {
	{"scene", "Scene", nullptr, "{}"},
	{"scene-blur", "Scene", "streamfx-filter-blur", R"({"Filter.Blur.Type":"gaussian","Filter.Blur.SubType":"area","Filter.Blur.Size":24})"},
	{"scene-color-grade", "Scene", "streamfx-filter-color-grade",
	 R"({"Filter.ColorGrade.Gain.Red":80.0,"Filter.ColorGrade.Gain.Green":105.0,"Filter.ColorGrade.Gain.Blue":125.0,)"
	 R"("Filter.ColorGrade.Lift.Blue":6.0,"Filter.ColorGrade.Correction.Saturation":115.0,"Filter.ColorGrade.Correction.Hue":-25.0})"},
	{"scene-transform", "Scene", "streamfx-filter-transform",
	 R"({"Camera.Mode":1,"Camera.FieldOfView":70.0,"Position.Z":-150.0,"Rotation.X":-8.0,"Rotation.Y":30.0,"Scale.X":100.0,"Scale.Y":100.0})"},
	{"logo", "Logo", nullptr, "{}"},
	{"logo-sdf", "Logo", "streamfx-filter-sdf-effects",
	 R"({"Filter.SDFEffects.Glow.Outer":true,"Filter.SDFEffects.Glow.Outer.Width":28,"Filter.SDFEffects.Glow.Outer.Sharpness":0,)"
	 R"("Filter.SDFEffects.Glow.Outer.Color":4294958592,"Filter.SDFEffects.Glow.Outer.Alpha":90,)"
	 R"("Filter.SDFEffects.Outline":true,"Filter.SDFEffects.Outline.Width":8,"Filter.SDFEffects.Outline.Color":4294967295,"Filter.SDFEffects.Outline.Alpha":100,)"
	 R"("Filter.SDFEffects.Shadow.Outer":true,"Filter.SDFEffects.Shadow.Outer.Range.Maximum":24,"Filter.SDFEffects.Shadow.Outer.Offset.X":14,)"
	 R"("Filter.SDFEffects.Shadow.Outer.Offset.Y":14,"Filter.SDFEffects.Shadow.Outer.Color":4278190080,"Filter.SDFEffects.Shadow.Outer.Alpha":70})"},
	// Not in the README: a 200 px glow, to compare the distance field over a wide range between builds.
	{"logo-sdf-wide", "Logo", "streamfx-filter-sdf-effects",
	 R"({"Filter.SDFEffects.Glow.Outer":true,"Filter.SDFEffects.Glow.Outer.Width":200,"Filter.SDFEffects.Glow.Outer.Sharpness":0,)"
	 R"("Filter.SDFEffects.Glow.Outer.Color":4294958592,"Filter.SDFEffects.Glow.Outer.Alpha":100})"},
	// Example shaders from data/examples/shaders/filter.
	{"scene-glitch", "Scene", "streamfx-filter-shader", R"({"Shader.Shader.File":"%EX%/glitch.effect","Shader.Shader.Technique":"Draw","_00_Strength":80.0,"_02_Split":1.5})"},
	{"logo-neon-glow", "Logo", "streamfx-filter-shader", R"({"Shader.Shader.File":"%EX%/neon-glow.effect","Shader.Shader.Technique":"Draw","_03_Flicker":0.0})"},
	{"scene-audio-pulse", "Scene", "streamfx-filter-shader", R"({"Shader.Shader.File":"%EX%/audio-pulse.effect","Shader.Shader.Technique":"Draw","Shader.Shader.Audio":"hfx-showcase-tone"})"},
};

int main(int argc, char **argv)
{
	if (argc < 6) {
		printf("usage: holicfx-showcase <holicfx.dll> <holicfx data> <libobs/data/> <showcase.effect> <output folder>\n");
		return 2;
	}
	std::string effect = argv[4];
	std::string out_dir = argv[5];
	std::string examples = (argc > 6) ? argv[6] : (std::string(argv[2]) + "/examples/shaders/filter");
	for (char &c : examples)
		if (c == '\\')
			c = '/';

	base_set_log_handler(log_handler, nullptr);
	if (!obs_startup("en-US", nullptr, nullptr))
		return 3;
	obs_add_data_path(argv[3]);

	obs_video_info ovi = {};
	ovi.graphics_module = "libobs-d3d11";
	ovi.fps_num = 120;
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
	obs_add_main_render_callback(draw_cb, nullptr);

	obs_source_info tone_info = {};
	tone_info.id = "hfx-showcase-tone";
	tone_info.type = OBS_SOURCE_TYPE_INPUT;
	tone_info.output_flags = OBS_SOURCE_AUDIO;
	tone_info.get_name = tone_name;
	tone_info.create = tone_create;
	tone_info.destroy = tone_destroy;
	obs_register_source(&tone_info);
	obs_source_t *tone = obs_source_create("hfx-showcase-tone", "hfx-showcase-tone", nullptr, nullptr);
	g_tone_run = true;
	std::thread pusher(tone_thread, tone);

	int written = 0;
	for (const demo_case &c : CASES) {
		obs_data_t *s = obs_data_create();
		obs_data_set_string(s, "Shader.Shader.File", effect.c_str());
		obs_data_set_string(s, "Shader.Shader.Technique", c.technique);
		obs_data_set_string(s, "Shader.Shader.Size.Width", "1920 px");
		obs_data_set_string(s, "Shader.Shader.Size.Height", "1080 px");
		obs_source_t *base = obs_source_create_private("streamfx-source-shader", "hfx-showcase", s);
		obs_data_release(s);
		if (!base) {
			printf("[ERROR] cannot create the shader source\n");
			return 6;
		}
		obs_source_inc_showing(base);
		obs_source_inc_active(base);
		os_sleep_ms(150); // let libobs settle the showing state before adding a filter (see verify-filters.cpp)

		obs_source_t *flt = nullptr;
		if (c.filter_id) {
			std::string json = c.settings;
			for (size_t at; (at = json.find("%EX%")) != std::string::npos;)
				json.replace(at, 4, examples);
			obs_data_t *fs = obs_data_create_from_json(json.c_str());
			flt = obs_source_create_private(c.filter_id, c.filter_id, fs);
			obs_data_release(fs);
			if (!flt) {
				printf("[ERROR] cannot create filter %s\n", c.filter_id);
				g_errors++;
			} else {
				obs_source_filter_add(base, flt);
			}
		}

		std::vector<uint8_t> px;
		if (render(base, px)) {
			std::string path = out_dir + "\\" + c.name + ".rgba";
			if (FILE *f = fopen(path.c_str(), "wb")) {
				fwrite(px.data(), 1, px.size(), f);
				fclose(f);
				written++;
				printf("wrote %s\n", path.c_str());
			}
		} else {
			printf("[ERROR] render of %s did not finish\n", c.name);
			g_errors++;
		}

		if (flt) {
			obs_source_filter_remove(base, flt);
			obs_source_release(flt);
		}
		obs_source_dec_active(base);
		obs_source_dec_showing(base);
		obs_source_remove(base);
		obs_source_release(base);
	}

	g_tone_run = false;
	pusher.join();
	obs_source_remove(tone);
	obs_source_release(tone);

	obs_remove_main_render_callback(draw_cb, nullptr);
	os_sleep_ms(200);
	obs_enter_graphics();
	gs_texrender_destroy(g_tr);
	gs_stagesurface_destroy(g_stage);
	obs_leave_graphics();
	obs_wait_for_destroy_queue();
	obs_shutdown();
	const int total = int(sizeof(CASES) / sizeof(CASES[0]));
	printf("== Written: %d of %d, libobs log errors: %d\n", written, total, g_errors);
	return (written == total && g_errors == 0) ? 0 : 1;
}
