#pragma once

// Faider's own modifiers, presented through the same API as extensions.

#include "faider/modifier.h"

#ifdef __cplusplus
extern "C" {
#endif

// "dev.faider.gain": one parameter, id 0, gain in dB (-60..+24, default 0).
const faider_modifier_descriptor* faider_builtin_gain(void);

// Every built-in, as an extension DLL's entry point lists its modifiers: 0, 1, 2... then NULL.
const faider_modifier_descriptor* faider_builtin(uint32_t index);

#ifdef __cplusplus
}

#include "faider/modifiers/Stack.h"

#include <vector>

namespace faider::builtin {

// The strip's sections (ported from the old Faider's voice chain), one modifier each. Parameter ids
// are listed in each modifier's table (param_info); id == index.
const faider_modifier_descriptor* trim();           // dev.faider.trim
const faider_modifier_descriptor* drive();          // dev.faider.drive       (23 samples latency)
const faider_modifier_descriptor* filters();        // dev.faider.filters
const faider_modifier_descriptor* denoise();        // dev.faider.denoise     (latency: 1440 neural, 512 spectral)
const faider_modifier_descriptor* gate();           // dev.faider.gate        (takes a key)
const faider_modifier_descriptor* compressor();     // dev.faider.compressor  (takes a key)
const faider_modifier_descriptor* eq();             // dev.faider.eq
const faider_modifier_descriptor* deEsser();        // dev.faider.deesser
const faider_modifier_descriptor* autoLevel();      // dev.faider.autolevel
const faider_modifier_descriptor* busCompressor();  // dev.faider.buscomp
const faider_modifier_descriptor* limiter();        // dev.faider.limiter
const faider_modifier_descriptor* width();          // dev.faider.width       (stereo width, 0..200%)
const faider_modifier_descriptor* headphoneEq();    // dev.faider.headphone   (preamp and 10 bands, from AutoEq)
const faider_modifier_descriptor* echoCancel();     // dev.faider.aec         (takes a key: what the speakers play; 10 ms latency)

std::vector<const faider_modifier_descriptor*> all();
// all() but Echo cancel: Faider's own plugins have no sidechain input, and without one it does nothing.
std::vector<const faider_modifier_descriptor*> forPlugins();
const faider_modifier_descriptor* find(const char* id);

// The strip template: a stack's starting contents, each slot with its settings (by parameter name).
struct Setting {
    const char* parameter;
    float value;
};
struct StripSlot {
    const faider_modifier_descriptor* modifier;
    bool bypassed;
    std::vector<Setting> settings = {};
};
std::vector<StripSlot> defaultStrip();
// A new output's: bus compressor and EQ (out), width, limiter (in, -1 dB).
std::vector<StripSlot> outputStrip();

enum class Preset { Broadcast, Calls, Clean };
const char* toString(Preset preset);
// The old voice chain's presets. BROADCAST: close, dense, bright. CALLS: clear speech, less rumble.
// CLEAN: a light touch.
std::vector<StripSlot> presetStrip(Preset preset);

// Appends the slots to the stack. All or nothing: if a modifier won't load, or a setting names a
// parameter it doesn't have (or can't take the value), the stack is left as it was and the error
// returned (BadParams for a setting).
modifiers::LoadError buildStrip(modifiers::Stack& stack, const std::vector<StripSlot>& slots);

}  // namespace faider::builtin
#endif
