// HolicFX: filter correctness verification without the OBS window (K3).
//
// For each of the 8 components: creates an instance, renders >= 300 frames (Direct3D 11),
// reads the result back from the GPU and checks an objective image property, not just
// "does not crash". Test background: a Shader source using test/shape.effect (circle centered
// at 960x540, radius 300 px; rectangle 200..700 x 700..950; 32 px checkerboard; rest transparent).
//
// Usage: holicfx-verify <holicfx.dll> <holicfx data> <libobs/data/> <shape.effect> <posterize.effect> [report.txt]
// Exit: code 0 = all checks PASS and 0 libobs log errors.
// The HOLICFX_FRAMES variable (default 300) changes the number of frames per case.
#include <obs.h>
#include <obs-module.h>
#include <graphics/graphics.h>
#include <graphics/vec2.h>
#include <util/base.h>
#include <util/platform.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

static const int W = 1920, H = 1080;
static int g_errors = 0, g_fail = 0, g_pass = 0;
static FILE *g_report = nullptr;
// Child run of the "mismatch" check (HOLICFX_MISMATCH set): the plugin's error about an effect file
// of another version is expected there and counted apart from the other log errors.
static bool g_mismatch_child = false;
static int g_mismatch_logs = 0;

static void out(const char *fmt, ...)
{
	char buf[2048];
	va_list a;
	va_start(a, fmt);
	vsnprintf(buf, sizeof(buf), fmt, a);
	va_end(a);
	printf("%s\n", buf);
	if (g_report)
		fprintf(g_report, "%s\n", buf);
	fflush(stdout);
}

static void log_handler(int lvl, const char *fmt, va_list args, void *)
{
	if (lvl > LOG_WARNING)
		return;
	char buf[4096];
	vsnprintf(buf, sizeof(buf), fmt, args);
	if (g_mismatch_child && strstr(buf, "does not match this version of HolicFX")) {
		g_mismatch_logs++;
		out("[EXPECTED] %s", buf);
		return;
	}
	if (lvl <= LOG_ERROR)
		g_errors++;
	out("[%s] %s", lvl <= LOG_ERROR ? "ERROR" : "WARNING", buf);
}

// ---------- rendering and readback on the graphics thread ----------
struct frame_t {
	std::vector<uint8_t> px; // RGBA, W*H*4
	bool valid() const { return px.size() == size_t(W) * H * 4; }
	const uint8_t *at(int x, int y) const { return &px[(size_t(y) * W + x) * 4]; }
};

static bool g_load_after = false; // true: call obs_source_load after creation (like OBS when loading a scene => settings migration)
static std::mutex g_mtx;
static obs_source_t *g_src = nullptr;
static int g_target = 300;
static int g_count = 0;
static std::atomic<bool> g_done{false};
static frame_t g_last, g_prev;
static gs_texrender_t *g_tr = nullptr;
static gs_stagesurf_t *g_stage = nullptr;

static void readback(frame_t &f)
{
	gs_stage_texture(g_stage, gs_texrender_get_texture(g_tr));
	uint8_t *data = nullptr;
	uint32_t linesize = 0;
	if (gs_stagesurface_map(g_stage, &data, &linesize)) {
		f.px.resize(size_t(W) * H * 4);
		for (int y = 0; y < H; y++)
			memcpy(&f.px[size_t(y) * W * 4], data + size_t(y) * linesize, size_t(W) * 4);
		gs_stagesurface_unmap(g_stage);
	}
}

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
	g_count++;
	if (g_count == g_target - 30)
		readback(g_prev);
	if (g_count >= g_target) {
		readback(g_last);
		g_done = true;
	}
}

// Renders source `src` for g_target frames, returns the last frame (and the frame 30 earlier).
static bool render_frames(obs_source_t *src, frame_t &last, frame_t *prev = nullptr)
{
	{
		std::lock_guard<std::mutex> lk(g_mtx);
		g_count = 0;
		g_done = false;
		g_last.px.clear();
		g_prev.px.clear();
		g_src = src;
	}
	int waited = 0;
	while (!g_done.load() && waited < 90000) {
		os_sleep_ms(10);
		waited += 10;
	}
	std::lock_guard<std::mutex> lk(g_mtx);
	g_src = nullptr;
	if (!g_done.load() || !g_last.valid()) {
		out("[ERROR] render did not finish (frames %d)", g_count);
		g_errors++;
		return false;
	}
	last = g_last;
	if (prev)
		*prev = g_prev;
	return true;
}


// ---------- test audio source: a 1 kHz sine at half of full scale ----------
static std::atomic<bool> g_tone_run{false};
static const char *tone_name(void *)
{
	return "HolicFX test tone";
}
static void *tone_create(obs_data_t *, obs_source_t *src)
{
	return src;
}
static void tone_destroy(void *) {}
static void register_tone_source()
{
	obs_source_info info = {};
	info.id = "hfx-test-tone";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_AUDIO;
	info.get_name = tone_name;
	info.create = tone_create;
	info.destroy = tone_destroy;
	obs_register_source(&info);

	// The same tone in a source that also has (empty) video, like a media or browser source:
	// libobs adds video filters (such as Mirror Point) only to sources with video.
	obs_source_info av = info;
	av.id = "hfx-test-tone-av";
	av.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO;
	av.get_width = [](void *) -> uint32_t { return 16; };
	av.get_height = [](void *) -> uint32_t { return 16; };
	av.video_render = [](void *, gs_effect_t *) {};
	obs_register_source(&av);
}
// Pushes 10 ms blocks of the sine until g_tone_run turns false.
static void tone_thread(obs_source_t *src)
{
	const uint32_t rate = 48000, block = 480;
	std::vector<float> buf(block);
	uint64_t n = 0;
	uint64_t next = os_gettime_ns();
	while (g_tone_run.load()) {
		for (uint32_t i = 0; i < block; i++, n++)
			buf[i] = 0.5f * float(std::sin(2.0 * 3.14159265358979323846 * 1000.0 * double(n) / double(rate)));
		obs_source_audio a = {};
		a.data[0] = reinterpret_cast<const uint8_t *>(buf.data());
		a.frames = block;
		a.speakers = SPEAKERS_MONO;
		a.format = AUDIO_FORMAT_FLOAT_PLANAR;
		a.samples_per_sec = rate;
		a.timestamp = next;
		obs_source_output_audio(src, &a);
		next += 10000000ull;
		uint64_t now = os_gettime_ns();
		if (next > now)
			os_sleepto_ns(next);
	}
}

// ---------- source creation ----------
static std::string g_shape_path, g_posterize_path, g_sections;
static bool section_enabled(const char *n)
{
	return g_sections.empty() || g_sections.find(n) != std::string::npos;
}

static obs_source_t *make_shape(const char *name, bool is_public)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "Shader.Shader.File", g_shape_path.c_str());
	obs_data_set_string(s, "Shader.Shader.Technique", "Draw");
	obs_data_set_string(s, "Shader.Shader.Size.Width", "1920 px");
	obs_data_set_string(s, "Shader.Shader.Size.Height", "1080 px");
	obs_source_t *src = is_public ? obs_source_create("streamfx-source-shader", name, s, nullptr)
				      : obs_source_create_private("streamfx-source-shader", name, s);
	obs_data_release(s);
	if (src) {
		obs_source_inc_showing(src);
		obs_source_inc_active(src);
		// libobs: the graphics-thread tick walks source->filters without a lock while the source changes
		// showing/active state. Adding a filter in that window races (obs_source_video_tick, obs-source.c:1430),
		// so we wait for the state to settle (a libobs quirk, not a plugin issue).
		os_sleep_ms(150);
	}
	return src;
}

static void release_src(obs_source_t *s)
{
	if (!s)
		return;
	obs_source_dec_active(s);
	obs_source_dec_showing(s);
	obs_source_remove(s);
	obs_source_release(s);
}

// Case skeleton: shape source + filter with a JSON settings string -> resulting frame.
static bool render_with_filter(const char *filter_id, const std::string &json, frame_t &out_frame, frame_t *prev = nullptr)
{
	out("# render: %s %s", filter_id, json.c_str());
	obs_source_t *base = make_shape("hfx-base", false);
	if (!base)
		return false;
	obs_data_t *s = obs_data_create_from_json(json.c_str());
	obs_source_t *flt = obs_source_create_private(filter_id, filter_id, s);
	obs_data_release(s);
	if (!flt) {
		out("[ERROR] cannot create filter %s", filter_id);
		g_errors++;
		release_src(base);
		return false;
	}
	if (g_load_after)
		obs_source_load(flt);
	obs_source_filter_add(base, flt);
	bool ok = render_frames(base, out_frame, prev);
	obs_source_filter_remove(base, flt);
	obs_source_release(flt);
	release_src(base);
	return ok;
}

// Several filters on one source, in order.
static bool render_with_filters(const std::vector<std::pair<std::string, std::string>> &filters, frame_t &out_frame)
{
	obs_source_t *base = make_shape("hfx-base", false);
	if (!base)
		return false;
	std::vector<obs_source_t *> added;
	for (auto &[id, json] : filters) {
		out("# render: %s %s (filter %zu of %zu)", id.c_str(), json.c_str(), added.size() + 1, filters.size());
		obs_data_t *s = obs_data_create_from_json(json.c_str());
		obs_source_t *flt = obs_source_create_private(id.c_str(), id.c_str(), s);
		obs_data_release(s);
		if (!flt) {
			out("[ERROR] cannot create filter %s", id.c_str());
			g_errors++;
			continue;
		}
		obs_source_filter_add(base, flt);
		added.push_back(flt);
	}
	bool ok = (added.size() == filters.size()) && render_frames(base, out_frame);
	for (obs_source_t *flt : added) {
		obs_source_filter_remove(base, flt);
		obs_source_release(flt);
	}
	release_src(base);
	return ok;
}

// ---------- image measures ----------
static int alpha(const frame_t &f, int x, int y)
{
	return f.at(x, y)[3];
}

// Width of the circle edge transition on row 540 (pixels with alpha 10..245).
static int edge_width(const frame_t &f)
{
	int n = 0;
	for (int x = 1000; x < 1700; x++) {
		int a = alpha(f, x, 540);
		if (a >= 10 && a <= 245)
			n++;
	}
	return n;
}

// Extent of alpha > thr past the right edge of the circle (x=1260) on row 540.
static int extent_beyond(const frame_t &f, int thr)
{
	int e = 0;
	for (int x = 1261; x < W; x++) {
		if (alpha(f, x, 540) > thr)
			e = x - 1260;
		else
			break;
	}
	return e;
}

// Mean |horizontal gradient| of the R channel inside the circle (checkerboard).
static double interior_gradient(const frame_t &f)
{
	double sum = 0;
	long n = 0;
	for (int y = 420; y < 660; y += 2)
		for (int x = 820; x < 1100; x++) {
			sum += std::abs(int(f.at(x + 1, y)[0]) - int(f.at(x, y)[0]));
			n++;
		}
	return sum / double(n);
}

