// HolicFX: weryfikacja poprawnosci filtrow bez okna OBS (K3).
//
// Dla kazdego z 7 komponentow: tworzy instancje, renderuje >= 300 klatek (Direct3D 11),
// wczytuje wynik z GPU (readback) i sprawdza obiektywna ceche obrazu, nie samo "nie
// crashuje". Tlo testowe: zrodlo Shader z test/ksztalt.effect (kolo, srodek 960x540,
// promien 300 px; prostokat 200..700 x 700..950; szachownica 32 px; reszta przezroczysta).
//
// Uzycie: holicfx-weryfikacja <holicfx.dll> <dane holicfx> <libobs/data/> <ksztalt.effect> <posterize.effect> [raport.txt]
// Wyjscie: kod 0 = wszystkie sprawdzenia PASS i 0 bledow w logu libobs.
// Zmienna HOLICFX_KLATKI (domyslnie 300) zmienia liczbe klatek na przypadek.
#include <obs.h>
#include <obs-module.h>
#include <graphics/graphics.h>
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
#include <functional>
#include <mutex>
#include <string>
#include <vector>

static const int W = 1920, H = 1080;
static int g_errors = 0, g_fail = 0, g_pass = 0;
static FILE *g_report = nullptr;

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
	if (lvl <= LOG_ERROR)
		g_errors++;
	out("[%s] %s", lvl <= LOG_ERROR ? "BLAD" : "UWAGA", buf);
}

// ---------- renderowanie i readback na watku grafiki ----------
struct frame_t {
	std::vector<uint8_t> px; // RGBA, W*H*4
	bool valid() const { return px.size() == size_t(W) * H * 4; }
	const uint8_t *at(int x, int y) const { return &px[(size_t(y) * W + x) * 4]; }
};

static bool g_load_after = false; // true: po utworzeniu wywolaj obs_source_load (jak OBS przy wczytywaniu sceny => migracja ustawien)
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

// Renderuje zrodlo `src` przez g_target klatek, zwraca ostatnia klatke (i klatke 30 wczesniej).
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
		out("[BLAD] render nie zakonczyl sie (klatek %d)", g_count);
		g_errors++;
		return false;
	}
	last = g_last;
	if (prev)
		*prev = g_prev;
	return true;
}

