/*
 * Faider modifier API, version 1.
 *
 * A modifier is one processing unit in a channel's stack: a built-in section (gate, compressor,
 * EQ...), a hosted plugin, or a third-party extension. They all present this table, so the host
 * treats them the same way.
 *
 * This header is MIT-licensed (sdk/LICENSE) so extensions may use any licence.
 *
 * Threading contract (the host keeps it, a modifier may rely on it):
 *   - create / destroy / param_count / param_info run on the control thread.
 *   - process / reset / set_param / get_param run on the audio thread, never at the same time as
 *     each other. The host queues parameter changes and applies them between blocks.
 *   - latency_frames may be called from either thread, also while process runs: it must not block
 *     and should read only what set_param last wrote.
 *   - process must be real-time safe: no allocation, locks, I/O or waiting.
 *   - process is never given more than max_frames frames or a different channel count than create.
 *
 * An extension DLL exports FAIDER_ENTRY_POINT (faider_get_modifier_fn): called with 0, 1, 2... it
 * returns each modifier it offers, then NULL.
 */
#ifndef FAIDER_MODIFIER_H
#define FAIDER_MODIFIER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FAIDER_MODIFIER_API_VERSION 1u
#define FAIDER_ENTRY_POINT "faider_get_modifier"

#if defined(_WIN32)
#define FAIDER_EXPORT __declspec(dllexport)
#else
#define FAIDER_EXPORT __attribute__((visibility("default")))
#endif

/* faider_param_info.flags */
#define FAIDER_PARAM_BOOLEAN 1u  /* a switch: 0 or 1 */
#define FAIDER_PARAM_STEPPED 2u  /* whole numbers only (a choice) */
#define FAIDER_PARAM_OUTPUT  4u  /* read-only: the modifier reports it (gain reduction...); never set */

typedef struct faider_param_info {
    uint32_t id;           /* stable across versions of the modifier: sessions store it */
    const char* name;
    const char* unit;      /* "dB", "Hz", "ms", "%" or "" */
    float min_value;
    float max_value;
    float default_value;
    uint32_t flags;        /* FAIDER_PARAM_* */
} faider_param_info;

struct faider_modifier_descriptor;

typedef struct faider_modifier_vtable {
    uint32_t struct_size;  /* sizeof(faider_modifier_vtable) the modifier was built with */

    /* descriptor: the one this table was reached through (a host offering many plugins through one
       table tells them apart by its context). */
    void* (*create)(const struct faider_modifier_descriptor* descriptor, double sample_rate, uint32_t max_frames,
                    uint32_t num_channels);
    void (*destroy)(void* self);
    void (*reset)(void* self);
    /* In place: channels[c][f] for c < num_channels, f < num_frames. */
    void (*process)(void* self, float* const* channels, uint32_t num_channels, uint32_t num_frames);
    uint32_t (*latency_frames)(const void* self);

    uint32_t (*param_count)(const void* self);
    /* Returns 1 and fills *out for index < param_count, otherwise 0. */
    int (*param_info)(const void* self, uint32_t index, faider_param_info* out);
    float (*get_param)(const void* self, uint32_t id);
    /* The host clamps value to the parameter's range (and rounds a switch or a choice) before
       calling, and never sets a FAIDER_PARAM_OUTPUT parameter. */
    void (*set_param)(void* self, uint32_t id, float value);

    /* Optional (NULL: the modifier takes no key). The sidechain key for the next process call
       only: another signal for the modifier's detector. Called before every process call; key is
       NULL when there is none this block. The pointers stay valid until that process returns. */
    void (*set_key)(void* self, const float* const* key, uint32_t num_channels, uint32_t num_frames);

    /* ---- Optional, added after the first table: each may be NULL, and a table whose struct_size
       ends before one doesn't offer it. Hosts check with FAIDER_VTABLE_HAS. ---- */

    /* Control thread, also while process runs. Its own data beyond the parameters (a plugin's
       presets, a loaded file): written in pieces through write(ctx, data, size). 1 if saved. The
       host stores it with the session and gives it back to load_state. */
    int (*save_state)(const void* self, void (*write)(void* ctx, const void* data, uint32_t size), void* ctx);
    /* Control thread, before the instance first runs. 1 if it took the data. */
    int (*load_state)(void* self, const void* data, uint32_t size);

    /* Control thread. A value as the modifier would show it ("Spectral", "4:1", "-12.0 dB"), into out
       (size bytes, NUL-ended). 1 if it wrote one; 0 to let the host show the number. */
    int (*param_text)(const void* self, uint32_t id, float value, char* out, uint32_t size);

    /* Control (UI) thread. Its own editor, as a child of parent (an HWND on Windows); fills its
       size. 1 if it opened. editor_close takes it down; the host calls it before destroy. */
    int (*editor_open)(void* self, void* parent, uint32_t* width, uint32_t* height);
    void (*editor_close)(void* self);

    /* Control (UI) thread, about 20 times a second: control-thread work the plugin needs done
       (a hosted VST3's editor told of changes; a hosted CLAP's main-thread callback). Optional. */
    void (*idle)(void* self);
} faider_modifier_vtable;

/* Whether a table offers an optional function: inside its struct_size, and not NULL. */
#define FAIDER_VTABLE_HAS(vtable, member)                                                            \
    ((vtable)->struct_size >= offsetof(faider_modifier_vtable, member) + sizeof((vtable)->member) && \
     (vtable)->member != NULL)
/* The first table's size: everything up to set_key. Hosts accept tables at least this big. */
#define FAIDER_VTABLE_MIN_SIZE (offsetof(faider_modifier_vtable, set_key) + sizeof(void*))

typedef struct faider_modifier_descriptor {
    uint32_t api_version;  /* FAIDER_MODIFIER_API_VERSION */
    uint32_t struct_size;  /* sizeof(faider_modifier_descriptor) */
    const char* id;        /* reverse-DNS, unique and stable: "com.example.gate" */
    const char* name;
    const char* vendor;
    const char* version;
    const faider_modifier_vtable* vtable;
    void* context;         /* the provider's own data (NULL if it needs none); the host never reads it */
} faider_modifier_descriptor;

typedef const faider_modifier_descriptor* (*faider_get_modifier_fn)(uint32_t index);

#ifdef __cplusplus
}
#endif

#endif /* FAIDER_MODIFIER_H */
