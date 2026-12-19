/* A test extension whose section has its own editor (a window): it says it opened, 300 x 200, and
   draws nothing. With 40 parameters, as a real plugin has many: the console shows all 40 as
   controls (it opens no plugin windows). */

#include "faider/modifier.h"

#include <stdlib.h>

#define PARAMS 40

typedef struct {
    float values[PARAMS];
    int open;
} Editor;

static void* create(const faider_modifier_descriptor* d, double rate, uint32_t frames, uint32_t channels) {
    (void)d;
    (void)rate;
    (void)frames;
    (void)channels;
    return calloc(1, sizeof(Editor));
}
static void destroy(void* self) { free(self); }
static void reset(void* self) { (void)self; }
static void process(void* self, float* const* ch, uint32_t n, uint32_t frames) {
    (void)self;
    (void)ch;
    (void)n;
    (void)frames;
}
static uint32_t latency_frames(const void* self) {
    (void)self;
    return 0;
}
static uint32_t param_count(const void* self) {
    (void)self;
    return PARAMS;
}
static int param_info(const void* self, uint32_t index, faider_param_info* out) {
    static const char* names[PARAMS] = {"P1",  "P2",  "P3",  "P4",  "P5",  "P6",  "P7",  "P8",  "P9",  "P10", "P11", "P12", "P13", "P14",
                                        "P15", "P16", "P17", "P18", "P19", "P20", "P21", "P22", "P23", "P24", "P25", "P26", "P27", "P28",
                                        "P29", "P30", "P31", "P32", "P33", "P34", "P35", "P36", "P37", "P38", "P39", "P40"};
    (void)self;
    if (index >= PARAMS || !out) return 0;
    out->id = index;
    out->name = names[index];
    out->unit = "";
    out->min_value = 0.0f;
    out->max_value = 1.0f;
    out->default_value = 0.0f;
    out->flags = 0;
    return 1;
}
static float get_param(const void* self, uint32_t id) { return id < PARAMS ? ((const Editor*)self)->values[id] : 0.0f; }
static void set_param(void* self, uint32_t id, float value) {
    if (id < PARAMS) ((Editor*)self)->values[id] = value;
}
static int editor_open(void* self, void* parent, uint32_t* width, uint32_t* height) {
    (void)parent;
    ((Editor*)self)->open = 1;
    *width = 300;
    *height = 200;
    return 1;
}
static void editor_close(void* self) { ((Editor*)self)->open = 0; }

static const faider_modifier_vtable vtable = {
    sizeof(faider_modifier_vtable), create, destroy, reset, process, latency_frames, param_count, param_info, get_param, set_param,
    NULL, NULL, NULL, NULL, editor_open, editor_close,
};

static const faider_modifier_descriptor descriptor = {
    FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor), "test.editor", "Big Plugin", "Test", "1.0", &vtable, NULL,
};

FAIDER_EXPORT const faider_modifier_descriptor* faider_get_modifier(uint32_t index) { return index == 0 ? &descriptor : NULL; }