// ---------- tworzenie zrodel ----------
static std::string g_shape_path, g_posterize_path, g_sekcje;
static bool sekcja(const char *n)
{
	return g_sekcje.empty() || g_sekcje.find(n) != std::string::npos;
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
		// libobs: tick watku grafiki przechodzi po source->filters bez blokady, gdy zrodlo zmienia stan
		// showing/active. Dodanie filtra w tym oknie ma wyscig (obs_source_video_tick, obs-source.c:1430),
		// wiec czekamy, az stan sie ustali (to cecha libobs, nie wtyczki).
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

// Szkielet przypadku: zrodlo-ksztalt + filtr z JSON-em ustawien -> klatka wynikowa.
static bool render_with_filter(const char *filter_id, const std::string &json, frame_t &out_frame, frame_t *prev = nullptr)
{
	out("# render: %s %s", filter_id, json.c_str());
	obs_source_t *base = make_shape("hfx-baza", false);
	if (!base)
		return false;
	obs_data_t *s = obs_data_create_from_json(json.c_str());
	obs_source_t *flt = obs_source_create_private(filter_id, filter_id, s);
	obs_data_release(s);
	if (!flt) {
		out("[BLAD] nie da sie utworzyc filtra %s", filter_id);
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

// ---------- miary obrazu ----------
static int alpha(const frame_t &f, int x, int y)
{
	return f.at(x, y)[3];
}

// Szerokosc przejscia krawedzi kola na wierszu 540 (piksele z alfa 10..245).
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

// Zasieg alfy > thr za prawa krawedzia kola (x=1260) na wierszu 540.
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

// Srednia |gradient poziomy| kanalu R wewnatrz kola (szachownica).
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

static double alpha_sum(const frame_t &f)
{
	double s = 0;
	for (size_t i = 3; i < f.px.size(); i += 4)
		s += f.px[i];
	return s;
}

// Srednie kanalow RGB po pikselach nieprzezroczystych (alfa >= 250).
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

// Obwiednia pikseli z alfa > thr spelniajacych predykat.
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

// ---------- rejestr wynikow ----------
static void check(const char *komponent, const std::string &nazwa, bool ok, const char *fmt, ...)
{
	char buf[1024];
	va_list a;
	va_start(a, fmt);
	vsnprintf(buf, sizeof(buf), fmt, a);
	va_end(a);
	(ok ? g_pass : g_fail)++;
	out("%s | %-12s | %-52s | %s", ok ? "PASS" : "FAIL", komponent, nazwa.c_str(), buf);
}


// Przy awarii wypisuje kod, adres i stos jako modul+offset (rozwiazanie przez pdb zbudowanego dll).
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep)
{
	char buf[4096];
	int n = snprintf(buf, sizeof(buf), "\n[AWARIA] kod 0x%08lX adres %p", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
	if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
		n += snprintf(buf + n, sizeof(buf) - n, " (%s adresu %p)", ep->ExceptionRecord->ExceptionInformation[0] ? "zapis" : "odczyt",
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
		printf("uzycie: holicfx-weryfikacja <holicfx.dll> <dane holicfx> <libobs/data/> <ksztalt.effect> <posterize.effect> [raport.txt]\n");
		return 2;
	}
	g_shape_path = argv[4];
	g_posterize_path = argv[5];
	if (argc >= 7)
		g_report = fopen(argv[6], "w");
	if (const char *e = getenv("HOLICFX_SEKCJE"))
		g_sekcje = e; // np. "sdf,blur" (puste = wszystkie)
	if (const char *e = getenv("HOLICFX_KLATKI"))
		g_target = std::max(60, atoi(e));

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

	out("# HolicFX weryfikacja filtrow, klatek na przypadek: %d, rozdzielczosc %dx%d", g_target, W, H);

	// --- odniesienie: samo zrodlo ---
	frame_t ref, ref_prev;
	{
		obs_source_t *base = make_shape("hfx-ref", false);
		if (!base || !render_frames(base, ref, &ref_prev)) {
			out("[BLAD] brak obrazu odniesienia");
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
	check("odniesienie", "obraz stabilny (klatka N vs N-30)", ref_over == 0, "roznych bajtow: %ld", ref_over);
	check("odniesienie", "kolo na pozycji (srodek, poza, krawedz)", alpha(ref, 960, 540) == 255 && alpha(ref, 1300, 540) == 0 && ref_edge <= 3,
	      "alfa(960,540)=%d alfa(1300,540)=%d szer.krawedzi=%d", alpha(ref, 960, 540), alpha(ref, 1300, 540), ref_edge);

	// --- BLUR ---
	if (sekcja("blur")) {
		const char *types[] = {"box", "box_linear", "gaussian", "gaussian_linear"};
		int widths[3] = {0, 0, 0};
		for (const char *t : types) {
			frame_t f;
			std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}";
			if (!render_with_filter("streamfx-filter-blur", js, f)) {
				check("blur", std::string(t) + " 16px renderuje", false, "brak obrazu");
				continue;
			}
			int ew = edge_width(f);
			double g = interior_gradient(f);
			double as = alpha_sum(f) / ref_alpha;
			// gaussian_linear rozmywa slabiej niz gaussian przy tym samym rozmiarze (inne jadro, zachowanie z upstreamu): prog 0.8
			double thr = std::string(t) == "gaussian_linear" ? 0.8 : 0.6;
			check("blur", std::string(t) + " 16px: krawedz szersza, gradient mniejszy", ew >= 8 && g < thr * ref_grad,
			      "szer.krawedzi %d (ref %d), gradient %.3f (ref %.3f)", ew, ref_edge, g, ref_grad);
			check("blur", std::string(t) + " 16px: zachowuje sume alfa +-3%", as > 0.97 && as < 1.03, "stosunek %.4f", as);
		}
		int sizes[3] = {4, 16, 32};
		for (const char *t : {"gaussian", "gaussian_linear", "box"}) {
			for (int i = 0; i < 3; i++) {
				frame_t f;
				std::string js = std::string("{\"Filter.Blur.Type\":\"") + t + "\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":" + std::to_string(sizes[i]) + "}";
				widths[i] = render_with_filter("streamfx-filter-blur", js, f) ? edge_width(f) : -1;
			}
			check("blur", std::string(t) + ": szerokosc krawedzi rosnie z rozmiarem 4<16<32", widths[0] < widths[1] && widths[1] < widths[2], "4px:%d 16px:%d 32px:%d",
			      widths[0], widths[1], widths[2]);
		}
		frame_t f;
		if (render_with_filter("streamfx-filter-blur", "{\"Filter.Blur.Type\":\"dual_filtering\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":4}", f)) {
			int ew = edge_width(f);
			check("blur", "dual_filtering 4 poz.: krawedz szersza, gradient mniejszy", ew >= 6 && interior_gradient(f) < 0.8 * ref_grad,
			      "szer.krawedzi %d, gradient %.3f", ew, interior_gradient(f));
		}
	}

	// --- SDF EFFECTS ---
	if (sekcja("sdf")) {
		frame_t f;
		// glow zewnetrzny, czerwony 0xFF0000FF (ABGR)
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,\"Filter.SDFEffects.Glow.Outer.Sharpness\":0,"
				       "\"Filter.SDFEffects.Glow.Outer.Color\":4278190335,\"Filter.SDFEffects.Glow.Outer.Alpha\":100}",
				       f)) {
			const uint8_t *p = f.at(1263, 540);
			int ext = extent_beyond(f, 5);
			check("sdf-effects", "glow: piksel tuz za krawedzia ma kolor glow (czerwony)", p[3] > 20 && p[0] > 2 * (p[1] + p[2]) && p[0] >= 40,
			      "RGBA(1263,540)=%d,%d,%d,%d", p[0], p[1], p[2], p[3]);
			check("sdf-effects", "glow: zasieg ~ szerokosci 16 px (12..20)", ext >= 12 && ext <= 20, "zasieg %d px", ext);
			check("sdf-effects", "glow: daleko za zasiegiem brak koloru", alpha(f, 1300, 540) == 0, "alfa(1300,540)=%d", alpha(f, 1300, 540));
			check("sdf-effects", "glow: wnetrze ksztaltu nietkniete", std::abs(alpha(f, 960, 540) - 255) <= 1, "alfa(960,540)=%d", alpha(f, 960, 540));
		}
		// obrys bialy
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Outline\":true,\"Filter.SDFEffects.Outline.Width\":16,\"Filter.SDFEffects.Outline.Color\":4294967295}", f)) {
			int ext = extent_beyond(f, 200);
			// obrys jest wysrodkowany na krawedzi (shader: |dist - offset| / width), wiec na zewnatrz siega ~width/2
			const uint8_t *p = f.at(1264, 540);
			check("sdf-effects", "obrys: bialy, na zewnatrz ~width/2 = 8 px (6..10)", ext >= 6 && ext <= 10 && p[0] > 240 && p[1] > 240 && p[2] > 240,
			      "zasieg(alfa>200)=%d, RGBA w polowie=%d,%d,%d,%d", ext, p[0], p[1], p[2], p[3]);
		}
		// cien zewnetrzny czarny
		if (render_with_filter("streamfx-filter-sdf-effects",
				       "{\"Filter.SDFEffects.Shadow.Outer\":true,\"Filter.SDFEffects.Shadow.Outer.Range.Maximum\":16,\"Filter.SDFEffects.Shadow.Outer.Color\":4278190080}",
				       f)) {
			int ext = extent_beyond(f, 5);
			const uint8_t *p = f.at(1263, 540);
			check("sdf-effects", "cien: ciemny piksel za krawedzia, zasieg 10..20 px", p[3] > 20 && p[0] < 20 && p[1] < 20 && p[2] < 20 && ext >= 10 && ext <= 20,
			      "RGBA(1263,540)=%d,%d,%d,%d zasieg %d", p[0], p[1], p[2], p[3], ext);
		}
	}

	// --- COLOR GRADE ---
	if (sekcja("color")) {
		frame_t f;
		double m[3];
		long n = 0;
		if (render_with_filter("streamfx-filter-color-grade", "{\"Filter.ColorGrade.Gain.Red\":50.0}", f)) {
			mean_rgb(f, m, &n);
			double r = m[0] / ref_rgb[0], g = m[1] / ref_rgb[1], b = m[2] / ref_rgb[2];
			check("color-grade", "gain czerwony 50%: R x0.5, G i B bez zmian", std::abs(r - 0.5) < 0.04 && std::abs(g - 1) < 0.03 && std::abs(b - 1) < 0.03,
			      "stosunki R %.3f G %.3f B %.3f (px %ld/%ld)", r, g, b, n, ref_n);
		}
		if (render_with_filter("streamfx-filter-color-grade", "{\"Filter.ColorGrade.Correction.Saturation\":0.0}", f)) {
			int worst = 0;
			for (int y = 440; y < 640; y += 7)
				for (int x = 860; x < 1060; x += 7) {
					const uint8_t *p = f.at(x, y);
					worst = std::max({worst, std::abs(p[0] - p[1]), std::abs(p[1] - p[2])});
				}
			check("color-grade", "saturacja 0%: obraz szary (R=G=B)", worst <= 3, "najwieksza roznica kanalow %d", worst);
		}
		if (render_with_filter("streamfx-filter-color-grade", "{\"Filter.ColorGrade.Offset.All\":20.0}", f)) {
			mean_rgb(f, m, &n);
			bool up = m[0] > ref_rgb[0] + 20 && m[1] > ref_rgb[1] + 20 && m[2] > ref_rgb[2] + 20;
			check("color-grade", "offset +20%: wszystkie kanaly jasniejsze", up, "srednie R %.1f->%.1f G %.1f->%.1f B %.1f->%.1f", ref_rgb[0], m[0], ref_rgb[1],
			      m[1], ref_rgb[2], m[2]);
		}
		if (render_with_filter("streamfx-filter-color-grade", "{}", f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("color-grade", "ustawienia domyslne: obraz bez zmian", over == 0, "maks. roznica %.0f, bajtow >3: %ld", md, over);
		}
	}

	// --- TRANSFORM (3D): tryb ortograficzny ---
	if (sekcja("transform")) {
		frame_t f;
		// obrot o 180 st. wokol osi Z: kolo zostaje, prostokat trafia na (1470,255)
		if (render_with_filter("streamfx-filter-transform", "{\"Camera.Mode\":0,\"Rotation.Z\":180.0}", f)) {
			auto not_circle = [](int x, int y) { return std::hypot(x - 960.0, y - 540.0) > 320.0; };
			bbox_t b = bbox(f, 128, not_circle);
			int w = b.x1 - b.x0 + 1, h = b.y1 - b.y0 + 1;
			int cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2;
			check("transform", "obrot Z 180: prostokat 500x250 w (1470,255)",
			      b.n > 0 && std::abs(w - 501) <= 4 && std::abs(h - 251) <= 4 && std::abs(cx - 1470) <= 4 && std::abs(cy - 255) <= 4,
			      "obwiednia %dx%d srodek (%d,%d) px=%ld", w, h, cx, cy, b.n);
			check("transform", "obrot Z 180: stare miejsce prostokata puste", alpha(f, 450, 825) == 0, "alfa(450,825)=%d", alpha(f, 450, 825));
		}
		if (render_with_filter("streamfx-filter-transform", "{\"Camera.Mode\":0,\"Scale.X\":50.0,\"Scale.Y\":50.0}", f)) {
			int ext_r = 0;
			for (int x = 960; x < W; x++)
				if (alpha(f, x, 540) > 128)
					ext_r = x - 960;
				else
					break;
			check("transform", "skala 50%: promien kola 300 -> 150 px", std::abs(ext_r - 150) <= 3, "promien %d px", ext_r);
		}
		if (render_with_filter("streamfx-filter-transform", "{}", f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("transform", "ustawienia domyslne (corner pin): obraz bez zmian", over < 200, "maks. roznica %.0f, bajtow >3: %ld", md, over);
		}
	}

	// --- SHADER (filtr z data/examples/shaders) ---
	if (sekcja("shader")) {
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
			check("shader", "posterize (poziomy=1): kanaly tylko 0 lub 255", tot > 1000 && bad == 0,
			      "pikseli %ld, kanalow posrednich %ld, srednie %.0f/%.0f/%.0f", tot, bad, m[0], m[1], m[2]);
			check("shader", "posterize: ksztalt zachowany (alfa jak w odniesieniu)", std::abs(alpha_sum(f) / ref_alpha - 1) < 0.01, "stosunek alfa %.4f",
			      alpha_sum(f) / ref_alpha);
		}
	}

	// --- MIRROR ---
	if (sekcja("mirror")) {
		obs_source_t *orig = make_shape("hfx-oryginal", true);
		obs_data_t *s = obs_data_create();
		obs_data_set_string(s, "Source.Mirror.Source", "hfx-oryginal");
		obs_source_t *mir = obs_source_create_private("streamfx-source-mirror", "hfx-lustro", s);
		obs_data_release(s);
		if (!orig || !mir) {
			check("mirror", "utworzenie zrodla lustra", false, "orig=%p mir=%p", (void *)orig, (void *)mir);
		} else {
			obs_source_inc_showing(mir);
			obs_source_inc_active(mir);
			frame_t f;
			if (render_frames(mir, f)) {
				long over = 0;
				double md = max_diff(ref, f, &over, 2);
				check("mirror", "kopia = zrodlo (piksel po pikselu)", over == 0, "maks. roznica %.0f, bajtow >2: %ld, rozmiar kopii %ux%u", md, over,
				      obs_source_get_width(mir), obs_source_get_height(mir));
			}
			obs_source_dec_active(mir);
			obs_source_dec_showing(mir);
		}
		if (mir)
			obs_source_release(mir);
		release_src(orig);
	}

	// --- DYNAMIC MASK ---
	if (sekcja("mask")) {
		obs_source_t *input = make_shape("hfx-maska-wejscie", true);
		frame_t f;
		const std::string K = "\"Filter.DynamicMask.Channel.";
		auto mk = [&](double val_alpha, bool alpha_from_input) {
			std::string j = "{\"Filter.DynamicMask.Input\":\"hfx-maska-wejscie\"," + K + "Value.Channel.Red\":1.0," + K + "Value.Channel.Green\":1.0," + K +
					"Value.Channel.Blue\":1.0," + K + "Value.Channel.Alpha\":" + std::to_string(val_alpha) + "," + K + "Multiplier.Channel.Red\":1.0," + K +
					"Multiplier.Channel.Green\":1.0," + K + "Multiplier.Channel.Blue\":1.0," + K + "Multiplier.Channel.Alpha\":1.0";
			if (alpha_from_input)
				j += "," + K + "Input.Channel.Alpha.Channel.Alpha\":1.0";
			return j + "}";
		};
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(1.0, false), f)) {
			long over = 0;
			double md = max_diff(ref, f, &over, 3);
			check("dynamic-mask", "maska 1,1,1,1 bez wejscia: obraz bez zmian", over < 200, "maks. roznica %.0f, bajtow >3: %ld", md, over);
		}
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(0.5, false), f)) {
			int a = alpha(f, 960, 540);
			check("dynamic-mask", "baza alfa 0.5: wnetrze ksztaltu ma alfa ~128", std::abs(a - 128) <= 4, "alfa(960,540)=%d", a);
		}
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(0.0, false), f))
			check("dynamic-mask", "baza alfa 0: ksztalt znika", alpha(f, 960, 540) == 0, "alfa(960,540)=%d", alpha(f, 960, 540));
		if (render_with_filter("streamfx-filter-dynamic-mask", mk(0.0, true), f))
			check("dynamic-mask", "baza 0 + alfa z alfy wejscia: ksztalt wraca",
			      std::abs(alpha(f, 960, 540) - 255) <= 2 && alpha(f, 1300, 540) == 0, "alfa(960,540)=%d alfa(1300,540)=%d", alpha(f, 960, 540),
			      alpha(f, 1300, 540));
		release_src(input);
	}


	// --- K4: zgodnosc ustawien StreamFX 0.12 (migracja przy wczytaniu sceny) ---
	if (sekcja("zgodnosc")) {
		g_load_after = true;
		const char *V012 = "\"Version\":51539607918"; // 0.12.0.366 jak zapisuje StreamFX 0.12.0b366
		struct par_t {
			const char *nazwa, *id, *stare, *nowe;
			bool rozni_sie_od_odniesienia;
		};
		std::string ver = std::string("{") + V012 + ",";
		auto z_wersja = [&](const char *j) { return ver + std::string(j + 1); }; // wstaw Version na poczatek obiektu JSON
		std::vector<std::pair<std::string, std::vector<std::string>>> dummy;
		std::string pp = g_posterize_path;
		for (char &c : pp)
			if (c == '\\')
				c = '/';
		std::string shader_json = "{\"Shader.Shader.File\":\"" + pp + "\",\"Shader.Shader.Technique\":\"RGB\"}";
		std::string mask_json = "{\"Filter.DynamicMask.Input\":\"hfx-maska-wejscie\",\"Filter.DynamicMask.Channel.Value.Channel.Alpha\":0.5}";
		obs_source_t *mask_in = make_shape("hfx-maska-wejscie", true);
		struct przyp_t {
			std::string nazwa, id, a, b;
			bool rozni;
		};
		std::vector<przyp_t> pr = {
			// migracje z poprzednich wersji (stary format kluczy => to samo co nowy format)
			{"blur: stary typ liczbowy (Version 0) = nowy tekstowy", "streamfx-filter-blur", "{\"Filter.Blur.Type\":1,\"Filter.Blur.Size\":16}",
			 "{\"Filter.Blur.Type\":\"gaussian\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}", true},
			{"blur: stary kierunkowy (Version 0) = nowy", "streamfx-filter-blur",
			 "{\"Filter.Blur.Type\":0,\"Filter.Blur.Directional\":true,\"Filter.Blur.Directional.Angle\":45.0,\"Filter.Blur.Size\":16}",
			 "{\"Filter.Blur.Type\":\"box\",\"Filter.Blur.SubType\":\"directional\",\"Filter.Blur.Angle\":45.0,\"Filter.Blur.Size\":16}", true},
			{"transform: klucze 0.10 (Filter.Transform.*) = nowe", "streamfx-filter-transform",
			 "{\"Version\":42949672960,\"Filter.Transform.Camera\":0,\"Filter.Transform.Rotation.Z\":180.0,\"Filter.Transform.Scale.X\":50.0}",
			 "{\"Camera.Mode\":0,\"Rotation.Z\":180.0,\"Scale.X\":50.0}", true},
			// format 0.12 (z polem Version zapisywanym przez StreamFX) = to samo co bez pola
			{"blur: format 0.12 (Version 0.12.0.366)", "streamfx-filter-blur",
			 z_wersja("{\"Filter.Blur.Type\":\"gaussian\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}"),
			 "{\"Filter.Blur.Type\":\"gaussian\",\"Filter.Blur.SubType\":\"area\",\"Filter.Blur.Size\":16}", true},
			{"sdf-effects: format 0.12", "streamfx-filter-sdf-effects",
			 z_wersja("{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,\"Filter.SDFEffects.Glow.Outer.Color\":4278190335}"),
			 "{\"Filter.SDFEffects.Glow.Outer\":true,\"Filter.SDFEffects.Glow.Outer.Width\":16,\"Filter.SDFEffects.Glow.Outer.Color\":4278190335}", true},
			{"color-grade: format 0.12", "streamfx-filter-color-grade", z_wersja("{\"Filter.ColorGrade.Gain.Red\":50.0}"), "{\"Filter.ColorGrade.Gain.Red\":50.0}", true},
			{"transform: format 0.12", "streamfx-filter-transform", z_wersja("{\"Camera.Mode\":0,\"Rotation.Z\":180.0}"), "{\"Camera.Mode\":0,\"Rotation.Z\":180.0}", true},
			{"shader: format 0.12", "streamfx-filter-shader", z_wersja(shader_json.c_str()), shader_json, true},
			{"dynamic-mask: format 0.12", "streamfx-filter-dynamic-mask", z_wersja(mask_json.c_str()), mask_json, true},
		};
		for (auto &p : pr) {
			frame_t fa, fb;
			bool oa = render_with_filter(p.id.c_str(), p.a, fa);
			bool ob = render_with_filter(p.id.c_str(), p.b, fb);
			if (!oa || !ob) {
				check("zgodnosc", p.nazwa, false, "brak obrazu");
				continue;
			}
			long over = 0, over_ref = 0;
			double md = max_diff(fa, fb, &over, 0);
			max_diff(fa, ref, &over_ref, 3);
			check("zgodnosc", p.nazwa, over == 0 && (!p.rozni || over_ref > 1000), "roznica miedzy formatami %.0f (bajtow %ld), roznica od obrazu bez filtra: %ld bajtow", md, over,
			      over_ref);
		}
		release_src(mask_in);
		g_load_after = false;
	}

	// --- zakonczenie ---
	obs_remove_main_render_callback(draw_cb, nullptr);
	os_sleep_ms(200);
	obs_enter_graphics();
	gs_texrender_destroy(g_tr);
	gs_stagesurface_destroy(g_stage);
	obs_leave_graphics();
	obs_wait_for_destroy_queue();
	obs_shutdown();
	out("== Sprawdzen PASS: %d, FAIL: %d, bledy w logu libobs: %d", g_pass, g_fail, g_errors);
	if (g_report)
		fclose(g_report);
	return (g_fail == 0 && g_errors == 0) ? 0 : 1;
}
