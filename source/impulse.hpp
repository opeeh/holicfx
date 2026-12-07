// HolicFX - Impulse: stream events (donate, raid, sub...) trigger effects from outside OBS.
// Copyright (C) 2026 opeeh
// Licensed under the GNU General Public License, version 2 or later.
//
// A global registry of named channels. An impulse on a channel has a start, a strength (0..2) and a
// duration (100..5000 ms). Anything in the plugin can read the channel state each frame: the Reaction
// filter shakes and flashes, the Shader filter fills `uniform float X<string kanal="donate";>;`.
//
// Impulses come from:
// - obs-websocket: vendor "holicfx", request "impuls" {kanal, sila, czas_ms} (CallVendorRequest),
// - the libobs proc handler: "holicfx_impuls(in string kanal, in float sila, in int czas_ms)",
// - the "Test impulse" button of the Reaction filter.
// obs-websocket is optional: without it the plugin loads normally and only the other two work.

#pragma once
#include "warning-disable.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include "warning-enable.hpp"

namespace streamfx::impulse {
	constexpr double   MIN_STRENGTH        = 0.0;
	constexpr double   MAX_STRENGTH        = 2.0;
	constexpr double   DEFAULT_STRENGTH    = 1.0;
	constexpr int64_t  MIN_DURATION_MS     = 100;
	constexpr int64_t  MAX_DURATION_MS     = 5000;
	constexpr int64_t  DEFAULT_DURATION_MS = 1000;
	constexpr const char* ANY_CHANNEL      = "*";

	struct state {
		uint64_t serial   = 0; // 0 = no impulse yet; grows with every impulse on any channel
		uint64_t start_ns = 0;
		uint64_t end_ns   = 0;
		float    strength = 0.f;

		// True while the impulse runs at time `now` (os_gettime_ns clock).
		bool active(uint64_t now) const
		{
			return serial != 0 && now >= start_ns && now < end_ns;
		}

		// 0 at the start, 1 at the end.
		float progress(uint64_t now) const;

		// Seconds since the start.
		double elapsed(uint64_t now) const;
	};

	// Lower case, trimmed. Empty if nothing is left.
	std::string normalize(std::string_view channel);

	// Splits "donate, raid; sub" (commas, semicolons, spaces) into normalized, unique channel names.
	std::vector<std::string> parse_channels(std::string_view list);

	// Starts (or restarts) an impulse on a channel. Strength and duration are clamped to their ranges.
	// Returns false (and an error text) for an empty or invalid channel name.
	bool trigger(std::string_view channel, double strength, int64_t duration_ms, std::string* error = nullptr);

	// The strongest impulse running at `now` on any of the channels ("*" = any channel), weighted by
	// `weight(state)`. False if none runs.
	bool strongest(const std::vector<std::string>& channels, uint64_t now, const std::function<float(const state&)>& weight, state& out, float& out_weight);

	// Shader value: max over the channels of strength * (1 - progress), clamped to 0..1.
	float level(const std::vector<std::string>& channels, uint64_t now);

	// True if obs-websocket accepted the "holicfx" vendor.
	bool websocket_registered();

	// Called from obs_module_post_load: registers the obs-websocket vendor if obs-websocket is there.
	void register_websocket_vendor();
} // namespace streamfx::impulse
