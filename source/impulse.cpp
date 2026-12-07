// HolicFX - Impulse: stream events (donate, raid, sub...) trigger effects from outside OBS.
// Copyright (C) 2026 opeeh
// Licensed under the GNU General Public License, version 2 or later.

#include "impulse.hpp"
#include "common.hpp"
#include "plugin.hpp"
#include "util/util-logging.hpp"

#include "warning-disable.hpp"
#include <atomic>
#include <cctype>
#include <map>
#include <mutex>
#include <callback/calldata.h>
#include <callback/proc.h>
#include <obs.h>
#include <util/platform.h>
#include "warning-enable.hpp"

#define ST_PREFIX "<impulse> "
#define D_LOG_ERROR(...) P_LOG_ERROR(ST_PREFIX __VA_ARGS__)
#define D_LOG_WARNING(...) P_LOG_WARN(ST_PREFIX __VA_ARGS__)
#define D_LOG_INFO(...) P_LOG_INFO(ST_PREFIX __VA_ARGS__)

using namespace streamfx;

namespace {
	constexpr size_t      MAX_CHANNEL_LENGTH = 64;
	constexpr const char* VENDOR_NAME        = "holicfx";
	constexpr const char* VENDOR_REQUEST     = "impuls";
	constexpr const char* PROC_NAME          = "holicfx_impuls";
	constexpr const char* PROC_DECL          = "void holicfx_impuls(in string kanal, in float sila, in int czas_ms, out bool ok)";

	std::mutex                                            g_lock;
	std::map<std::string, impulse::state, std::less<>>    g_channels;
	uint64_t                                              g_serial = 0;
	std::atomic<bool>                                     g_alive{false};
	std::atomic<bool>                                     g_vendor_registered{false};

	double clamp_strength(double v)
	{
		if (!std::isfinite(v))
			return impulse::DEFAULT_STRENGTH;
		return std::clamp(v, impulse::MIN_STRENGTH, impulse::MAX_STRENGTH);
	}

	int64_t clamp_duration(int64_t v)
	{
		return std::clamp<int64_t>(v, impulse::MIN_DURATION_MS, impulse::MAX_DURATION_MS);
	}

	// --- libobs proc handler: holicfx_impuls ---
	void proc_impuls(void*, calldata_t* cd)
	{
		if (!g_alive.load())
			return;
		const char* channel  = calldata_string(cd, "kanal");
		double      strength = impulse::DEFAULT_STRENGTH;
		long long   duration = impulse::DEFAULT_DURATION_MS;
		calldata_get_float(cd, "sila", &strength);
		calldata_get_int(cd, "czas_ms", &duration);
		bool ok = impulse::trigger(channel ? channel : "", strength, static_cast<int64_t>(duration));
		calldata_set_bool(cd, "ok", ok);
	}

	// --- obs-websocket vendor API (same protocol as obs-websocket's lib/obs-websocket-api.h) ---
	// The API is a set of procedures on a proc handler that obs-websocket publishes through the global
	// proc handler. Nothing is linked: if obs-websocket is missing, the first call simply fails.
	typedef void (*ws_request_callback_t)(obs_data_t* request_data, obs_data_t* response_data, void* priv_data);
	struct ws_request_callback {
		ws_request_callback_t callback;
		void*                 priv_data;
	};

	proc_handler_t* websocket_proc_handler()
	{
		proc_handler_t* global = obs_get_proc_handler();
		if (!global)
			return nullptr;
		calldata_t cd;
		calldata_init(&cd);
		proc_handler_t* ph = nullptr;
		if (proc_handler_call(global, "obs_websocket_api_get_ph", &cd))
			ph = static_cast<proc_handler_t*>(calldata_ptr(&cd, "ph"));
		calldata_free(&cd);
		return ph;
	}

	const char* first_string(obs_data_t* d, const char* a, const char* b)
	{
		const char* v = obs_data_get_string(d, a);
		if (!v || !*v)
			v = obs_data_get_string(d, b);
		return v ? v : "";
	}