// Sum of alpha past the right edge of the circle on row 540 (grows smoothly with the blur size).
static double outward_alpha(const frame_t &f)
{
	double s = 0;
	for (int x = 1261; x < W; x++)
		s += alpha(f, x, 540);
	return s;
}

// Width of the edge transition on column 960 above the circle (top edge at y=240).
static int edge_width_vertical(const frame_t &f)
{
	int n = 0;
	for (int y = 0; y < 540; y++) {
		int a = alpha(f, 960, y);
		if (a >= 10 && a <= 245)
			n++;
	}
	return n;
}

static double alpha_sum(const frame_t &f)
{
	double s = 0;
	for (size_t i = 3; i < f.px.size(); i += 4)
		s += f.px[i];
	return s;
}

// Mean RGB channels over opaque pixels (alpha >= 250).
static void mean_rgb(const frame_t &f, double m[3], long *count = nullptr)
{
	double s[3] = {0, 0, 0};
	long n = 0;
	for (size_t i = 0; i < f.px.size(); i += 4)
		if (f.px[i + 3] >= 250) {
			s[0] += f.px[i];
			s[1] += f.px[i + 1];
			s[2] += f.px[i + 2];
			n++;
		}
	for (int c = 0; c < 3; c++)
		m[c] = n ? s[c] / double(n) : 0;
	if (count)
		*count = n;
}

struct bbox_t {
	int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
	long n = 0;
};

// Bounding box of pixels with alpha > thr that satisfy the predicate.
static bbox_t bbox(const frame_t &f, int thr, const std::function<bool(int, int)> &pred)
{
	bbox_t b;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			if (f.at(x, y)[3] > thr && pred(x, y)) {
				b.x0 = std::min(b.x0, x);
				b.y0 = std::min(b.y0, y);
				b.x1 = std::max(b.x1, x);
				b.y1 = std::max(b.y1, y);
				b.n++;
			}
	return b;
}

static double max_diff(const frame_t &a, const frame_t &b, long *over = nullptr, int thr = 2)
{
	int m = 0;
	long o = 0;
	for (size_t i = 0; i < a.px.size(); i++) {
		int d = std::abs(int(a.px[i]) - int(b.px[i]));
		m = std::max(m, d);
		if (d > thr)
			o++;
	}
	if (over)
		*over = o;
	return m;
}

// ---------- result log ----------
static void check(const char *component, const std::string &name, bool ok, const char *fmt, ...)
{
	char buf[1024];
	va_list a;
	va_start(a, fmt);
	vsnprintf(buf, sizeof(buf), fmt, a);
	va_end(a);
	(ok ? g_pass : g_fail)++;
	out("%s | %-12s | %-52s | %s", ok ? "PASS" : "FAIL", component, name.c_str(), buf);
}


// On a crash, prints the code, address and stack as module+offset (resolve via the pdb of the built dll).
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep)
{
	char buf[4096];
	int n = snprintf(buf, sizeof(buf), "\n[CRASH] code 0x%08lX address %p", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
	if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
		n += snprintf(buf + n, sizeof(buf) - n, " (%s of address %p)", ep->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
			      (void *)ep->ExceptionRecord->ExceptionInformation[1]);
	n += snprintf(buf + n, sizeof(buf) - n, "\n");
	CONTEXT ctx = *ep->ContextRecord;
	for (int i = 0; i < 40 && ctx.Rip; i++) {
		HMODULE mod = nullptr;
		char name[MAX_PATH] = "?";
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)ctx.Rip, &mod)) {
			GetModuleFileNameA(mod, name, MAX_PATH);
			const char *b = strrchr(name, '\\');
			n += snprintf(buf + n, sizeof(buf) - n, "  #%02d %s+0x%llX\n", i, b ? b + 1 : name, (unsigned long long)(ctx.Rip - (DWORD64)mod));
		} else {
			n += snprintf(buf + n, sizeof(buf) - n, "  #%02d %p\n", i, (void *)ctx.Rip);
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
	printf("%s", buf);
	if (g_report)
		fprintf(g_report, "%s", buf);
	fflush(stdout);
	if (g_report)
		fflush(g_report);
	return EXCEPTION_EXECUTE_HANDLER;
}

