// Schnusky Perfect Pitch: OBS audio filter
// Copyright (c) 2026 hjmeneses. MIT License, see LICENSE.

#include <obs-module.h>
#include <media-io/audio-io.h>
#include <plugin-support.h>

#include "audio/correction-engine.hpp"
#include "filter-settings.hpp"

#include <cstdio>
#include <new>

namespace {

using namespace spp;

constexpr const char *S_LATENCY = "latency_info";
constexpr const char *S_CUSTOM = "custom_notes";
constexpr const char *S_ADVANCED = "advanced";

struct Filter {
	obs_source_t *context = nullptr;
	CorrectionEngine engine;
	size_t channels = 2;
};

// --- Presets <-> values ---------------------------------------------------------------------------
// Choosing a preset writes its values; moving one away from the preset switches the list to "Custom".
// Both compare values, so opening the dialog never overwrites a user's tweak.

bool preset_modified(obs_properties_t *, obs_property_t *, obs_data_t *s)
{
	return apply_preset(s, obs_data_get_string(s, key::preset));
}

bool value_modified(obs_properties_t *, obs_property_t *, obs_data_t *s)
{
	return mark_custom_if_changed(s);
}

// The latency line follows the F0 minimum chosen in the dialog (OBS has no way for a filter to report it)
void set_latency_text(obs_property_t *lat, const Filter *f, double f0_min)
{
	char info[200];
	std::snprintf(info, sizeof info, obs_module_text("Latency.Value"), f ? f->engine.latency_ms_for(f0_min) : 0.0);
	obs_property_set_description(lat, info);
}

bool f0_min_modified(obs_properties_t *props, obs_property_t *, obs_data_t *s)
{
	set_latency_text(obs_properties_get(props, S_LATENCY),
			 static_cast<const Filter *>(obs_properties_get_param(props)),
			 double(obs_data_get_int(s, key::f0_min)));
	return true;
}

// The note checkboxes only matter for the custom scale; the key does not apply to it
bool scale_modified(obs_properties_t *props, obs_property_t *, obs_data_t *s)
{
	const bool custom = read_params(s).scale == Scale::Custom;
	obs_property_set_visible(obs_properties_get(props, S_CUSTOM), custom);
	obs_property_set_enabled(obs_properties_get(props, key::key), !custom);
	return true;
}

// --- Source callbacks ----------------------------------------------------------------------------

const char *get_name(void *)
{
	return obs_module_text("PerfectPitch");
}

void update(void *data, obs_data_t *s)
{
	static_cast<Filter *>(data)->engine.set_params(read_params(s));
}

void *create(obs_data_t *settings, obs_source_t *context)
{
	auto *f = new (std::nothrow) Filter();
	if (!f)
		return nullptr;
	f->context = context;
	audio_t *audio = obs_get_audio();
	f->channels = audio_output_get_channels(audio);
	update(f, settings);
	f->engine.prepare(double(audio_output_get_sample_rate(audio)));
	obs_log(LOG_INFO, "'%s': %zu ch, %.0f Hz, max latency %d samples (%.2f ms)", obs_source_get_name(context),
		f->channels, f->engine.sample_rate(), f->engine.latency_samples(), f->engine.latency_ms());
	return f;
}

void destroy(void *data)
{
	delete static_cast<Filter *>(data);
}

// Audio thread: no allocation, no locks, no I/O
obs_audio_data *filter_audio(void *data, obs_audio_data *audio)
{
	auto *f = static_cast<Filter *>(data);
	const size_t channels = f->channels;
	float *ch[MAX_AV_PLANES] = {};
	size_t active = 0;
	for (size_t c = 0; c < channels && c < MAX_AV_PLANES; ++c) {
		ch[c] = reinterpret_cast<float *>(audio->data[c]);
		if (ch[c])
			++active;
	}
	if (!active)
		return audio;
	const float inv = 1.0f / float(active);

	// Mono downmix -> engine -> same signal on every channel
	f->engine.refresh();
	for (uint32_t i = 0; i < audio->frames; ++i) {
		float m = 0.0f;
		for (size_t c = 0; c < channels; ++c)
			if (ch[c])
				m += ch[c][i];
		const float y = f->engine.process(m * inv);
		for (size_t c = 0; c < channels; ++c)
			if (ch[c])
				ch[c][i] = y;
	}
	return audio;
}

void get_defaults(obs_data_t *s)
{
	set_defaults(s);
}

obs_properties_t *get_properties(void *data)
{
	auto *f = static_cast<Filter *>(data);
	obs_properties_t *props = obs_properties_create();
	obs_properties_set_param(props, f, nullptr); // for f0_min_modified

	obs_property_t *list = obs_properties_add_list(props, key::preset, obs_module_text("Preset"),
						       OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(list, obs_module_text("Preset.Retro1998"), "retro1998");
	obs_property_list_add_string(list, obs_module_text("Preset.Custom"), "custom");
	obs_property_set_long_description(list, obs_module_text("Preset.Tip"));
	obs_property_set_modified_callback(list, preset_modified);

	obs_property_t *keys = obs_properties_add_list(props, key::key, obs_module_text("Key"), OBS_COMBO_TYPE_LIST,
						       OBS_COMBO_FORMAT_INT);
	char name[16];
	for (int k = 0; k < 12; ++k) {
		std::snprintf(name, sizeof name, "Note.%d", k);
		obs_property_list_add_int(keys, obs_module_text(name), k);
	}

	obs_property_t *scales = obs_properties_add_list(props, key::scale, obs_module_text("Scale"),
							 OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	const char *scale_labels[kScaleCount] = {"Scale.Major",           "Scale.NaturalMinor",
						 "Scale.HarmonicMinor",   "Scale.PentatonicMajor",
						 "Scale.PentatonicMinor", "Scale.Chromatic",
						 "Scale.Custom"};
	for (int i = 0; i < kScaleCount; ++i)
		obs_property_list_add_string(scales, obs_module_text(scale_labels[i]), kScaleIds[i]);
	obs_property_set_modified_callback(scales, scale_modified);

	obs_properties_t *notes = obs_properties_create();
	for (int k = 0; k < 12; ++k) {
		std::snprintf(name, sizeof name, "Note.%d", k);
		obs_properties_add_bool(notes, custom_note_key(k), obs_module_text(name));
	}
	obs_properties_add_group(props, S_CUSTOM, obs_module_text("CustomNotes"), OBS_GROUP_NORMAL, notes);

	obs_property_t *p = obs_properties_add_int_slider(props, key::retune, obs_module_text("Retune"), 0, 400, 1);
	obs_property_int_set_suffix(p, " ms");
	obs_property_set_long_description(p, obs_module_text("Retune.Tip"));
	obs_property_set_modified_callback(p, value_modified);
	p = obs_properties_add_int_slider(props, key::flicker, obs_module_text("Flicker"), 0, 50, 1);
	obs_property_int_set_suffix(p, " cents");
	obs_property_set_long_description(p, obs_module_text("Flicker.Tip"));
	obs_property_set_modified_callback(p, value_modified);
	p = obs_properties_add_int_slider(props, key::mix, obs_module_text("Mix"), 0, 100, 1);
	obs_property_int_set_suffix(p, " %");
	obs_property_set_long_description(p, obs_module_text("Mix.Tip"));
	obs_property_set_modified_callback(p, value_modified);

	// Worst-case latency, read only (OBS has no way for a filter to report it)
	obs_property_t *lat = obs_properties_add_text(props, S_LATENCY, "", OBS_TEXT_INFO);
	set_latency_text(lat, f, 70.0); // f0_min_modified rewrites it with the real F0 minimum when the dialog loads
	obs_property_set_long_description(lat, obs_module_text("Latency.Tip"));

	obs_properties_t *adv = obs_properties_create();
	p = obs_properties_add_int_slider(adv, key::f0_min, obs_module_text("F0Min"), 50, 150, 1);
	obs_property_int_set_suffix(p, " Hz");
	obs_property_set_long_description(p, obs_module_text("F0Min.Tip"));
	obs_property_set_modified_callback(p, f0_min_modified);
	p = obs_properties_add_int_slider(adv, key::f0_max, obs_module_text("F0Max"), 300, 1500, 10);
	obs_property_int_set_suffix(p, " Hz");
	p = obs_properties_add_bool(adv, key::bypass_awareness, obs_module_text("Bypass.Awareness"));
	obs_property_set_long_description(p, obs_module_text("Bypass.Awareness.Tip"));
	p = obs_properties_add_bool(adv, key::bypass_correction, obs_module_text("Bypass.Correction"));
	obs_property_set_long_description(p, obs_module_text("Bypass.Correction.Tip"));
	obs_properties_add_group(props, S_ADVANCED, obs_module_text("Advanced"), OBS_GROUP_NORMAL, adv);

	return props;
}

} // namespace

void perfect_pitch_register(void)
{
	obs_source_info info = {};
	info.id = kFilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_AUDIO;
	info.get_name = get_name;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.filter_audio = filter_audio;
	info.get_defaults = get_defaults;
	info.get_properties = get_properties;
	obs_register_source(&info);
}
