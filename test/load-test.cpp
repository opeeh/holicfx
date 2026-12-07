// HolicFX: load test without the OBS window.
// Starts libobs (D3D11), loads holicfx.dll, creates every filter on a shader
// source, attaches it to a scene and renders for a few seconds. Result: exit code 0 = OK.
#include <obs.h>
#include <obs-module.h>
#include <util/base.h>
#include <util/platform.h>
#include <cstdio>
#include <cstdarg>
#include <string>
#include <vector>
#include <windows.h>

static int g_errors = 0;

static void log_handler(int lvl, const char *fmt, va_list args, void *)
{
	char buf[4096];
	vsnprintf(buf, sizeof(buf), fmt, args);
	if (lvl <= LOG_ERROR)
		g_errors++;
	printf("[%s] %s\n", lvl <= LOG_ERROR ? "ERROR" : lvl == LOG_WARNING ? "WARNING" : "info", buf);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	if (argc < 4) {
		printf("usage: holicfx-test <holicfx.dll> <holicfx data dir> <libobs/data/>\n");
		return 2;
	}
	base_set_log_handler(log_handler, nullptr);
	if (!obs_startup("en-US", nullptr, nullptr)) {
		printf("obs_startup failed\n");
		return 3;
	}
	obs_add_data_path(argv[3]);

	obs_video_info ovi = {};
	ovi.graphics_module = "libobs-d3d11";
	ovi.fps_num = 30;
	ovi.fps_den = 1;
	ovi.base_width = ovi.output_width = 1280;
	ovi.base_height = ovi.output_height = 720;
	ovi.output_format = VIDEO_FORMAT_NV12;
	ovi.colorspace = VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	ovi.scale_type = OBS_SCALE_BICUBIC;
	ovi.adapter = 0;
	ovi.gpu_conversion = true;
	int rv = obs_reset_video(&ovi);
	if (rv != OBS_VIDEO_SUCCESS) {
		printf("obs_reset_video: %d\n", rv);
		return 4;
	}

	obs_audio_info oai = {};
	oai.samples_per_sec = 48000;
	oai.speakers = SPEAKERS_STEREO;
	if (!obs_reset_audio(&oai)) {
		printf("obs_reset_audio: failed\n");
		return 4;
	}

	obs_module_t *mod = nullptr;
	int om = obs_open_module(&mod, argv[1], argv[2]);
	if (om != MODULE_SUCCESS) {
		printf("obs_open_module: %d\n", om);
		return 5;
	}
	if (!obs_init_module(mod)) {
		printf("obs_init_module: failed\n");
		return 6;
	}

	std::vector<std::string> filters, inputs, transitions;
	const char *id;
	for (size_t i = 0; obs_enum_filter_types(i, &id); i++)
		filters.push_back(id);
	for (size_t i = 0; obs_enum_input_types(i, &id); i++)
		inputs.push_back(id);
	for (size_t i = 0; obs_enum_transition_types(i, &id); i++)
		transitions.push_back(id);
	printf("\n== Registered: %zu filters, %zu sources, %zu transitions\n", filters.size(), inputs.size(), transitions.size());
	for (auto &f : filters) printf("  filter:     %s (%s)\n", f.c_str(), obs_source_get_display_name(f.c_str()));
	for (auto &f : inputs) printf("  source:     %s (%s)\n", f.c_str(), obs_source_get_display_name(f.c_str()));
	for (auto &f : transitions) printf("  transition: %s (%s)\n", f.c_str(), obs_source_get_display_name(f.c_str()));

	// Base source: the HolicFX shader source (the only image source available without other plugins).
	obs_scene_t *scene = obs_scene_create("test");
	obs_source_t *base = nullptr;
	for (auto &in : inputs)
		if (in == "streamfx-source-shader") {
			base = obs_source_create(in.c_str(), "base", nullptr, nullptr);
			break;
		}
	if (!base && !inputs.empty())
		base = obs_source_create(inputs[0].c_str(), "base", nullptr, nullptr);
	if (!base) {
		printf("no base source available\n");
		return 7;
	}
	obs_scene_add(scene, base);

	int created = 0;
	const char *only = getenv("HOLICFX_TEST_FILTER");
	for (auto &f : filters) {
		if (only && f != only)
			continue;
		obs_source_t *flt = obs_source_create(f.c_str(), f.c_str(), nullptr, nullptr);
		if (!flt) {
			printf("[ERROR] cannot create filter %s\n", f.c_str());
			g_errors++;
			continue;
		}
		obs_source_filter_add(base, flt);
		obs_source_release(flt);
		created++;
	}
	printf("\n== Created and attached %d/%zu filters, rendering for 4 s...\n", created, filters.size());
	obs_set_output_source(0, obs_scene_get_source(scene));
	os_sleep_ms(4000);

	uint32_t w = obs_source_get_width(base), h = obs_source_get_height(base);
	printf("== Base source: %ux%u, frames rendered: %u, lagged: %u\n", w, h,
	       obs_get_total_frames(), obs_get_lagged_frames());

	obs_set_output_source(0, nullptr);
	obs_source_remove(base);
	obs_source_remove(obs_scene_get_source(scene)); // OBS 32+: the scene lives in the Main canvas
	obs_source_release(base);
	obs_scene_release(scene);
	obs_wait_for_destroy_queue(); // like the OBS frontend before closing
	printf("== After releasing the scene (before obs_shutdown)\n");
	obs_shutdown();
	printf("== Done. Log errors: %d\n", g_errors);
	return g_errors == 0 ? 0 : 1;
}
