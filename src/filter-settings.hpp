#pragma once

// Settings of the filter: the single source of truth for the OBS properties (and, from Hito 3, the editor).

#include <obs-module.h>

#include "audio/correction-engine.hpp"

namespace spp {

inline constexpr const char *kFilterId = "schnusky_perfect_pitch_filter";

namespace key {
inline constexpr const char *preset = "preset"; // "retro1998" or "custom"
inline constexpr const char *key = "key";       // 0 = C ... 11 = B
inline constexpr const char *scale = "scale";   // see kScaleIds
inline constexpr const char *retune = "retune_ms";
inline constexpr const char *flicker = "flicker_cents";
inline constexpr const char *mix = "mix";
inline constexpr const char *f0_min = "f0_min";
inline constexpr const char *f0_max = "f0_max";
inline constexpr const char *bypass_correction = "bypass_correction";
inline constexpr const char *bypass_awareness = "bypass_awareness";
} // namespace key

// Settings ids of the scales, in the order of spp::Scale
inline constexpr const char *kScaleIds[kScaleCount] = {
	"major", "natural_minor", "harmonic_minor", "pentatonic_major", "pentatonic_minor", "chromatic", "custom"};
// Settings key of one note of the custom scale ("note_0" = C ... "note_11" = B)
const char *custom_note_key(int pitch_class);

CorrectionParams read_params(obs_data_t *s);
void set_defaults(obs_data_t *s);

// Writes the preset's values into s. Returns false (and changes nothing) for "custom", unknown ids or
// when the values already match.
bool apply_preset(obs_data_t *s, const char *preset_id);

// When the values no longer match the selected preset, switches it to "custom". Returns true if it did.
bool mark_custom_if_changed(obs_data_t *s);

} // namespace spp
