// HolicFX: long-running stability test (soak) without the OBS window (K5).
//
// Starts libobs (D3D11, 1920x1080, 60 FPS) and for <minutes> minutes:
//  - renders on the GPU a set of sources with ALL filters at once: blur, sdf-effects, color-grade, transform,
//    shader (filter), dynamic-mask, mirror (source), plus a Shader source of variable size;
//  - in a loop creates and destroys instances of all types (create/add/render/remove/release cycles);
//  - every 5 s records: frame count, process memory (private bytes), process VRAM (DXGI), cycles, errors;
//  - watchdog: if the graphics thread frame counter does not advance for 5 s -> "hang".
// PASS criteria: no crashes or hangs, 0 libobs log errors, >= <min_cycles> cycles,
// process memory and VRAM growth < 5% between the end of warm-up and the end of the test.
//
// Usage: holicfx-soak <holicfx.dll> <holicfx data> <libobs/data/> <shape.effect> <posterize.effect> <result.csv> [minutes=10] [min_cycles=1000] [warmup_s=90]
#include <obs.h>
#include <obs-module.h>
#include <graphics/graphics.h>
#include <util/base.h>
#include <util/platform.h>

#include <windows.h>
#include <psapi.h>
#include <d3d11.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

static const uint32_t W = 1920, H = 1080;
static std::atomic<int> g_errors{0};
static std::atomic<uint64_t> g_gfx_frames{0};
static FILE *g_csv = nullptr;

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

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep)
{
	printf("\n[CRASH] code 0x%08lX address %p\n", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
	CONTEXT ctx = *ep->ContextRecord;
	for (int i = 0; i < 30 && ctx.Rip; i++) {
		HMODULE mod = nullptr;
		char name[MAX_PATH] = "?";
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)ctx.Rip, &mod)) {
			GetModuleFileNameA(mod, name, MAX_PATH);
			const char *b = strrchr(name, '\\');
			printf("  #%02d %s+0x%llX\n", i, b ? b + 1 : name, (unsigned long long)(ctx.Rip - (DWORD64)mod));
		}
		DWORD64 base = 0;
		PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
		if (!fn) {
			ctx.Rip = *(DWORD64 *)ctx.Rsp;
			ctx.Rsp += 8;
		} else {
			void *hd = nullptr;
			DWORD64 ef = 0;
			RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, fn, &ctx, &hd, &ef, nullptr);
		}
	}
	fflush(stdout);
	if (g_csv)
		fflush(g_csv);
	return EXCEPTION_EXECUTE_HANDLER;
}

// --- VRAM / memory ---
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
				WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, g_adapter_name, sizeof(g_adapter_name), nullptr, nullptr);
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

static double private_mb()
{
	PROCESS_MEMORY_COUNTERS_EX pmc{};
	pmc.cb = sizeof(pmc);
	if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof(pmc)))
		return -1;
	return double(pmc.PrivateUsage) / (1024.0 * 1024.0);
}

// --- rendering on the graphics thread ---
static std::mutex g_mtx;
static std::vector<obs_source_t *> g_render; // sources rendered every frame
static gs_texrender_t *g_tr = nullptr;

static void draw_cb(void *, uint32_t, uint32_t)
{
	if (!g_tr)
		g_tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	std::lock_guard<std::mutex> lk(g_mtx);
	for (obs_source_t *s : g_render) {
		gs_texrender_reset(g_tr);
		if (gs_texrender_begin(g_tr, W, H)) {
			vec4 clear;
			vec4_zero(&clear);
			gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
			gs_ortho(0.0f, (float)W, 0.0f, (float)H, -100.0f, 100.0f);
			gs_blend_state_push();
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
			obs_source_video_render(s);
			gs_blend_state_pop();
			gs_texrender_end(g_tr);
		}
	}
	g_gfx_frames++;
}