int main(int argc, char **argv)
{
	SetUnhandledExceptionFilter(crash_filter);
	if (argc < 6) {
		printf("usage: holicfx-verify <holicfx.dll> <holicfx data> <libobs/data/> <shape.effect> <posterize.effect> [report.txt]\n");
		return 2;
	}
	g_shape_path = argv[4];
	g_posterize_path = argv[5];
	if (argc >= 7)
		g_report = fopen(argv[6], "w");
	if (const char *e = getenv("HOLICFX_SECTIONS"))
		g_sections = e; // e.g. "sdf,blur" (empty = all)
	if (const char *e = getenv("HOLICFX_FRAMES"))
		g_target = std::max(60, atoi(e));
	if (getenv("HOLICFX_MISMATCH")) {
		g_mismatch_child = true;
		g_sections = "-"; // no regular section
		g_target = 120;
	}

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
	register_tone_source();
	obs_add_main_render_callback(draw_cb, nullptr);

	out("# HolicFX filter verification, frames per case: %d, resolution %dx%d", g_target, W, H);

	// --- reference: the bare source ---
	frame_t ref, ref_prev;
	{
		obs_source_t *base = make_shape("hfx-ref", false);
		if (!base || !render_frames(base, ref, &ref_prev)) {
			out("[ERROR] no reference image");
			return 6;
		}
		release_src(base);
	}
	long ref_over = 0;
	max_diff(ref, ref_prev, &ref_over);
	int ref_edge = edge_width(ref);
	double ref_grad = interior_gradient(ref);
	double ref_alpha = alpha_sum(ref);
	double ref_rgb[3];
	long ref_n = 0;
	mean_rgb(ref, ref_rgb, &ref_n);
	check("reference", "image is stable (frame N vs N-30)", ref_over == 0, "differing bytes: %ld", ref_over);
	check("reference", "circle in position (center, outside, edge)", alpha(ref, 960, 540) == 255 && alpha(ref, 1300, 540) == 0 && ref_edge <= 3,
	      "alpha(960,540)=%d alpha(1300,540)=%d edge width=%d", alpha(ref, 960, 540), alpha(ref, 1300, 540), ref_edge);

	// --- BLUR ---
	if (section_enabled("blur")) {
		const char *types[] = {"box", "box_linear", "gaussian", "gaussian_linear"};
		int widths[3] = {0, 0, 0};
		for (const char *t : types) {
			frame_t f;
			std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}";
			if (!render_with_filter("streamfx-filter-blur", js, f)) {
				check("blur", std::string(t) + " 16px renders", false, "no image");
				continue;
			}
			int ew = edge_width(f);
			double g = interior_gradient(f);
			double as = alpha_sum(f) / ref_alpha;
			// gaussian_linear blurs less than gaussian at the same size (different kernel, upstream behavior): threshold 0.8
			double thr = std::string(t) == "gaussian_linear" ? 0.8 : 0.6;
			check("blur", std::string(t) + " 16px: wider edge, smaller gradient", ew >= 8 && g < thr * ref_grad,
			      "edge width %d (ref %d), gradient %.3f (ref %.3f)", ew, ref_edge, g, ref_grad);
			check("blur", std::string(t) + " 16px: preserves alpha sum +-3%", as > 0.97 && as < 1.03, "ratio %.4f", as);
		}
		int sizes[3] = {4, 16, 32};
		for (const char *t : {"gaussian", "gaussian_linear", "box"}) {
			for (int i = 0; i < 3; i++) {
				frame_t f;
				std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":" + std::to_string(sizes[i]) + "}";
				widths[i] = render_with_filter("streamfx-filter-blur", js, f) ? edge_width(f) : -1;
			}
			check("blur", std::string(t) + ": edge width grows with size 4<16<32", widths[0] < widths[1] && widths[1] < widths[2], "4px:%d 16px:%d 32px:%d",
			      widths[0], widths[1], widths[2]);
		}
		frame_t f;
		if (render_with_filter("streamfx-filter-blur", "{\"Filter.Blur.Type\":\"dual_filtering\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":4}", f)) {
			int ew = edge_width(f);
			check("blur", "dual_filtering 4 levels: wider edge, smaller gradient", ew >= 6 && interior_gradient(f) < 0.8 * ref_grad,
			      "edge width %d, gradient %.3f", ew, interior_gradient(f));
		}
		// HolicFX 0.9.1: continuous size, 0 = no blur, sizes up to 256 (downscaled passes), directional
		for (const char *t : {"box", "gaussian", "gaussian_linear"}) {
			double o[3] = {-1, -1, -1};
			const char *sz[3] = {"12", "12.5", "13"};
			for (int i = 0; i < 3; i++) {
				std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":" + sz[i] + "}";
				o[i] = render_with_filter("streamfx-filter-blur", js, f) ? outward_alpha(f) : -1;
			}
			check("blur", std::string(t) + ": fractional size 12.5 lies between 12 and 13", o[0] >= 0 && o[0] < o[1] && o[1] < o[2],
			      "alpha past the edge 12:%.0f 12.5:%.0f 13:%.0f", o[0], o[1], o[2]);
		}
		// HolicFX 0.9.4: Gaussian blurs switch to the half-size copy from a reach of 12 texels (size 6 for
		// gaussian, 11 for gaussian_linear). The blur must keep growing smoothly across that point.
		for (auto [t, sizes] : std::vector<std::pair<const char *, std::vector<const char *>>>{{"gaussian", {"5.8", "5.95", "6.05", "6.2"}},
											      {"gaussian_linear", {"10.8", "10.95", "11.05", "11.2"}}}) {
			std::vector<double> o;
			for (const char *sz : sizes) {
				std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":" + sz + "}";
				o.push_back(render_with_filter("streamfx-filter-blur", js, f) ? outward_alpha(f) : -1);
			}
			// Equal steps in size: the step across the switch (o[2] - o[1]) is no more than twice the others.
			double before = o[1] - o[0], across = o[2] - o[1], after = o[3] - o[2];
			bool ok = o[0] >= 0 && before > 0 && across > 0 && after > 0 && across < 2.0 * std::max(before, after);
			check("blur", std::string(t) + ": no jump where the half-size copy starts", ok, "alpha past the edge %s:%.0f %s:%.0f %s:%.0f %s:%.0f", sizes[0], o[0], sizes[1],
			      o[1], sizes[2], o[2], sizes[3], o[3]);
		}
		for (const char *t : {"box", "gaussian"}) {
			std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":0}";
			if (render_with_filter("streamfx-filter-blur", js, f)) {
				long over = 0;
				double md = max_diff(ref, f, &over, 1);
				check("blur", std::string(t) + " size 0: same as the unfiltered image", md <= 1, "max diff %.0f, pixels over 1: %ld", md, over);
			}
		}
		for (const char *t : {"box", "box_linear", "gaussian", "gaussian_linear"}) {
			int ew[3] = {-1, -1, -1};
			double as[3] = {0, 0, 0};
			const char *sz[3] = {"32", "128", "256"};
			for (int i = 0; i < 3; i++) {
				std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":" + sz[i] + "}";
				if (render_with_filter("streamfx-filter-blur", js, f)) {
					ew[i] = edge_width(f);
					as[i] = alpha_sum(f) / ref_alpha;
				}
			}
			check("blur", std::string(t) + ": 128 and 256 px render, blur grows 32<128<=256", ew[0] > 0 && ew[0] < ew[1] && ew[1] <= ew[2],
			      "edge width 32:%d 128:%d 256:%d", ew[0], ew[1], ew[2]);
			check("blur", std::string(t) + " 128 px: preserves alpha sum +-3%", as[1] > 0.97 && as[1] < 1.03, "ratio %.4f (256 px: %.4f)", as[1], as[2]);
		}
		for (const char *t : {"box", "gaussian"}) {
			std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"directional\",\"Filter.Blur.Angle\":0,\"Filter.Blur.Size\":64}";
			if (render_with_filter("streamfx-filter-blur", js, f)) {
				int eh = edge_width(f), ev = edge_width_vertical(f);
				// the top of the circle is curved, so an X blur softens it a little in Y too; an area blur would make both wide
				check("blur", std::string(t) + " directional 64 px, angle 0: blurs mostly along X", eh >= 20 && ev * 4 < eh, "edge width X %d, Y %d", eh, ev);
			}
		}
	}

	// HolicFX 0.9.1: Rotational and Zoom blurs (two passes above 24 taps)
	if (section_enabled("blur")) {
		frame_t f;
		for (const char *t : {"box", "gaussian"}) {
			auto js = [&](const char *sub, const char *size) {
				return std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"" + sub +
				       "\",\"Filter.Blur.Angle\":10,\"Filter.Blur.Size\":" + size + "}";
			};
			// rotation around the circle center: the checkerboard inside is smeared, the circle keeps its alpha
			double g[3] = {-1, -1, -1}, as = 0;
			const char *sz[3] = {"8", "64", "256"};
			for (int i = 0; i < 3; i++)
				if (render_with_filter("streamfx-filter-blur", js("rotational", sz[i]), f)) {
					g[i] = interior_gradient(f);
					if (i == 2)
						as = alpha_sum(f) / ref_alpha;
				}
			check("blur", std::string(t) + " rotational: smears more with size 8>64>=256 (gradient), keeps alpha +-3%",
			      g[0] > 0 && g[1] < g[0] && g[2] <= g[1] * 1.05 && g[0] < ref_grad && as > 0.97 && as < 1.03,
			      "gradient 8:%.3f 64:%.3f 256:%.3f (ref %.3f), alpha ratio at 256: %.4f", g[0], g[1], g[2], ref_grad, as);
			// zoom from the circle center: the edge is smeared outwards
			int ew[3] = {-1, -1, -1};
			for (int i = 0; i < 3; i++)
				ew[i] = render_with_filter("streamfx-filter-blur", js("zoom", sz[i]), f) ? edge_width(f) : -1;
			check("blur", std::string(t) + " zoom: edge widens with size 8<64<=256", ew[0] > 0 && ew[0] < ew[1] && ew[1] <= ew[2],
			      "edge width 8:%d 64:%d 256:%d", ew[0], ew[1], ew[2]);
			// sizes just below and just above the two-pass threshold look the same
			// kernel reach - 1 > 24 taps: box at size 24, gaussian rotational (reach 2 x size) at 12.5, gaussian zoom at 25.
			// A step of 0.2 across the threshold (one pass -> two passes) must change the image about as much as the
			// same step below it (both one pass).
			for (const char *sub : {"rotational", "zoom"}) {
				bool        box = std::string(t) == "box", rot = std::string(sub) == "rotational";
				const char *s0  = box ? "23.7" : (rot ? "12.2" : "24.7");
				const char *s1  = box ? "23.9" : (rot ? "12.4" : "24.9");
				const char *s2  = box ? "24.1" : (rot ? "12.6" : "25.1");
				frame_t a, b, c;
				if (render_with_filter("streamfx-filter-blur", js(sub, s0), a) && render_with_filter("streamfx-filter-blur", js(sub, s1), b) &&
				    render_with_filter("streamfx-filter-blur", js(sub, s2), c)) {
					long   o_below = 0, o_across = 0;
					double m_below = max_diff(a, b, &o_below, 4), m_across = max_diff(b, c, &o_across, 4);
					check("blur", std::string(t) + " " + sub + ": no jump at the two-pass threshold (" + s1 + " -> " + s2 + ")",
					      // the second pass samples the first one again (bilinear), which softens the checkerboard a little more:
					      // allow that on up to 1% of the frame, but no larger difference than a normal step of 0.2
					      m_across <= m_below * 1.5 + 4 && o_across <= o_below * 2 + W * H / 100,
					      "across: max diff %.0f, pixels over 4: %ld; below (%s -> %s): max diff %.0f, pixels over 4: %ld", m_across, o_across, s0, s1,
					      m_below, o_below);
				}
			}
		}
	}

	// --- SDF EFFECTS ---
	if (section_enabled("sdf")) {
		frame_t f;
		// outer glow, red 0xFF0000FF (ABGR)
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,\"Filter.SDFEffects.Glow.Outer.Sharpness\":0,"
				       "\"Filter.SDFEffects.Glow.Outer.Color\":4278190335,\"Filter.SDFEffects.Glow.Outer.Alpha\":100}",
				       f)) {
			const uint8_t *p = f.at(1263, 540);
			int ext = extent_beyond(f, 5);
			check("sdf-effects", "glow: pixel just past the edge has the glow color (red)", p[3] > 20 && p[0] > 2 * (p[1] + p[2]) && p[0] >= 40,
			      "RGBA(1263,540)=%d,%d,%d,%d", p[0], p[1], p[2], p[3]);
			check("sdf-effects", "glow: extent ~ width 16 px (12..20)", ext >= 12 && ext <= 20, "extent %d px", ext);
			check("sdf-effects", "glow: no color far beyond the extent", alpha(f, 1300, 540) == 0, "alpha(1300,540)=%d", alpha(f, 1300, 540));
			check("sdf-effects", "glow: shape interior untouched", std::abs(alpha(f, 960, 540) - 255) <= 1, "alpha(960,540)=%d", alpha(f, 960, 540));
		}
		// white outline
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Outline\":true,\"Filter.SDFEffects.Outline.Width\":16,\"Filter.SDFEffects.Outline.Color\":4294967295}", f)) {
			int ext = extent_beyond(f, 200);
			// the outline is centered on the edge (shader: |dist - offset| / width), so it reaches ~width/2 outward
			const uint8_t *p = f.at(1264, 540);
			check("sdf-effects", "outline: white, outward ~width/2 = 8 px (6..10)", ext >= 6 && ext <= 10 && p[0] > 240 && p[1] > 240 && p[2] > 240,
			      "extent(alpha>200)=%d, RGBA at midpoint=%d,%d,%d,%d", ext, p[0], p[1], p[2], p[3]);
		}
		// HolicFX 0.9.1: wide effects are complete on the first frames (Jump Flooding, no convergence over time)
		for (int width : {64, 256}) {
			std::string js = "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":" + std::to_string(width) +
					 ",\"Filter.SDFEffects.Glow.Outer.Sharpness\":0,\"Filter.SDFEffects.Glow.Outer.Color\":4278190335,\"Filter.SDFEffects.Glow.Outer.Alpha\":100}";
			frame_t early;
			if (render_with_filter("streamfx-filter-sdf-effects", js, f, &early)) {
				int ext = extent_beyond(f, 5), ext_early = extent_beyond(early, 5);
				check("sdf-effects", "glow " + std::to_string(width) + " px: extent ~ width (-25%..+10%), same 30 frames earlier",
				      ext >= width * 3 / 4 && ext <= width + width / 10 && ext == ext_early, "extent %d px, 30 frames earlier %d px", ext, ext_early);
			}
		}
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Outline\":true,\"Filter.SDFEffects.Outline.Width\":64,\"Filter.SDFEffects.Outline.Color\":4294967295}", f)) {
			int ext = extent_beyond(f, 200);
			// sharpness 50% (default): alpha > 200 up to |dist| < 0.61 * width, 39 px
			check("sdf-effects", "outline 64 px: alpha>200 outward ~0.6 x width (32..42)", ext >= 32 && ext <= 42, "extent(alpha>200)=%d", ext);
		}
		// black outer shadow
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Shadow.Outer\":true,\"Filter.SDFEffects.Shadow.Outer.Range.Maximum\":16,\"Filter.SDFEffects.Shadow.Outer.Color\":4278190080}",
				       f)) {
			int ext = extent_beyond(f, 5);
			const uint8_t *p = f.at(1263, 540);
			check("sdf-effects", "shadow: dark pixel past the edge, extent 10..20 px", p[3] > 20 && p[0] < 20 && p[1] < 20 && p[2] < 20 && ext >= 10 && ext <= 20,
			      "RGBA(1263,540)=%d,%d,%d,%d extent %d", p[0], p[1], p[2], p[3], ext);
		}
	}

	// --- COLOR GRADE ---
	if (section_enabled("color")) {
		frame_t f;
		double m[3];
		long n = 0;
		if (render_with_filter("streamfx-filter-color-grade", "{\"Filter.ColorGrade.Gain.Red\":50.0}", f)) {
			mean_rgb(f, m, &n);
			double r = m[0] / ref_rgb[0], g = m[1] / ref_rgb[1], b = m[2] / ref_rgb[2];
			check("color-grade", "red gain 50%: R x0.5, G and B unchanged", std::abs(r - 0.5) < 0.04 && std::abs(g - 1) < 0.03 && std::abs(b - 1) < 0.03,
			      "ratios R %.3f G %.3f B %.3f (px %ld/%ld)", r, g, b, n, ref_n);
		}
		if (render_with_filter("streamfx-filter-color-grade", "{\"Filter.ColorGrade.Correction.Saturation\":0.0}", f)) {
			int worst = 0;
			for (int y = 440; y < 640; y += 7)
				for (int x = 860; x < 1060; x += 7) {
					const uint8_t *p = f.at(x, y);
					worst = std::max({worst, std::abs(p[0] - p[1]), std::abs(p[1] - p[2])});
				}
			check("color-grade", "saturation 0%: grayscale image (R=G=B)", worst <= 3, "largest channel difference %d", worst);
		}
		if (render_with_filter("streamfx-filter-color-grade", "{\"Filter.ColorGrade.Offset.All\":20.0}", f)) {
			mean_rgb(f, m, &n);
			bool up = m[0] > ref_rgb[0] + 20 && m[1] > ref_rgb[1] + 20 && m[2] > ref_rgb[2] + 20;
			check("color-grade", "offset +20%: all channels brighter", up, "mean R %.1f->%.1f G %.1f->%.1f B %.1f->%.1f", ref_rgb[0], m[0], ref_rgb[1],
			      m[1], ref_rgb[2], m[2]);
		}
		if (render_with_filter("streamfx-filter-color-grade", "{}", f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("color-grade", "default settings: image unchanged", over == 0, "max difference %.0f, bytes >3: %ld", md, over);
		}
	}

	// --- TRANSFORM (3D): orthographic mode ---
	if (section_enabled("transform")) {
		frame_t f;
		// 180 degree rotation around the Z axis: the circle stays, the rectangle lands at (1470,255)
		if (render_with_filter("streamfx-filter-transform", "{\"Camera.Mode\":0,\"Rotation.Z\":180.0}", f)) {
			auto not_circle = [](int x, int y) { return std::hypot(x - 960.0, y - 540.0) > 320.0; };
			bbox_t b = bbox(f, 128, not_circle);
			int w = b.x1 - b.x0 + 1, h = b.y1 - b.y0 + 1;
			int cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2;
			check("transform", "Z rotation 180: 500x250 rectangle at (1470,255)",
			      b.n > 0 && std::abs(w - 501) <= 4 && std::abs(h - 251) <= 4 && std::abs(cx - 1470) <= 4 && std::abs(cy - 255) <= 4,
			      "bbox %dx%d center (%d,%d) px=%ld", w, h, cx, cy, b.n);
			check("transform", "Z rotation 180: old rectangle position is empty", alpha(f, 450, 825) == 0, "alpha(450,825)=%d", alpha(f, 450, 825));
		}
		if (render_with_filter("streamfx-filter-transform", "{\"Camera.Mode\":0,\"Scale.X\":50.0,\"Scale.Y\":50.0}", f)) {
			int ext_r = 0;
			for (int x = 960; x < W; x++)
				if (alpha(f, x, 540) > 128)
					ext_r = x - 960;
				else
					break;
			check("transform", "scale 50%: circle radius 300 -> 150 px", std::abs(ext_r - 150) <= 3, "radius %d px", ext_r);
		}
		// HolicFX 0.9.1: the filters share one pool of targets and mip-mapped textures
		{
			const std::string rot180 = "{\"Camera.Mode\":0,\"Rotation.Z\":180.0}";
			if (render_with_filters({{"streamfx-filter-transform", rot180}, {"streamfx-filter-transform", rot180}}, f)) {
				double as = alpha_sum(f) / ref_alpha;
				check("transform", "two filters on one source, 180 + 180: rectangle back in place, alpha kept",
				      alpha(f, 450, 825) > 200 && alpha(f, 960, 540) > 250 && std::abs(as - 1) < 0.01, "alpha(450,825)=%d alpha(960,540)=%d ratio %.4f",
				      alpha(f, 450, 825), alpha(f, 960, 540), as);
			}
			const std::string rot90 = "{\"Camera.Mode\":0,\"Rotation.Z\":90.0,\"Mipmapping\":true}";
			// One filter alone must move the rectangle (a skipped filter would leave it in place).
			if (render_with_filter("streamfx-filter-transform", rot90, f))
				check("transform", "mip-mapping, Z rotation 90: rectangle moved", alpha(f, 450, 825) == 0 && alpha(f, 960, 540) > 250,
				      "alpha(450,825)=%d alpha(960,540)=%d", alpha(f, 450, 825), alpha(f, 960, 540));
			if (render_with_filters({{"streamfx-filter-transform", rot90},
						 {"streamfx-filter-transform", rot90},
						 {"streamfx-filter-transform", rot90},
						 {"streamfx-filter-transform", rot90}},
						f)) {
				double as = alpha_sum(f) / ref_alpha;
				check("transform", "four filters with mip-mapping, 4 x 90: rectangle back in place",
				      alpha(f, 450, 825) > 200 && alpha(f, 960, 540) > 250 && std::abs(as - 1) < 0.03, "alpha(450,825)=%d alpha(960,540)=%d ratio %.4f",
				      alpha(f, 450, 825), alpha(f, 960, 540), as);
			}
			if (render_with_filter("streamfx-filter-transform", "{\"Camera.Mode\":0,\"Scale.X\":25.0,\"Scale.Y\":25.0,\"Mipmapping\":true}", f)) {
				int ext_r = 0;
				for (int x = 960; x < W; x++)
					if (alpha(f, x, 540) > 128)
						ext_r = x - 960;
					else
						break;
				check("transform", "mip-mapping, scale 25%: circle radius 300 -> 75 px", std::abs(ext_r - 75) <= 3, "radius %d px", ext_r);
			}
		}
		if (render_with_filter("streamfx-filter-transform", "{}", f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("transform", "default settings (corner pin): image unchanged", over < 200, "max difference %.0f, bytes >3: %ld", md, over);
		}
	}

	// --- SHADER (filter from data/examples/shaders) ---
	if (section_enabled("shader")) {
		frame_t f;
		std::string pp = g_posterize_path;
		for (char &c : pp)
			if (c == '\\')
				c = '/';
		std::string js = "{\"Shader.Shader.File\":\"" + pp + "\",\"Shader.Shader.Technique\":\"RGB\"}";
		if (render_with_filter("streamfx-filter-shader", js, f)) {
			long bad = 0, tot = 0;
			for (int y = 0; y < H; y += 3)
				for (int x = 0; x < W; x += 3) {
					const uint8_t *p = f.at(x, y);
					if (p[3] < 250)
						continue;
					tot++;
					for (int c = 0; c < 3; c++)
						if (p[c] > 8 && p[c] < 247)
							bad++;
				}
			double m[3];
			mean_rgb(f, m);
			check("shader", "posterize (levels=1): channels only 0 or 255", tot > 1000 && bad == 0,
			      "pixels %ld, intermediate channels %ld, means %.0f/%.0f/%.0f", tot, bad, m[0], m[1], m[2]);
			check("shader", "posterize: shape preserved (alpha as in the reference)", std::abs(alpha_sum(f) / ref_alpha - 1) < 0.01, "alpha ratio %.4f",
			      alpha_sum(f) / ref_alpha);
		}

		// Test shaders next to test/shape.effect.
		std::string dir = g_shape_path;
		for (char &c : dir)
			if (c == '\\')
				c = '/';
		dir = dir.substr(0, dir.find_last_of('/') + 1);
		auto shader_json = [&](const char *file, const char *tech, const char *extra = "") {
			return std::string("{\"Shader.Shader.File\":\"") + dir + file + "\",\"Shader.Shader.Technique\":\"" + tech + "\"" + extra + "}";
		};
		double mr[3];
		long ref_count = 0;
		mean_rgb(ref, mr, &ref_count);

		// Multiple passes: each pass reads the previous one through PassInput and knows its index.
		if (render_with_filter("streamfx-filter-shader", shader_json("shader-chain.effect", "Half"), f)) {
			double m[3];
			mean_rgb(f, m);
			double r = m[0] / mr[0], b = m[2] / mr[2];
			check("shader", "two passes x0.5 through PassInput (PassInfo checked): color x0.25", std::abs(r - 0.25) < 0.02 && std::abs(b - 0.25) < 0.02 &&
			      std::abs(alpha_sum(f) / ref_alpha - 1) < 0.01, "red ratio %.3f, blue ratio %.3f, alpha ratio %.4f", r, b, alpha_sum(f) / ref_alpha);
		}
		// HDR: x4 then x0.25 survives only in a 16-bit float target.
		if (render_with_filter("streamfx-filter-shader", shader_json("shader-chain.effect", "Boost", ",\"Shader.Shader.Format\":\"RGBA16F\""), f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("shader", "RGBA16F: x4 then x0.25 gives the original image", over < 2000, "max difference %.0f, bytes >3: %ld", md, over);
		}
		if (render_with_filter("streamfx-filter-shader", shader_json("shader-chain.effect", "Boost", ",\"Shader.Shader.Format\":\"RGBA\""), f)) {
			int top = 0;
			for (int y = 0; y < H; y += 2)
				for (int x = 0; x < W; x += 2)
					for (int c = 0; c < 3; c++)
						top = std::max<int>(top, f.at(x, y)[c]);
			check("shader", "RGBA (8-bit): x4 then x0.25 is clipped to 64 or less", top <= 66 && top >= 60, "brightest channel %d", top);
		}
		// Size metadata.
		if (render_with_filter("streamfx-filter-shader", shader_json("shader-info.effect", "Size"), f)) {
			const uint8_t *p = f.at(960, 540);
			check("shader", "InputASize = 1920x1080 (and 1/width), RenderInfo.x = 0 for RGBA",
			      std::abs(p[0] - 120) <= 2 && std::abs(p[1] - 67) <= 2 && std::abs(p[2] - 128) <= 2 && p[3] >= 253, "pixel %d/%d/%d/%d (expected 120/67/128/255)",
			      p[0], p[1], p[2], p[3]);
		}
		// PreviousOutput: the shader sees its own last frame.
		{
			frame_t prev;
			if (render_with_filter("streamfx-filter-shader", shader_json("shader-feedback.effect", "Count"), f, &prev)) {
				int step = (int(f.at(960, 540)[0]) - int(prev.at(960, 540)[0]) + 256) % 256;
				int step2 = (int(f.at(100, 100)[0]) - int(prev.at(100, 100)[0]) + 256) % 256;
				check("shader", "PreviousOutput: +1/64 per frame, 30 frames = +120 levels", std::abs(step - 120) <= 4 && std::abs(step2 - 120) <= 4,
				      "change over 30 frames: %d (center), %d (corner)", step, step2);
			}
		}
		// Audio input: a 1 kHz sine at -6 dB from another source.
		{
			obs_source_t *tone = obs_source_create("hfx-test-tone", "hfx-tone", nullptr, nullptr);
			g_tone_run = true;
			std::thread pusher(tone_thread, tone);
			if (render_with_filter("streamfx-filter-shader", shader_json("shader-info.effect", "Audio", ",\"Shader.Shader.Audio\":\"hfx-tone\""), f)) {
				const uint8_t *p = f.at(960, 540);
				check("shader", "audio: 1 kHz sine at -6 dB lifts level and the 1 kHz band, not 100 Hz", p[0] > 200 && p[1] > 200 && p[2] < 60 && p[3] > 250,
				      "level %d, 1 kHz band %d, 100 Hz band %d, sound present %d (of 255)", p[0], p[1], p[2], p[3]);
			}
			g_tone_run = false;
			pusher.join();
			if (render_with_filter("streamfx-filter-shader", shader_json("shader-info.effect", "Audio", ",\"Shader.Shader.Audio\":\"hfx-tone\""), f)) {
				const uint8_t *p = f.at(960, 540);
				check("shader", "audio: source without sound gives 0", p[0] < 5 && p[1] < 5 && p[3] < 5, "level %d, 1 kHz band %d, sound present %d", p[0],
				      p[1], p[3]);
			}
			obs_source_remove(tone);
			obs_source_release(tone);
		}

		// Ready-made examples (data/examples/shaders/filter), next to posterize.effect.
		std::string ex = pp.substr(0, pp.find_last_of('/') + 1);
		auto example_json = [&](const char *file, const char *extra = "") {
			return std::string("{\"Shader.Shader.File\":\"") + ex + file + "\",\"Shader.Shader.Technique\":\"Draw\"" + extra + "}";
		};
		if (render_with_filter("streamfx-filter-shader", example_json("glitch.effect", ",\"_00_Strength\":0.0,\"_02_Split\":0.0"), f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("shader", "glitch.effect with strength 0: image unchanged", over < 200, "max difference %.0f, bytes >3: %ld", md, over);
		}
		if (render_with_filter("streamfx-filter-shader", example_json("glitch.effect", ",\"_00_Strength\":100.0,\"_02_Split\":2.0"), f)) {
			long over = 0;
			max_diff(ref, f, &over, 8);
			check("shader", "glitch.effect with strength 100: picture broken up", over > 20000 && std::abs(alpha_sum(f) / ref_alpha - 1) < 0.5,
			      "bytes >8 changed: %ld, alpha ratio %.3f", over, alpha_sum(f) / ref_alpha);
		}
		if (render_with_filter("streamfx-filter-shader", example_json("neon-glow.effect", ",\"_03_Flicker\":0.0,\"_01_Radius\":24.0"), f)) {
			int beyond = extent_beyond(f, 8);
			int a_out = alpha(f, 960 + 300 + 12, 540);
			int a_far = alpha(f, 960 + 300 + 80, 540);
			check("shader", "neon-glow.effect (2 passes): glow outside the shape, fading out", beyond >= 10 && beyond <= 40 && a_out > 40 && a_far == 0 &&
			      alpha(f, 960, 540) >= 253, "glow reach %d px, alpha 12 px out %d, 80 px out %d", beyond, a_out, a_far);
		}
		if (render_with_filter("streamfx-filter-shader", example_json("audio-pulse.effect"), f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("shader", "audio-pulse.effect without sound: image unchanged", over < 200, "max difference %.0f, bytes >3: %ld", md, over);
		}
		{
			obs_source_t *tone = obs_source_create("hfx-test-tone", "hfx-tone", nullptr, nullptr);
			g_tone_run = true;
			std::thread pusher(tone_thread, tone);
			// React to the overall level (-6 dB = 0.9) with no threshold, zoom 20%, flash 0, no bars.
			if (render_with_filter("streamfx-filter-shader",
					       example_json("audio-pulse.effect", ",\"Shader.Shader.Audio\":\"hfx-tone\",\"_00_Band\":3,\"_01_Zoom\":20.0,\"_02_Flash\":0.0,\"_03_Threshold\":0.0,\"_04_Bars\":false"), f)) {
				// The circle (radius 300) grows by up to 20% around the center.
				int r = 0;
				for (int x = 960; x < W && alpha(f, x, 540) > 128; x++)
					r = x - 960;
				check("shader", "audio-pulse.effect with sound: picture zooms in", r >= 340 && r <= 362, "circle radius %d px (300 without sound)", r);
			}
			g_tone_run = false;
			pusher.join();
			obs_source_remove(tone);
			obs_source_release(tone);
		}
	}

	// --- MIRROR ---
	if (section_enabled("mirror")) {
		obs_source_t *orig = make_shape("hfx-original", true);
		obs_data_t *s = obs_data_create();
		obs_data_set_string(s, "Source.Mirror.Source", "hfx-original");
		obs_source_t *mir = obs_source_create_private("streamfx-source-mirror", "hfx-mirror", s);
		obs_data_release(s);
		if (!orig || !mir) {
			check("mirror", "mirror source creation", false, "orig=%p mir=%p", (void *)orig, (void *)mir);
		} else {
			obs_source_inc_showing(mir);
			obs_source_inc_active(mir);
			frame_t f;
			if (render_frames(mir, f)) {
				long over = 0;
				double md = max_diff(ref, f, &over, 2);
				check("mirror", "copy = source (pixel by pixel)", over == 0, "max difference %.0f, bytes >2: %ld, copy size %ux%u", md, over,
				      obs_source_get_width(mir), obs_source_get_height(mir));
			}
			obs_source_dec_active(mir);
			obs_source_dec_showing(mir);
		}
		if (mir)
			obs_source_release(mir);
		release_src(orig);
	}

	// --- MIRROR POINT (0.9.2): Source Mirror shows the image from a place in the filter chain ---
	if (section_enabled("mirror")) {
		const char *POINT_ID = "streamfx-filter-mirror-point";
		const std::string RED50 = "{\"Filter.ColorGrade.Gain.Red\":50.0}";
		const std::string GRAY = "{\"Filter.ColorGrade.Correction.Saturation\":0.0}";
		auto make_filter = [](const char *id, const char *name, const std::string &json) {
			obs_data_t *s = obs_data_create_from_json(json.c_str());
			obs_source_t *f = obs_source_create_private(id, name, s);
			obs_data_release(s);
			return f;
		};
		auto make_mirror = [](const char *name, const char *source, const char *point, bool audio, bool is_public) {
			obs_data_t *s = obs_data_create();
			obs_data_set_string(s, "Source.Mirror.Source", source);
			obs_data_set_string(s, "Source.Mirror.Point", point);
			obs_data_set_bool(s, "Source.Mirror.Audio", audio);
			obs_source_t *m = is_public ? obs_source_create("streamfx-source-mirror", name, s, nullptr)
						    : obs_source_create_private("streamfx-source-mirror", name, s);
			obs_data_release(s);
			if (m) {
				obs_source_inc_showing(m);
				obs_source_inc_active(m);
			}
			return m;
		};
		auto drop_mirror = [](obs_source_t *m) {
			if (!m)
				return;
			obs_source_dec_active(m);
			obs_source_dec_showing(m);
			obs_source_remove(m);
			obs_source_release(m);
		};

		// Expected images: after the first filter only, and after both filters.
		frame_t exp_first, exp_full;
		bool have_exp = render_with_filter("streamfx-filter-color-grade", RED50, exp_first) &&
				render_with_filters({{"streamfx-filter-color-grade", RED50}, {"streamfx-filter-color-grade", GRAY}}, exp_full);

		// Source with: red x0.5 -> Mirror Point "hfx-point" -> grayscale.
		obs_source_t *src = make_shape("hfx-point-src", true);
		obs_source_t *f1 = make_filter("streamfx-filter-color-grade", "red", RED50);
		obs_source_t *pt = make_filter(POINT_ID, "hfx-point", "{}");
		obs_source_t *f2 = make_filter("streamfx-filter-color-grade", "gray", GRAY);
		if (!src || !f1 || !pt || !f2 || !have_exp) {
			check("mirror-point", "creating the source, filters and expected images", false, "src=%p red=%p point=%p gray=%p", (void *)src, (void *)f1,
			      (void *)pt, (void *)f2);
		} else {
			obs_source_filter_add(src, f1);
			obs_source_filter_add(src, pt);
			obs_source_filter_add(src, f2);
			frame_t f;
			long over = 0;
			double md;

			// The source itself: the point passes the image on unchanged.
			if (render_frames(src, f)) {
				md = max_diff(exp_full, f, &over, 2);
				check("mirror-point", "source with a point = same chain without it", over == 0, "max difference %.0f, bytes >2: %ld", md, over);
			}

			// Mirror with the point: the image after "red", before "gray".
			obs_source_t *mir = make_mirror("hfx-point-mirror", "hfx-point-src", "hfx-point", false, false);
			if (mir && render_frames(mir, f)) {
				md = max_diff(exp_first, f, &over, 2);
				long over_full = 0;
				max_diff(exp_full, f, &over_full, 3);
				check("mirror-point", "mirror of the point = image at that place", over == 0 && over_full > 1000,
				      "max difference %.0f, bytes >2: %ld; differs from the full chain in %ld bytes; size %ux%u", md, over, over_full,
				      obs_source_get_width(mir), obs_source_get_height(mir));
			}

			// Mirror without a point: as before 0.9.2, the image after all filters.
			obs_source_t *mir0 = make_mirror("hfx-point-mirror0", "hfx-point-src", "", false, false);
			if (mir0 && render_frames(mir0, f)) {
				md = max_diff(exp_full, f, &over, 2);
				check("mirror-point", "mirror without a point = image after all filters", over == 0, "max difference %.0f, bytes >2: %ld", md, over);
			}
			drop_mirror(mir0);

			// Renaming the point: the mirror keeps showing it and saves the new name.
			obs_source_set_name(pt, "hfx-point-renamed");
			if (mir && render_frames(mir, f)) {
				md = max_diff(exp_first, f, &over, 2);
				obs_data_t *saved = obs_save_source(mir);
				obs_data_t *ss = obs_data_get_obj(saved, "settings");
				std::string name = obs_data_get_string(ss, "Source.Mirror.Point");
				obs_data_release(ss);
				obs_data_release(saved);
				check("mirror-point", "renamed point: same image, new name saved", over == 0 && name == "hfx-point-renamed", "bytes >2: %ld, saved name '%s'",
				      over, name.c_str());
			}

			// Disabled point: the mirror shows nothing, the source still renders the full chain.
			obs_source_set_enabled(pt, false);
			if (mir && render_frames(mir, f))
				check("mirror-point", "disabled point: mirror is empty", alpha_sum(f) == 0, "alpha sum %.0f", alpha_sum(f));
			obs_source_set_enabled(pt, true);

			// Deleted point: empty mirror, no crash; a new point with the saved name is found again.
			obs_source_filter_remove(src, pt);
			obs_source_release(pt);
			pt = nullptr;
			if (mir && render_frames(mir, f))
				check("mirror-point", "deleted point: mirror is empty, no crash", alpha_sum(f) == 0, "alpha sum %.0f", alpha_sum(f));
			obs_source_filter_remove(src, f2);
			pt = make_filter(POINT_ID, "hfx-point-renamed", "{}");
			obs_source_filter_add(src, pt);
			obs_source_filter_add(src, f2);
			if (mir && render_frames(mir, f)) {
				md = max_diff(exp_first, f, &over, 2);
				check("mirror-point", "point added again under the same name: found again", over == 0, "max difference %.0f, bytes >2: %ld", md, over);
			}
			drop_mirror(mir);

			// Duplicated source (as when duplicating a scene with copies): its point works on its own.
			obs_source_t *dup = obs_source_duplicate(src, "hfx-point-src-copy", false);
			if (dup) {
				obs_source_inc_showing(dup);
				obs_source_inc_active(dup);
				os_sleep_ms(150);
				obs_source_t *mird = make_mirror("hfx-point-mirror-dup", "hfx-point-src-copy", "hfx-point-renamed", false, false);
				if (mird && render_frames(mird, f)) {
					md = max_diff(exp_first, f, &over, 2);
					check("mirror-point", "duplicated source: mirror of its point", over == 0, "max difference %.0f, bytes >2: %ld", md, over);
				}
				drop_mirror(mird);
				release_src(dup);
			} else {
				check("mirror-point", "duplicated source: mirror of its point", false, "obs_source_duplicate failed");
			}

			for (obs_source_t *x : {f2, pt, f1})
				if (x) {
					obs_source_filter_remove(src, x);
					obs_source_release(x);
				}
			f1 = f2 = pt = nullptr;
		}
		for (obs_source_t *x : {f2, pt, f1})
			if (x)
				obs_source_release(x);
		release_src(src);

		// Delay and one capture per frame: a scene with the source (left half) and its mirror (right
		// half). The source counts frames in red (+4 levels per frame, shader-feedback.effect); the
		// point sits after the counter. Delay 0: both halves equal (the counter ran once per frame).
		// Delay 10: the mirror is 10 frames (40 levels) behind.
		{
			std::string fb = g_shape_path;
			size_t cut = fb.find_last_of("\\/");
			fb = (cut == std::string::npos ? std::string() : fb.substr(0, cut + 1)) + "shader-feedback.effect";
			for (char &c : fb)
				if (c == '\\')
					c = '/';
			for (int delay : {0, 10}) {
				obs_source_t *cnt_src = make_shape("hfx-count-src", true);
				obs_source_t *cnt = make_filter("streamfx-filter-shader", "count",
								"{\"Shader.Shader.File\":\"" + fb + "\",\"Shader.Shader.Technique\":\"Count\"}");
				obs_source_t *cpt = make_filter(POINT_ID, "hfx-count-point", "{\"Filter.MirrorPoint.Delay\":" + std::to_string(delay) + "}");
				obs_source_filter_add(cnt_src, cnt);
				obs_source_filter_add(cnt_src, cpt);
				obs_source_t *cmir = make_mirror("hfx-count-mirror", "hfx-count-src", "hfx-count-point", false, false);
				obs_scene_t *scene = obs_scene_create_private("hfx-count-scene");
				obs_source_t *ssrc = obs_scene_get_source(scene);
				obs_sceneitem_t *i1 = obs_scene_add(scene, cmir); // mirror first: it triggers the capture
				obs_sceneitem_t *i2 = obs_scene_add(scene, cnt_src);
				vec2 half, left, right;
				vec2_set(&half, 0.5f, 0.5f);
				vec2_set(&left, 0.0f, 0.0f);
				vec2_set(&right, 960.0f, 0.0f);
				if (i1 && i2) {
					obs_sceneitem_set_scale(i1, &half);
					obs_sceneitem_set_scale(i2, &half);
					obs_sceneitem_set_pos(i1, &right);
					obs_sceneitem_set_pos(i2, &left);
				}
				obs_source_inc_showing(ssrc);
				obs_source_inc_active(ssrc);
				frame_t f;
				if (i1 && i2 && render_frames(ssrc, f)) {
					int l = f.at(480, 270)[0], r = f.at(1440, 270)[0];
					int lag = (l - r + 256) % 256;
					bool ok = delay == 0 ? (lag == 0) : (std::abs(lag - 4 * delay) <= 2);
					check("mirror-point",
					      delay == 0 ? "delay 0: mirror = source in the same frame (one capture)" : "delay 10 frames: mirror 10 frames behind",
					      ok, "red: source %d, mirror %d, difference %d levels (expected %d)", l, r, lag, 4 * delay);
				} else {
					check("mirror-point", "delay: scene renders", false, "items %p %p", (void *)i1, (void *)i2);
				}
				obs_source_dec_active(ssrc);
				obs_source_dec_showing(ssrc);
				obs_scene_release(scene);
				drop_mirror(cmir);
				obs_source_filter_remove(cnt_src, cpt);
				obs_source_filter_remove(cnt_src, cnt);
				obs_source_release(cpt);
				obs_source_release(cnt);
				release_src(cnt_src);
			}
		}

		// Loop: the source's chain uses its own mirror as an input (Dynamic Mask before the point).
		// libobs cannot see this loop; the point and the mirror must stop it instead of hanging.
		{
			obs_source_t *lsrc = make_shape("hfx-loop-src", true);
			obs_source_t *lmir = make_mirror("hfx-loop-mirror", "hfx-loop-src", "hfx-loop-point", false, true);
			obs_source_t *lmask = make_filter("streamfx-filter-dynamic-mask", "loop-mask",
							  "{\"Filter.DynamicMask.Input\":\"hfx-loop-mirror\",\"Filter.DynamicMask.Channel.Value.Channel.Alpha\":1.0}");
			obs_source_t *lpt = make_filter(POINT_ID, "hfx-loop-point", "{}");
			obs_source_filter_add(lsrc, lmask);
			obs_source_filter_add(lsrc, lpt);
			frame_t f, fs;
			bool r1 = lmir && render_frames(lmir, f);
			bool r2 = render_frames(lsrc, fs);
			check("mirror-point", "loop through the point's own mirror: no hang", r1 && r2, "mirror rendered: %s, source rendered: %s", r1 ? "yes" : "no",
			      r2 ? "yes" : "no");
			obs_source_filter_remove(lsrc, lpt);
			obs_source_filter_remove(lsrc, lmask);
			obs_source_release(lpt);
			obs_source_release(lmask);
			drop_mirror(lmir);
			release_src(lsrc);
		}

		// Sound: the point passes the sound at its place to a mirror with audio on (and a mirror
		// without a point still gets the sound of the source, as before).
		{
			obs_source_t *tone = obs_source_create("hfx-test-tone-av", "hfx-point-tone", nullptr, nullptr);
			obs_source_t *tpt = make_filter(POINT_ID, "hfx-tone-point", "{}");
			obs_source_filter_add(tone, tpt);
			obs_source_t *tmir = make_mirror("hfx-tone-mirror", "hfx-point-tone", "hfx-tone-point", true, false);
			obs_source_t *tmir0 = make_mirror("hfx-tone-mirror0", "hfx-point-tone", "", true, false);
			struct cap_t {
				std::mutex m;
				long frames = 0;
				float peak = 0;
			} cap_src, cap_pt, cap_plain;
			auto cb = [](void *p, obs_source_t *, const struct audio_data *a, bool) {
				auto c = static_cast<cap_t *>(p);
				std::lock_guard<std::mutex> lk(c->m);
				c->frames += a->frames;
				if (a->data[0])
					for (uint32_t i = 0; i < a->frames; i++)
						c->peak = std::max(c->peak, std::abs(reinterpret_cast<const float *>(a->data[0])[i]));
			};
			std::vector<std::pair<obs_source_t *, cap_t *>> caps = {{tone, &cap_src}, {tmir, &cap_pt}, {tmir0, &cap_plain}};
			for (auto &c : caps)
				if (c.first)
					obs_source_add_audio_capture_callback(c.first, cb, c.second);
			g_tone_run = true;
			std::thread th(tone_thread, tone);
			os_sleep_ms(1500);
			g_tone_run = false;
			th.join();
			os_sleep_ms(100);
			for (auto &c : caps)
				if (c.first)
					obs_source_remove_audio_capture_callback(c.first, cb, c.second);
			auto ok = [](cap_t &c) { return c.frames > 24000 && c.peak > 0.3f && c.peak < 0.6f; };
			check("mirror-point", "sound from the point reaches the mirror", tmir && ok(cap_pt),
			      "samples %ld, peak %.3f; the source itself: %ld samples, peak %.3f", cap_pt.frames, cap_pt.peak, cap_src.frames, cap_src.peak);
			check("mirror-point", "mirror without a point: sound of the source as before", tmir0 && ok(cap_plain), "samples %ld, peak %.3f",
			      cap_plain.frames, cap_plain.peak);
			drop_mirror(tmir);
			drop_mirror(tmir0);
			obs_source_filter_remove(tone, tpt);
			obs_source_release(tpt);
			obs_source_remove(tone);
			obs_source_release(tone);
		}
	}

	// --- REACTION and IMPULSE (HolicFX 0.9.3) ---
	// Impulses come through the libobs procedure "holicfx_impuls" (the obs-websocket vendor request
	// calls the same registry). Every case: the image before the impulse and after it has ended equals
	// the bare source (the filter is skipped), and during it the effect is visible.
	if (section_enabled("reaction")) {
		auto send_impulse = [](const char *ch, double strength, long long ms) {
			calldata_t cd;
			calldata_init(&cd);
			calldata_set_string(&cd, "kanal", ch);
			calldata_set_float(&cd, "sila", strength);
			calldata_set_int(&cd, "czas_ms", ms);
			bool called = proc_handler_call(obs_get_proc_handler(), "holicfx_impuls", &cd);
			bool ok = called && calldata_bool(&cd, "ok");
			calldata_free(&cd);
			return ok;
		};
		auto test_file = [](const char *name) {
			std::string p = g_shape_path;
			size_t cut = p.find_last_of("\\/");
			p = (cut == std::string::npos ? std::string() : p.substr(0, cut + 1)) + name;
			for (char &c : p)
				if (c == '\\')
					c = '/';
			return p;
		};
		struct run_t {
			bool ok = false;
			frame_t before, during, during_prev, after;
		};
		// Shape + one filter: 60 frames before, an impulse of 5 s and 40 frames during it, then a
		// 100 ms impulse that replaces it and 60 frames after its end.
		auto impulse_run = [&](const char *filter_id, const std::string &json, const char *channel, double strength) {
			run_t r;
			out("# impulse: %s %s, channel %s, strength %.2f", filter_id, json.c_str(), channel, strength);
			obs_source_t *base = make_shape("hfx-impulse-base", false);
			obs_data_t *s = obs_data_create_from_json(json.c_str());
			obs_source_t *flt = obs_source_create_private(filter_id, "hfx-impulse", s);
			obs_data_release(s);
			if (!base || !flt) {
				out("[ERROR] cannot create the source or %s", filter_id);
				g_errors++;
				if (flt)
					obs_source_release(flt);
				release_src(base);
				return r;
			}
			obs_source_filter_add(base, flt);
			int keep = g_target;
			g_target = 60;
			bool ok = render_frames(base, r.before);
			g_target = 40;
			ok = ok && send_impulse(channel, strength, 5000) && render_frames(base, r.during, &r.during_prev);
			g_target = 60;
			ok = ok && send_impulse(channel, strength, 100) && render_frames(base, r.after);
			g_target = keep;
			obs_source_filter_remove(base, flt);
			obs_source_release(flt);
			release_src(base);
			r.ok = ok;
			return r;
		};
		auto same_as_ref = [&](const frame_t &f, long &over) {
			max_diff(ref, f, &over, 0);
			return over == 0;
		};
		// Only one effect on, the rest off; "Hold" keeps full strength during the check.
		auto reaction_json = [](const char *ch, double amp, double rot, double split, double flash) {
			char b[512];
			snprintf(b, sizeof(b),
				 "{\"Filter.Reaction.Channels\":\"%s\",\"Filter.Reaction.Shake.Amplitude\":%g,\"Filter.Reaction.Shake.Frequency\":3,"
				 "\"Filter.Reaction.Shake.Rotation\":%g,\"Filter.Reaction.Split\":%g,\"Filter.Reaction.Flash.Strength\":%g,\"Filter.Reaction.Curve\":2}",
				 ch, amp, rot, split, flash);
			return std::string(b);
		};
		const char *RID = "streamfx-filter-reaction";

		{
			calldata_t cd;
			calldata_init(&cd);
			calldata_set_string(&cd, "kanal", "");
			bool called = proc_handler_call(obs_get_proc_handler(), "holicfx_impuls", &cd);
			bool refused = called && !calldata_bool(&cd, "ok");
			calldata_free(&cd);
			check("impulse", "procedure holicfx_impuls exists, refuses an empty channel", refused, "called: %s", called ? "yes" : "no");
		}

		// Shake.
		run_t r = impulse_run(RID, reaction_json("hfx-shake", 40, 2, 0, 0), "hfx-shake", 1.0);
		if (r.ok) {
			long ob = 0, oa = 0, od = 0, odp = 0;
			check("reaction", "shake: before the impulse = bare source", same_as_ref(r.before, ob), "differing bytes: %ld", ob);
			max_diff(ref, r.during, &od, 3);
			max_diff(ref, r.during_prev, &odp, 3);
			double as = alpha_sum(r.during) / ref_alpha;
			check("reaction", "shake: during the impulse the image moves", std::max(od, odp) > 1000 && as > 0.97 && as < 1.03,
			      "bytes >3 different: %ld and %ld (frames 30 apart), alpha sum ratio %.4f", od, odp, as);
			check("reaction", "shake: after the impulse = bare source", same_as_ref(r.after, oa), "differing bytes: %ld", oa);
		} else {
			check("reaction", "shake: renders", false, "no image");
		}

		// Color split: red comes from 20 px right, blue from 20 px left.
		r = impulse_run(RID, reaction_json("hfx-split", 0, 0, 20, 0), "hfx-split", 1.0);
		if (r.ok) {
			long ob = 0, oa = 0;
			const uint8_t *p = r.during.at(1270, 540);
			check("reaction", "split 20 px: blue reaches past the right edge, red does not", p[3] > 0 && p[2] > 20 && p[0] == 0,
			      "(1270,540) rgba %d %d %d %d (bare source: alpha %d)", p[0], p[1], p[2], p[3], alpha(ref, 1270, 540));
			p = r.during.at(650, 540);
			check("reaction", "split 20 px: red reaches past the left edge, blue does not", p[3] > 0 && p[0] > 20 && p[2] == 0,
			      "(650,540) rgba %d %d %d %d", p[0], p[1], p[2], p[3]);
			check("reaction", "split: before and after = bare source", same_as_ref(r.before, ob) && same_as_ref(r.after, oa), "differing bytes: %ld before, %ld after",
			      ob, oa);
		} else {
			check("reaction", "split: renders", false, "no image");
		}

		// Flash: white at 100 % over the shape, the transparent background stays transparent.
		r = impulse_run(RID, reaction_json("hfx-flash", 0, 0, 0, 100), "hfx-flash", 1.0);
		if (r.ok) {
			long ob = 0, oa = 0, n = 0;
			double m[3];
			mean_rgb(r.during, m, &n);
			double as = alpha_sum(r.during) / ref_alpha;
			check("reaction", "flash 100 % white: shape white, alpha unchanged", m[0] > 250 && m[1] > 250 && m[2] > 250 && std::abs(as - 1.0) < 0.002,
			      "mean rgb %.1f %.1f %.1f (bare source %.1f %.1f %.1f), alpha sum ratio %.4f", m[0], m[1], m[2], ref_rgb[0], ref_rgb[1], ref_rgb[2], as);
			check("reaction", "flash: before and after = bare source", same_as_ref(r.before, ob) && same_as_ref(r.after, oa), "differing bytes: %ld before, %ld after",
			      ob, oa);
		} else {
			check("reaction", "flash: renders", false, "no image");
		}

		// Strength 0: nothing happens (the filter stays skipped).
		r = impulse_run(RID, reaction_json("hfx-zero", 40, 2, 20, 100), "hfx-zero", 0.0);
		if (r.ok) {
			long od = 0;
			check("reaction", "strength 0: image unchanged during the impulse", same_as_ref(r.during, od), "differing bytes: %ld", od);
		}

		// No impulse on the filter's channel: an impulse on another channel changes nothing.
		r = impulse_run(RID, reaction_json("hfx-mine", 40, 2, 20, 100), "hfx-not-mine", 1.0);
		if (r.ok) {
			long od = 0;
			check("reaction", "impulse on another channel: image unchanged", same_as_ref(r.during, od), "differing bytes: %ld", od);
		}

		// Several instances in one scene: two on channel "hfx-two", one on "hfx-other", one on "*"
		// (and one with a list of channels). One impulse on "hfx-two" flashes the two and the "*" one.
		{
			struct item_t {
				const char *channels;
				float x, y;
				bool expect_flash;
				obs_source_t *src = nullptr, *flt = nullptr;
			};
			std::vector<item_t> items = {{"hfx-two", 0, 0, true}, {"hfx-two", 960, 0, true}, {"hfx-other", 0, 540, false}, {"*", 960, 540, true}};
			obs_scene_t *scene = obs_scene_create_private("hfx-impulse-scene");
			obs_source_t *ssrc = obs_scene_get_source(scene);
			bool made = true;
			for (auto &it : items) {
				it.src = make_shape("hfx-impulse-item", false);
				obs_data_t *s = obs_data_create_from_json(reaction_json(it.channels, 0, 0, 0, 100).c_str());
				it.flt = obs_source_create_private(RID, "hfx-impulse-item-filter", s);
				obs_data_release(s);
				if (!it.src || !it.flt) {
					made = false;
					continue;
				}
				obs_source_filter_add(it.src, it.flt);
				obs_sceneitem_t *si = obs_scene_add(scene, it.src);
				vec2 half, pos;
				vec2_set(&half, 0.5f, 0.5f);
				vec2_set(&pos, it.x, it.y);
				if (si) {
					obs_sceneitem_set_scale(si, &half);
					obs_sceneitem_set_pos(si, &pos);
				} else {
					made = false;
				}
			}
			obs_source_inc_showing(ssrc);
			obs_source_inc_active(ssrc);
			int keep = g_target;
			g_target = 40;
			frame_t f;
			bool ok = made && send_impulse("hfx-two", 1.0, 5000) && render_frames(ssrc, f);
			g_target = keep;
			if (ok) {
				std::string got;
				bool all = true;
				for (auto &it : items) {
					const uint8_t *p = f.at(int(it.x) + 480, int(it.y) + 270);
					bool white = p[0] > 250 && p[1] > 250 && p[2] > 250;
					all = all && (white == it.expect_flash);
					char b[96];
					snprintf(b, sizeof(b), "%s%s: %s", got.empty() ? "" : ", ", it.channels, white ? "flash" : "no flash");
					got += b;
				}
				check("reaction", "4 instances: one impulse flashes both on its channel and the * one", all, "%s", got.c_str());
			} else {
				check("reaction", "4 instances: scene renders", false, "made: %s", made ? "yes" : "no");
			}
			send_impulse("hfx-two", 1.0, 100);
			obs_source_dec_active(ssrc);
			obs_source_dec_showing(ssrc);
			obs_scene_release(scene);
			for (auto &it : items) {
				if (it.flt) {
					if (it.src)
						obs_source_filter_remove(it.src, it.flt);
					obs_source_release(it.flt);
				}
				release_src(it.src);
			}
		}

		// A channel list: "nothing, hfx-list" reacts to hfx-list.
		r = impulse_run(RID, reaction_json("nothing, hfx-list", 0, 0, 0, 100), "hfx-list", 1.0);
		if (r.ok) {
			double m[3];
			mean_rgb(r.during, m);
			check("reaction", "channel list \"nothing, hfx-list\" reacts to hfx-list", m[0] > 250 && m[1] > 250 && m[2] > 250, "mean rgb %.1f %.1f %.1f", m[0], m[1],
			      m[2]);
		}

		// Shader filter: `uniform float Impulse<string kanal="hfx-shader";>;` = strength * (1 - progress).
		std::string sj = "{\"Shader.Shader.File\":\"" + test_file("shader-impulse.effect") + "\",\"Shader.Shader.Technique\":\"Draw\"}";
		for (double strength : {1.0, 0.5}) {
			r = impulse_run("streamfx-filter-shader", sj, "hfx-shader", strength);
			if (!r.ok) {
				check("impulse", "shader value: renders", false, "no image");
				continue;
			}
			int b = r.before.at(960, 540)[0], d = r.during.at(960, 540)[0], a = r.after.at(960, 540)[0];
			// 40 frames at 120 fps after the start of a 5 s impulse: about 0.9 to 0.97 of the strength.
			int lo = int(strength * 255 * 0.80), hi = int(std::min(1.0, strength) * 255) + 1;
			char name[96];
			snprintf(name, sizeof(name), "shader value, strength %.1f: 0 before, %d..%d during, 0 after", strength, lo, hi);
			check("impulse", name, b == 0 && d >= lo && d <= hi && a == 0, "gray before %d, during %d, after %d", b, d, a);
		}

		// Example shader impulse-punch.effect (next to posterize.effect): unchanged without an impulse,
		// zoomed in during a "donate" impulse.
		{
			std::string ex = g_posterize_path;
			size_t cut = ex.find_last_of("\\/");
			ex = (cut == std::string::npos ? std::string() : ex.substr(0, cut + 1)) + "impulse-punch.effect";
			for (char &c : ex)
				if (c == '\\')
					c = '/';
			r = impulse_run("streamfx-filter-shader", "{\"Shader.Shader.File\":\"" + ex + "\",\"Shader.Shader.Technique\":\"Draw\"}", "donate", 1.0);
			if (r.ok) {
				long ob = 0, od = 0, oa = 0;
				int mb = int(max_diff(ref, r.before, &ob, 2));
				max_diff(ref, r.during, &od, 3);
				int ma = int(max_diff(ref, r.after, &oa, 2));
				// Zoomed in: the circle's right edge moves out past x=1260.
				check("impulse", "example impulse-punch: unchanged before and after, zoomed during donate", ob == 0 && oa == 0 && od > 1000 && alpha(r.during, 1275, 540) > 0,
				      "bytes >2 different before %ld (max %d), after %ld (max %d); >3 during %ld, alpha(1275,540) during %d", ob, mb, oa, ma, od, alpha(r.during, 1275, 540));
			} else {
				check("impulse", "example impulse-punch: renders", false, "no image");
			}
		}
	}

	// --- DYNAMIC MASK ---
	if (section_enabled("mask")) {
		obs_source_t *input = make_shape("hfx-mask-input", true);
		frame_t f;
		const std::string K = "\"Filter.DynamicMask.Channel.";
		auto mk = [&](double val_alpha, bool alpha_from_input) {
			std::string j = "{\"Filter.DynamicMask.Input\":\"hfx-mask-input\"," + K + "Value.Channel.Red\":1.0," + K + "Value.Channel.Green\":1.0," + K +
					"Value.Channel.Blue\":1.0," + K + "Value.Channel.Alpha\":" + std::to_string(val_alpha) + "," + K + "Multiplier.Channel.Red\":1.0," + K +
					"Multiplier.Channel.Green\":1.0," + K + "Multiplier.Channel.Blue\":1.0," + K + "Multiplier.Channel.Alpha\":1.0";
			if (alpha_from_input)
				j += "," + K + "Input.Channel.Alpha.Channel.Alpha\":1.0";
			return j + "}";
		};
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(1.0, false), f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("dynamic-mask", "mask 1,1,1,1 without input: image unchanged", over < 200, "max difference %.0f, bytes >3: %ld", md, over);
		}
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(0.5, false), f)) {
			int a = alpha(f, 960, 540);
			check("dynamic-mask", "base alpha 0.5: shape interior has alpha ~128", std::abs(a - 128) <= 4, "alpha(960,540)=%d", a);
		}
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(0.0, false), f))
			check("dynamic-mask", "base alpha 0: shape disappears", alpha(f, 960, 540) == 0, "alpha(960,540)=%d", alpha(f, 960, 540));
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(0.0, true), f))
			check("dynamic-mask", "base 0 + alpha from input alpha: shape returns",
			      std::abs(alpha(f, 960, 540) - 255) <= 2 && alpha(f, 1300, 540) == 0, "alpha(960,540)=%d alpha(1300,540)=%d", alpha(f, 960, 540),
			      alpha(f, 1300, 540));
		release_src(input);
	}


	// --- K4: StreamFX 0.12 settings compatibility (migration on scene load) ---
	if (section_enabled("compat")) {
		g_load_after = true;
		const char *V012 = "\"Version\":51539607918"; // 0.12.0.366 as written by StreamFX 0.12.0b366
		struct pair_t {
			const char *name, *id, *old_fmt, *new_fmt;
			bool differs_from_reference;
		};
		std::string ver = std::string("{") + V012 + ",";
		auto with_version = [&](const char *j) { return ver + std::string(j + 1); }; // insert Version at the start of the JSON object
		std::vector<std::pair<std::string, std::vector<std::string>>> dummy;
		std::string pp = g_posterize_path;
		for (char &c : pp)
			if (c == '\\')
				c = '/';
		std::string shader_json = "{\"Shader.Shader.File\":\"" + pp + "\",\"Shader.Shader.Technique\":\"RGB\"}";
		std::string mask_json = "{\"Filter.DynamicMask.Input\":\"hfx-mask-input\",\"Filter.DynamicMask.Channel.Value.Channel.Alpha\":0.5}";
		obs_source_t *mask_in = make_shape("hfx-mask-input", true);
		struct case_t {
			std::string name, id, a, b;
			bool differs;
		};
		std::vector<case_t> cases = {
			// migrations from earlier versions (old key format => same result as the new format)
			{"blur: old numeric type (Version 0) = new text type", "streamfx-filter-blur", "{\"Filter.Blur.Type\":1,\"Filter.Blur.Size\":16}",
			 with_version("{\"Filter.Blur.Type\":\"gaussian\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}"), true},
			{"blur: old directional (Version 0) = new", "streamfx-filter-blur",
			 "{\"Filter.Blur.Type\":0,\"Filter.Blur.Directional\":true,\"Filter.Blur.Directional.Angle\":45.0,\"Filter.Blur.Size\":16}",
			 with_version("{\"Filter.Blur.Type\":\"box\",\"Filter.Blur.SubType\":\"directional\",\"Filter.Blur.Angle\":45.0,\"Filter.Blur.Size\":16}"), true},
			{"transform: 0.10 keys (Filter.Transform.*) = new", "streamfx-filter-transform",
			 "{\"Version\":42949672960,\"Filter.Transform.Camera\":0,\"Filter.Transform.Rotation.Z\":180.0,\"Filter.Transform.Scale.X\":50.0}",
			 "{\"Camera.Mode\":0,\"Rotation.Z\":180.0,\"Scale.X\":50.0}", true},
			// 0.12 format (with the Version field written by StreamFX) = same as without the field
			{"sdf-effects: format 0.12", "streamfx-filter-sdf-effects",
			 with_version("{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,\"Filter.SDFEffects.Glow.Outer.Color\":4278190335}"),
			 "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,\"Filter.SDFEffects.Glow.Outer.Color\":4278190335}", true},
			{"color-grade: format 0.12", "streamfx-filter-color-grade", with_version("{\"Filter.ColorGrade.Gain.Red\":50.0}"), "{\"Filter.ColorGrade.Gain.Red\":50.0}", true},
			{"transform: format 0.12", "streamfx-filter-transform", with_version("{\"Camera.Mode\":0,\"Rotation.Z\":180.0}"), "{\"Camera.Mode\":0,\"Rotation.Z\":180.0}", true},
			{"shader: format 0.12", "streamfx-filter-shader", with_version(shader_json.c_str()), shader_json, true},
			{"dynamic-mask: format 0.12", "streamfx-filter-dynamic-mask", with_version(mask_json.c_str()), mask_json, true},
		};
		for (auto &p : cases) {
			frame_t fa, fb;
			bool oa = render_with_filter(p.id.c_str(), p.a, fa);
			bool ob = render_with_filter(p.id.c_str(), p.b, fb);
			if (!oa || !ob) {
				check("compat", p.name, false, "no image");
				continue;
			}
			long over = 0, over_ref = 0;
			double md = max_diff(fa, fb, &over, 0);
			max_diff(fa, ref, &over_ref, 3);
			check("compat", p.name, over == 0 && (!p.differs || over_ref > 1000), "difference between formats %.0f (bytes %ld), difference from the unfiltered image: %ld bytes", md, over,
			      over_ref);
		}
		release_src(mask_in);
		g_load_after = false;
	}

	// --- effect files of another version (HolicFX 0.9.4) ---
	// A plugin update with old effect files left behind (or the other way round) used to crash OBS on the
	// first frame: a technique or parameter the code asks for was missing. The parent copies the data
	// folder, removes the SDF technique "CoarseFirst" and the blur parameter "pTapScale" from the copy and
	// runs this program on it again (a crash there cannot take the other checks down with it).
	if (g_mismatch_child) {
		frame_t f;
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":64,\"Filter.SDFEffects.Glow.Outer.Alpha\":100}", f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 1);
			check("mismatch", "sdf with an old effect file: source unchanged", md <= 1, "max diff %.0f, bytes over 1: %ld", md, over);
		} else {
			check("mismatch", "sdf with an old effect file: source unchanged", false, "no image");
		}
		for (const char *js : {"{\"Filter.Blur.Type\":\"box\",\"Filter.Blur.SubType\":\"rotational\",\"Filter.Blur.Size\":16}",
				       "{\"Filter.Blur.Type\":\"box\",\"Filter.Blur.SubType\":\"zoom\",\"Filter.Blur.Size\":16}",
				       "{\"Filter.Blur.Type\":\"gaussian\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}"}) {
			if (render_with_filter("streamfx-filter-blur", js, f)) {
				long over = 0;
				double md = max_diff(ref, f, &over, 1);
				check("mismatch", std::string("blur with an old effect file: source unchanged ") + js, md <= 1, "max diff %.0f, bytes over 1: %ld", md, over);
			} else {
				check("mismatch", std::string("blur with an old effect file: source unchanged ") + js, false, "no image");
			}
		}
		check("mismatch", "the mismatch is reported in the log", g_mismatch_logs >= 2, "log lines: %d", g_mismatch_logs);
	} else if (section_enabled("mismatch")) {
		namespace fs = std::filesystem;
		char tmp_dir[MAX_PATH] = "";
		GetTempPathA(MAX_PATH, tmp_dir);
		fs::path tmp = fs::path(tmp_dir) / ("holicfx-mismatch-" + std::to_string(GetCurrentProcessId()));
		std::error_code ec;
		fs::remove_all(tmp, ec);
		fs::create_directories(tmp, ec);
		fs::copy(fs::path(argv[2]), tmp / "data", fs::copy_options::recursive, ec);
		auto replace_in = [](fs::path const &file, std::string const &from, std::string const &to) {
			std::ifstream in(file, std::ios::binary);
			std::stringstream ss;
			ss << in.rdbuf();
			in.close();
			std::string text = ss.str();
			int count = 0;
			for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
				text.replace(at, from.size(), to);
				count++;
			}
			std::ofstream(file, std::ios::binary) << text;
			return count;
		};
		int r_sdf = replace_in(tmp / "data" / "effects" / "sdf" / "sdf-producer.effect", "technique CoarseFirst", "technique CoarseFirstOld");
		int r_blur = replace_in(tmp / "data" / "effects" / "blur" / "kernel.effect", "pTapScale", "pTapScaleOld");

		char exe[MAX_PATH] = "";
		GetModuleFileNameA(nullptr, exe, MAX_PATH);
		fs::path report = tmp / "report.txt";
		std::string cmd = std::string("\"") + exe + "\" \"" + argv[1] + "\" \"" + (tmp / "data").string() + "\" \"" + argv[3] + "\" \"" + argv[4] + "\" \"" +
				  argv[5] + "\" \"" + report.string() + "\"";
		out("# mismatch: child run on %s (replaced: sdf %d, blur %d)", (tmp / "data").string().c_str(), r_sdf, r_blur);
		SetEnvironmentVariableA("HOLICFX_MISMATCH", "1");
		STARTUPINFOA si = {};
		si.cb = sizeof(si);
		PROCESS_INFORMATION pi = {};
		DWORD code = DWORD(-1);
		if (CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
			WaitForSingleObject(pi.hProcess, 10 * 60 * 1000);
			GetExitCodeProcess(pi.hProcess, &code);
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
		}
		SetEnvironmentVariableA("HOLICFX_MISMATCH", nullptr);
		std::ifstream lines(report);
		for (std::string line; std::getline(lines, line);) {
			if (line.rfind("PASS", 0) == 0 || line.rfind("FAIL", 0) == 0 || line.rfind("[CRASH]", 0) == 0 || line.rfind("[EXPECTED]", 0) == 0 ||
			    line.rfind("[ERROR]", 0) == 0 || line.rfind("==", 0) == 0) {
				out("#   child: %s", line.c_str());
			}
		}
		lines.close();
		check("mismatch", "effect files of another version: no crash, filters skipped", r_sdf > 0 && r_blur > 0 && code == 0,
		      "child exit code %ld (0 = its checks PASS, no other log errors; a crash gives 0xC0000005)", long(code));
		fs::remove_all(tmp, ec);
	}

	// --- shutdown ---
	obs_remove_main_render_callback(draw_cb, nullptr);
	os_sleep_ms(200);
	obs_enter_graphics();
	gs_texrender_destroy(g_tr);
	gs_stagesurface_destroy(g_stage);
	obs_leave_graphics();
	obs_wait_for_destroy_queue();
	obs_shutdown();
	out("== Checks PASS: %d, FAIL: %d, libobs log errors: %d", g_pass, g_fail, g_errors);
	if (g_report)
		fclose(g_report);
	return (g_fail == 0 && g_errors == 0) ? 0 : 1;
}
