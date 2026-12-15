#include "filter-settings.hpp"

#include <cstring>

namespace spp {

namespace {

// The values a preset sets. Key and scale belong to the song, not to the sound, so presets leave them.
struct PresetValues {
	const char *id;
	int retune_ms;
	int flicker_cents;
	int mix;
};

// Hito 1 has only the Retro engine; Hard Snap and Suave arrive with the Modern engine (Hito 2)
constexpr PresetValues kPresets[] = {
	{"retro1998", 0, 10, 100},
};

const PresetValues *find_preset(const char *id)
{
	if (!id)
		return nullptr;
	for (const auto &p : kPresets)
		if (!std::strcmp(p.id, id))
			return &p;
	return nullptr;
}

bool matches(obs_data_t *s, const PresetValues &p)
{
	return obs_data_get_int(s, key::retune) == p.retune_ms &&
	       obs_data_get_int(s, key::flicker) == p.flicker_cents && obs_data_get_int(s, key::mix) == p.mix;
}

constexpr const char *kNoteKeys[12] = {"note_0", "note_1", "note_2", "note_3", "note_4",  "note_5",
				       "note_6", "note_7", "note_8", "note_9", "note_10", "note_11"};

} // namespace

const char *custom_note_key(int pitch_class)
{
	return kNoteKeys[((pitch_class % 12) + 12) % 12];
}

CorrectionParams read_params(obs_data_t *s)
{
	CorrectionParams p;
	p.key = static_cast<int>(obs_data_get_int(s, key::key)) % 12;
	const char *scale = obs_data_get_string(s, key::scale);
	for (int i = 0; i < kScaleCount; ++i)
		if (scale && !std::strcmp(scale, kScaleIds[i]))
			p.scale = static_cast<Scale>(i);
	NoteMask custom = 0;
	for (int k = 0; k < 12; ++k)
		if (obs_data_get_bool(s, kNoteKeys[k]))
			custom |= NoteMask(1u << k);
	p.custom = custom;
	p.retune_ms = static_cast<float>(obs_data_get_int(s, key::retune));
	p.flicker_cents = static_cast<float>(obs_data_get_int(s, key::flicker));
	p.mix = static_cast<float>(obs_data_get_int(s, key::mix)) / 100.0f;
	p.f0_min_hz = static_cast<float>(obs_data_get_int(s, key::f0_min));
	p.f0_max_hz = static_cast<float>(obs_data_get_int(s, key::f0_max));
	p.bypass_correction = obs_data_get_bool(s, key::bypass_correction);
	p.bypass_awareness = obs_data_get_bool(s, key::bypass_awareness);
	return p;
}

void set_defaults(obs_data_t *s)
{
	const PresetValues &p = kPresets[0];
	obs_data_set_default_string(s, key::preset, p.id);
	obs_data_set_default_int(s, key::key, 0);
	obs_data_set_default_string(s, key::scale, kScaleIds[static_cast<int>(Scale::Major)]);
	// Custom scale starts as C major, so switching to it is not silence-to-chaos
	const NoteMask c_major = scale_mask(0, Scale::Major, 0);
	for (int k = 0; k < 12; ++k)
		obs_data_set_default_bool(s, kNoteKeys[k], (c_major >> k) & 1);
	obs_data_set_default_int(s, key::retune, p.retune_ms);
	obs_data_set_default_int(s, key::flicker, p.flicker_cents);
	obs_data_set_default_int(s, key::mix, p.mix);
	obs_data_set_default_int(s, key::f0_min, 70);
	obs_data_set_default_int(s, key::f0_max, 1000);
	obs_data_set_default_bool(s, key::bypass_correction, false);
	obs_data_set_default_bool(s, key::bypass_awareness, false);
}

bool apply_preset(obs_data_t *s, const char *preset_id)
{
	const PresetValues *p = find_preset(preset_id);
	if (!p || matches(s, *p))
		return false;
	obs_data_set_int(s, key::retune, p->retune_ms);
	obs_data_set_int(s, key::flicker, p->flicker_cents);
	obs_data_set_int(s, key::mix, p->mix);
	return true;
}

bool mark_custom_if_changed(obs_data_t *s)
{
	const PresetValues *p = find_preset(obs_data_get_string(s, key::preset));
	if (!p || matches(s, *p))
		return false;
	obs_data_set_string(s, key::preset, "custom");
	return true;
}

} // namespace spp