	// Request "impuls": {"kanal": "donate", "sila": 0..2 (default 1), "czas_ms": 100..5000 (default 1000)}.
	// English keys (channel, strength, duration_ms) work too.
	void ws_impuls(obs_data_t* request, obs_data_t* response, void*)
	{
		if (!request || !response)
			return;
		const char* channel = first_string(request, "kanal", "channel");

		double strength = impulse::DEFAULT_STRENGTH;
		if (obs_data_has_user_value(request, "sila"))
			strength = obs_data_get_double(request, "sila");
		else if (obs_data_has_user_value(request, "strength"))
			strength = obs_data_get_double(request, "strength");

		int64_t duration = impulse::DEFAULT_DURATION_MS;
		if (obs_data_has_user_value(request, "czas_ms"))
			duration = static_cast<int64_t>(obs_data_get_double(request, "czas_ms"));
		else if (obs_data_has_user_value(request, "duration_ms"))
			duration = static_cast<int64_t>(obs_data_get_double(request, "duration_ms"));

		std::string error;
		bool        ok = g_alive.load() && impulse::trigger(channel, strength, duration, &error);
		obs_data_set_bool(response, "ok", ok);
		if (ok) {
			obs_data_set_string(response, "kanal", impulse::normalize(channel).c_str());
			obs_data_set_double(response, "sila", clamp_strength(strength));
			obs_data_set_int(response, "czas_ms", clamp_duration(duration));
		} else {
			obs_data_set_string(response, "error", error.empty() ? "HolicFX is not loaded." : error.c_str());
		}
	}
} // namespace

float impulse::state::progress(uint64_t now) const
{
	if (end_ns <= start_ns || now >= end_ns)
		return 1.f;
	if (now <= start_ns)
		return 0.f;
	return static_cast<float>(static_cast<double>(now - start_ns) / static_cast<double>(end_ns - start_ns));
}

double impulse::state::elapsed(uint64_t now) const
{
	return now > start_ns ? static_cast<double>(now - start_ns) / 1e9 : 0.;
}