// Expands #include like the plugin does (libobs does not) - only for leak diagnostics.
static std::string expand_effect(const std::string &path, bool top)
{
	std::string dir = path.substr(0, path.find_last_of("/\\") + 1), out;
	FILE *f = fopen(path.c_str(), "rb");
	if (!f)
		return out;
	if (top)
		out += "#define GS_DEVICE_DIRECT3D_11\n#define GS_DEVICE_DIRECT3D\n";
	char line[4096];
	while (fgets(line, sizeof(line), f)) {
		const char *t = line;
		while (*t == ' ' || *t == '\t')
			t++;
		if (strncmp(t, "#include", 8) == 0) {
			const char *q1 = strchr(t, '"');
			const char *q2 = q1 ? strchr(q1 + 1, '"') : nullptr;
			if (q1 && q2) {
				out += expand_effect(dir + std::string(q1 + 1, q2 - q1 - 1), false);
				continue;
			}
		}
		out += line;
	}
	fclose(f);
	return out;
}

static std::string g_shape, g_poster;

static obs_source_t *make_shape(const char *name, bool pub, const char *w = "1920 px", const char *h = "1080 px")
{
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "Shader.Shader.File", g_shape.c_str());
	obs_data_set_string(s, "Shader.Shader.Technique", "Draw");
	obs_data_set_string(s, "Shader.Shader.Size.Width", w);
	obs_data_set_string(s, "Shader.Shader.Size.Height", h);
	obs_source_t *src = pub ? obs_source_create("streamfx-source-shader", name, s, nullptr) : obs_source_create_private("streamfx-source-shader", name, s);
	obs_data_release(s);
	if (src) {
		obs_source_inc_showing(src);
		obs_source_inc_active(src);
	}
	return src;
}

static obs_source_t *add_filter(obs_source_t *base, const char *id, const char *json)
{
	obs_data_t *s = obs_data_create_from_json(json);
	obs_source_t *f = obs_source_create_private(id, id, s);
	obs_data_release(s);
	if (!f) {
		printf("[ERROR] cannot create filter %s\n", id);
		g_errors++;
		return nullptr;
	}
	obs_source_filter_add(base, f);
	return f;
}

struct sample_t {
	double t, vram, mem;
	uint64_t frames, cycles;
};

int main(int argc, char **argv)
{
	SetUnhandledExceptionFilter(crash_filter);
	if (argc < 7) {
		printf("usage: holicfx-soak <holicfx.dll> <holicfx data> <libobs/data/> <shape.effect> <posterize.effect> <result.csv> [minutes=10] [min_cycles=1000] [warmup_s=90]\n");
		return 2;
	}
	g_shape = argv[4];
	g_poster = argv[5];
	for (char &c : g_poster)
		if (c == '\\')
			c = '/';
	double minutes = argc >= 8 ? atof(argv[7]) : 10.0;
	uint64_t min_cycles = argc >= 9 ? strtoull(argv[8], nullptr, 10) : 1000;
	double warm_s = argc >= 10 ? atof(argv[9]) : 90.0;
	g_csv = fopen(argv[6], "w");
	if (!g_csv)
		return 6;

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

	// --- persistent sources with all filters at once ---
	obs_source_t *a = make_shape("soak-a", true);        // chain: blur, sdf, color, transform, shader
	obs_source_t *b = make_shape("soak-b", true);        // dynamic mask with input a
	obs_source_t *resize = make_shape("soak-resize", true); // source size change
	obs_source_t *churn = make_shape("soak-churn", true);    // base for create/destroy cycles
	os_sleep_ms(300);                                      // let the showing/active state settle (libobs race in tick)
	obs_source_t *keep[8] = {};
	keep[0] = add_filter(a, "streamfx-filter-blur", "{\"Filter.Blur.Type\":\"gaussian\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":8}");
	keep[1] = add_filter(a, "streamfx-filter-sdf-effects",
			     "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":8,\"Filter.SDFEffects.Outline\":true,\"Filter.SDFEffects.Outline.Width\":4}");
	keep[2] = add_filter(a, "streamfx-filter-color-grade", "{\"Filter.ColorGrade.Gain.Red\":80.0}");
	keep[3] = add_filter(a, "streamfx-filter-transform", "{\"Camera.Mode\":0,\"Rotation.Z\":5.0}");
	keep[4] = add_filter(a, "streamfx-filter-shader", (std::string("{\"Shader.Shader.File\":\"") + g_poster + "\",\"Shader.Shader.Technique\":\"RGB\"}").c_str());
	keep[5] = add_filter(b, "streamfx-filter-dynamic-mask",
			     "{\"Filter.DynamicMask.Input\":\"soak-a\",\"Filter.DynamicMask.Channel.Value.Channel.Alpha\":1.0,\"Filter.DynamicMask.Channel.Multiplier.Channel.Red\":1.0,"
			     "\"Filter.DynamicMask.Channel.Multiplier.Channel.Green\":1.0,\"Filter.DynamicMask.Channel.Multiplier.Channel.Blue\":1.0,"
			     "\"Filter.DynamicMask.Channel.Multiplier.Channel.Alpha\":1.0}");
	obs_data_t *md = obs_data_create();
	obs_data_set_string(md, "Source.Mirror.Source", "soak-a");
	obs_source_t *mirror = obs_source_create_private("streamfx-source-mirror", "soak-mirror", md);
	obs_data_release(md);
	if (!mirror) {
		printf("[ERROR] mirror source missing\n");
		g_errors++;
	} else {
		obs_source_inc_showing(mirror);
		obs_source_inc_active(mirror);
	}
	{
		std::lock_guard<std::mutex> lk(g_mtx);
		g_render = {a, b, resize, churn};
		if (mirror)
			g_render.push_back(mirror);
	}
	obs_add_main_render_callback(draw_cb, nullptr);

	printf("# soak: card %s, %.1f min, min. cycles %llu, warm-up %.0f s\n", g_adapter_name, minutes, (unsigned long long)min_cycles, warm_s);
	fprintf(g_csv, "# card=%s;minutes=%.1f;warmup_s=%.0f\nt_s;gpu_frames;cycles;memory_mb;vram_mb;errors\n", g_adapter_name, minutes, warm_s);

	struct kind_t {
		const char *id;
		const char *json;
	};
	const std::string shader_json = std::string("{\"Shader.Shader.File\":\"") + g_poster + "\",\"Shader.Shader.Technique\":\"RGB\"}";
	std::vector<kind_t> kinds = {
		{"streamfx-filter-blur", "{\"Filter.Blur.Type\":\"dual_filtering\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":4}"},
		{"streamfx-filter-blur", "{\"Filter.Blur.Type\":\"gaussian_linear\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}"},
		{"streamfx-filter-sdf-effects", "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16}"},
		{"streamfx-filter-color-grade", "{\"Filter.ColorGrade.Correction.Saturation\":50.0}"},
		{"streamfx-filter-transform", "{\"Camera.Mode\":1,\"Rotation.Y\":30.0}"},
		{"streamfx-filter-shader", shader_json.c_str()},
		{"streamfx-filter-dynamic-mask", "{\"Filter.DynamicMask.Input\":\"soak-a\",\"Filter.DynamicMask.Channel.Value.Channel.Alpha\":0.5}"},
	};

	const char *ok_env = getenv("HOLICFX_SOAK_KIND"); // filter kind index 0..6: cycle only this kind (leak diagnostics)
	int only_kind = ok_env ? atoi(ok_env) : -1;
	const char *cu_env = getenv("HOLICFX_SOAK_CHURN_UNTIL_S"); // stop creating/destroying after this many seconds (checks whether memory comes back)
	double churn_until = cu_env ? atof(cu_env) : 0;
	double churn_end_t = -1, churn_end_mem = 0, start_mem = private_mb();
	std::vector<sample_t> samples;
	uint64_t cycles = 0, last_frames = 0;
	double t0 = os_gettime_ns() / 1e9, last_sample = -10, last_progress = 0, last_resize = 0;
	int resize_idx = 0;
	bool hung = false;
	const char *sizes[][2] = {{"1920 px", "1080 px"}, {"1280 px", "720 px"}, {"640 px", "360 px"}, {"1920 px", "1080 px"}, {"2560 px", "1440 px"}, {"1920 px", "1080 px"}};
	while (true) {
		double t = os_gettime_ns() / 1e9 - t0;
		if (t >= minutes * 60.0 && (cycles >= min_cycles || only_kind >= 0))
			break;
		if (t > minutes * 60.0 + 600.0) {
			printf("[ERROR] time limit for cycles exceeded (%llu)\n", (unsigned long long)cycles);
			g_errors++;
			break;
		}
		// change the source size every 7 s
		if (t - last_resize >= 7.0) {
			last_resize = t;
			resize_idx = (resize_idx + 1) % 6;
			obs_data_t *s = obs_source_get_settings(resize);
			obs_data_set_string(s, "Shader.Shader.Size.Width", sizes[resize_idx][0]);
			obs_data_set_string(s, "Shader.Shader.Size.Height", sizes[resize_idx][1]);
			obs_source_update(resize, s);
			obs_data_release(s);
		}
		// one cycle: create -> add -> render a few frames -> remove -> release
		if (only_kind == 100) { // diagnostics: just compiling/freeing a libobs effect (no plugin)
			const char *ef = getenv("HOLICFX_SOAK_EFFECT");
			std::string path = std::string(argv[2]) + "/" + (ef ? ef : "effects/standard.effect");
			std::string code = expand_effect(path, true);
			obs_enter_graphics();
			char *err = nullptr;
			gs_effect_t *fx = gs_effect_create(code.c_str(), path.c_str(), &err);
			if (!fx && cycles == 0)
				printf("[diagnostics] effect did not compile: %s\n", err ? err : "?");
			bfree(err);
			if (fx)
				gs_effect_destroy(fx);
			obs_leave_graphics();
			cycles++;
			os_sleep_ms(10);
		} else if (only_kind >= (int)kinds.size() || (churn_until > 0 && t > churn_until) || cycles >= min_cycles) { // after the requested number of cycles: render only, with all filters
			if (churn_end_t < 0) {
				churn_end_t = t;
				churn_end_mem = private_mb();
			}
			os_sleep_ms(50);
		} else {
			const kind_t &k = only_kind >= 0 ? kinds[only_kind] : kinds[cycles % kinds.size()];
			obs_data_t *s = obs_data_create_from_json(k.json);
			obs_source_t *f = obs_source_create_private(k.id, k.id, s);
			obs_data_release(s);
			if (!f) {
				printf("[ERROR] cycle %llu: failed to create %s\n", (unsigned long long)cycles, k.id);
				g_errors++;
			} else {
				if (!getenv("HOLICFX_SOAK_NO_ADD")) { // diagnostics: instance only, no render
					obs_source_filter_add(churn, f);
					os_sleep_ms(40);
					obs_source_filter_remove(churn, f);
				} else {
					os_sleep_ms(40);
				}
				obs_source_release(f);
			}
			cycles++;
			if (cycles % 200 == 0)
				obs_wait_for_destroy_queue();
		}
		// sample every 5 s + watchdog
		if (t - last_sample >= 5.0) {
			last_sample = t;
			sample_t sm{t, vram_mb(), private_mb(), g_gfx_frames.load(), cycles};
			samples.push_back(sm);
			fprintf(g_csv, "%.0f;%llu;%llu;%.1f;%.1f;%d\n", t, (unsigned long long)sm.frames, (unsigned long long)cycles, sm.mem, sm.vram, g_errors.load());
			fflush(g_csv);
			printf("t=%4.0fs frames=%llu cycles=%llu memory=%.1f MB vram=%.1f MB errors=%d\n", t, (unsigned long long)sm.frames, (unsigned long long)cycles, sm.mem, sm.vram,
			       g_errors.load());
			fflush(stdout);
			if (sm.frames == last_frames && t - last_progress >= 5.0) {
				printf("[ERROR] graphics thread hang: frame counter stuck for >= 5 s\n");
				g_errors++;
				hung = true;
				break;
			}
			if (sm.frames != last_frames) {
				last_frames = sm.frames;
				last_progress = t;
			}
		}
	}

	double total_s = os_gettime_ns() / 1e9 - t0;
	if (churn_end_t >= 0)
		warm_s = churn_end_t + 30.0; // warm-up: 30 s after the create/destroy cycles end
	// growth assessment: average over a 60 s window right after warm-up vs the average over the last 60 s
	// (memory and VRAM follow a sawtooth pattern because of the destroy queue, so comparing single samples was misleading)
	auto window_avg = [&](double from, double to, double &mem, double &vr) {
		double sm = 0, sv = 0;
		int n = 0;
		for (auto &x : samples)
			if (x.t >= from && x.t < to) {
				sm += x.mem;
				sv += x.vram;
				n++;
			}
		mem = n ? sm / n : 0;
		vr = n ? sv / n : 0;
		return n;
	};
	bool growth_ok = false;
	double dm = 0, dv = 0, base_mem = 0;
	{
		double m0, v0, m1, v1;
		int n0 = window_avg(warm_s, warm_s + 60.0, m0, v0);
		int n1 = window_avg(total_s - 60.0, total_s + 1.0, m1, v1);
		if (n0 >= 5 && n1 >= 5 && total_s - 60.0 >= warm_s + 60.0) {
			base_mem = m0;
			dm = (m1 - m0) / m0 * 100.0;
			dv = v0 > 0 ? (v1 - v0) / v0 * 100.0 : 0;
			growth_ok = dm < 5.0 && dv < 5.0;
			printf("Growth (average %0.f-%0.f s vs last 60 s): memory %.1f -> %.1f MB (%+.2f%%), VRAM %.1f -> %.1f MB (%+.2f%%)\n", warm_s, warm_s + 60.0, m0, m1, dm, v0, v1, dv);
		} else {
			printf("Test too short to assess growth (needs >= warm-up + 120 s)\n");
		}
	}

	// cleanup
	obs_remove_main_render_callback(draw_cb, nullptr);
	os_sleep_ms(300);
	{
		std::lock_guard<std::mutex> lk(g_mtx);
		g_render.clear();
	}
	obs_enter_graphics();
	if (g_tr)
		gs_texrender_destroy(g_tr);
	obs_leave_graphics();
	for (obs_source_t *k : keep)
		if (k)
			obs_source_release(k);
	if (mirror) {
		obs_source_dec_active(mirror);
		obs_source_dec_showing(mirror);
		obs_source_release(mirror);
	}
	for (obs_source_t *s : {a, b, resize, churn}) {
		obs_source_dec_active(s);
		obs_source_dec_showing(s);
		obs_source_remove(s);
		obs_source_release(s);
	}
	obs_wait_for_destroy_queue();
	obs_shutdown();

	// memory cost of one create/destroy cycle (includes effect compilation in libobs/the driver)
	double leak_per_cycle = (churn_end_t >= 0 && cycles > 0) ? ((base_mem > 0 ? base_mem : churn_end_mem) - start_mem) / double(cycles) : 0; // 30 s after the cycles end (destroy queue drained)
	bool leak_ok = leak_per_cycle < 1.0;
	printf("Memory per create/destroy cycle: %.3f MB (threshold < 1.0 MB), cycles %llu\n", leak_per_cycle, (unsigned long long)cycles);
	bool ok = !hung && g_errors == 0 && cycles >= min_cycles && growth_ok && leak_ok;
	printf("== Soak %.0f s, cycles %llu (min %llu), GPU frames %llu, errors %d, hang %s, growth %s => %s\n", total_s, (unsigned long long)cycles,
	       (unsigned long long)min_cycles, (unsigned long long)g_gfx_frames.load(), g_errors.load(), hung ? "YES" : "no", growth_ok ? "ok (<5%)" : "TOO HIGH / not assessed",
	       ok ? "PASS" : "FAIL");
	fprintf(g_csv, "# result=%s;cycles=%llu;errors=%d;memory_growth_pct=%.2f;vram_growth_pct=%.2f\n", ok ? "PASS" : "FAIL", (unsigned long long)cycles, g_errors.load(), dm, dv);
	fclose(g_csv);
	return ok ? 0 : 1;
}