std::string impulse::normalize(std::string_view channel)
{
	size_t b = 0, e = channel.size();
	while (b < e && std::isspace(static_cast<unsigned char>(channel[b])))
		b++;
	while (e > b && std::isspace(static_cast<unsigned char>(channel[e - 1])))
		e--;
	std::string out(channel.substr(b, e - b));
	for (char& c : out)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

std::vector<std::string> impulse::parse_channels(std::string_view list)
{
	std::vector<std::string> out;
	size_t                   pos = 0;
	while (pos <= list.size()) {
		size_t next = list.find_first_of(",; \t\r\n", pos);
		if (next == std::string_view::npos)
			next = list.size();
		std::string ch = normalize(list.substr(pos, next - pos));
		if (!ch.empty() && ch.size() <= MAX_CHANNEL_LENGTH && std::find(out.begin(), out.end(), ch) == out.end())
			out.push_back(std::move(ch));
		pos = next + 1;
	}
	return out;
}

bool impulse::trigger(std::string_view channel, double strength, int64_t duration_ms, std::string* error)
{
	std::string ch = normalize(channel);
	if (ch.empty()) {
		if (error)
			*error = "Missing channel name (\"kanal\").";
		return false;
	}
	if (ch.size() > MAX_CHANNEL_LENGTH) {
		if (error)
			*error = "Channel name is longer than 64 characters.";
		return false;
	}
	if (ch == ANY_CHANNEL) {
		if (error)
			*error = "\"*\" only listens to all channels; send the impulse on a named channel.";
		return false;
	}

	double   s   = clamp_strength(strength);
	int64_t  d   = clamp_duration(duration_ms);
	uint64_t now = os_gettime_ns();
	{
		std::unique_lock<std::mutex> lock(g_lock);
		state&                       st = g_channels[ch];
		st.serial                       = ++g_serial;
		st.start_ns                     = now;
		st.end_ns                       = now + static_cast<uint64_t>(d) * 1000000ull;
		st.strength                     = static_cast<float>(s);
	}
	D_LOG_INFO("Impulse on channel '%s': strength %.2f, %lld ms.", ch.c_str(), s, static_cast<long long>(d));
	return true;
}

bool impulse::strongest(const std::vector<std::string>& channels, uint64_t now, const std::function<float(const state&)>& weight, state& out, float& out_weight)
{
	bool found = false;
	out_weight = 0.f;
	auto consider = [&](const state& st) {
		if (!st.active(now))
			return;
		float w = weight(st);
		if (!found || w > out_weight) {
			found      = true;
			out        = st;
			out_weight = w;
		}
	};

	std::unique_lock<std::mutex> lock(g_lock);
	if (g_channels.empty())
		return false;
	for (const auto& ch : channels) {
		if (ch == ANY_CHANNEL) {
			for (const auto& kv : g_channels)
				consider(kv.second);
		} else if (auto kv = g_channels.find(ch); kv != g_channels.end()) {
			consider(kv->second);
		}
	}
	return found;
}

float impulse::level(const std::vector<std::string>& channels, uint64_t now)
{
	state st;
	float w = 0.f;
	if (!strongest(
			channels, now, [now](const state& s) { return std::clamp(s.strength * (1.f - s.progress(now)), 0.f, 1.f); }, st, w))
		return 0.f;
	return w;
}

bool impulse::websocket_registered()
{
	return g_vendor_registered.load();
}

void impulse::register_websocket_vendor()
{
	if (g_vendor_registered.load())
		return;

	proc_handler_t* ph = websocket_proc_handler();
	if (!ph) {
		D_LOG_INFO("obs-websocket not found: the '%s' vendor is not registered. Impulses still work through the '%s' procedure and the Test impulse button.",
				   VENDOR_NAME, PROC_NAME);
		return;
	}

	void* vendor = nullptr;
	{
		calldata_t cd;
		calldata_init(&cd);
		calldata_set_string(&cd, "name", VENDOR_NAME);
		if (proc_handler_call(ph, "vendor_register", &cd))
			vendor = calldata_ptr(&cd, "vendor");
		calldata_free(&cd);
	}
	if (!vendor) {
		D_LOG_WARNING("obs-websocket refused the '%s' vendor (already registered?).", VENDOR_NAME);
		return;
	}

	// obs-websocket copies the callback structure.
	ws_request_callback cb{ws_impuls, nullptr};
	bool                ok = false;
	{
		calldata_t cd;
		calldata_init(&cd);
		calldata_set_ptr(&cd, "vendor", vendor);
		calldata_set_string(&cd, "type", VENDOR_REQUEST);
		calldata_set_ptr(&cd, "callback", &cb);
		if (proc_handler_call(ph, "vendor_request_register", &cd))
			ok = calldata_bool(&cd, "success");
		calldata_free(&cd);
	}
	if (!ok) {
		D_LOG_WARNING("obs-websocket refused the '%s' request of the '%s' vendor.", VENDOR_REQUEST, VENDOR_NAME);
		return;
	}

	g_vendor_registered = true;
	D_LOG_INFO("obs-websocket vendor '%s' registered: CallVendorRequest '%s' {kanal, sila, czas_ms}.", VENDOR_NAME, VENDOR_REQUEST);
}

static auto loader = streamfx::loader(
	[]() { // Initializer
		g_alive = true;
		if (proc_handler_t* global = obs_get_proc_handler(); global) {
			proc_handler_add(global, PROC_DECL, proc_impuls, nullptr);
		}
	},
	[]() { // Finalizer
		// libobs cannot remove a procedure, and obs-websocket may already be gone at this point, so
		// nothing is unregistered: the callbacks just stop doing anything.
		g_alive = false;
	},
	streamfx::loader_priority::NORMAL);
