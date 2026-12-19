# Writing a Faider extension

A Faider extension is a Windows DLL that offers one or more **modifiers**: processing units that
go into a channel's, bus's or output's stack, next to Faider's own (gate, compressor, EQ...) and
hosted CLAP, VST3 and LV2 plugins. Faider's built-ins are written against the same interface.

- The interface is one C header: [`sdk/include/faider/modifier.h`](../sdk/include/faider/modifier.h).
  It is MIT-licensed, so an extension may use any licence.
- A complete example in plain C is in [`examples/tremolo/tremolo.c`](../examples/tremolo/tremolo.c).

## The shape of an extension

The DLL exports one function, `faider_get_modifier`. Faider calls it with 0, 1, 2 and so on, and
it returns a descriptor for each modifier, then `NULL`.

```c
#include "faider/modifier.h"

static const faider_modifier_descriptor tremolo = {
    FAIDER_MODIFIER_API_VERSION, sizeof(faider_modifier_descriptor),
    "com.example.tremolo",   /* id: reverse-DNS, unique, never changes (sessions store it) */
    "Tremolo", "Example", "1.0.0",
    &vtable,
    NULL,                    /* context: your own data, passed back to create */
};

FAIDER_EXPORT const faider_modifier_descriptor* faider_get_modifier(uint32_t index) {
    return index == 0 ? &tremolo : NULL;
}
```

The descriptor points at a table of functions (`faider_modifier_vtable`):

| Function | Thread | Does |
|---|---|---|
| `create(descriptor, sample_rate, max_frames, channels)` | control | Makes an instance. Allocate everything here. Return `NULL` if it can't run. |
| `destroy(self)` | control | Frees it. |
| `reset(self)` | audio | Clears what it remembers (delay lines, envelopes). |
| `process(self, channels, num_channels, num_frames)` | audio | Processes in place. `num_frames` is at most `max_frames`, and `num_channels` is what `create` was given. |
| `latency_frames(self)` | either | How many frames it delays the sound. Faider lines other paths up with it. |
| `param_count`, `param_info(self, index, out)` | control | The parameter table. |
| `get_param(self, id)` / `set_param(self, id, value)` | audio | Read or set a parameter by its id. |
| `set_key(self, key, channels, frames)` | audio | Optional (`NULL` if unused): a sidechain signal for the next `process` call. |
| `save_state(self, write, ctx)` / `load_state(self, data, size)` | control | Optional: your own data beyond the parameters, kept in sessions. `load_state` comes before the instance first runs. |
| `param_text(self, id, value, out, size)` | control | Optional: a value as you'd show it. For a stepped parameter, naming every value makes it a drop-down. |
| `editor_open(self, parent, &w, &h)` / `editor_close(self)` | control | Optional: your own editor as a child of `parent` (an HWND). |
| `idle(self)` | control | Optional: about 20 times a second, for work your modifier must do on the control thread. |

The optional functions come after `set_key`. A table that ends before one of them (a smaller
`struct_size`) doesn't offer it. Hosts check with `FAIDER_VTABLE_HAS`.

## The threading contract

Faider keeps these rules, and an extension may rely on them:

- **Control thread:** `create`, `destroy`, `param_count` and `param_info`.
- **Audio thread:** `process`, `reset`, `set_param`, `get_param` and `set_key`, never at the same
  time as each other. Parameter changes are queued by Faider and applied between blocks.
- **`process` must be real-time safe.** No allocation, locks, file or network I/O, or waiting.
- **`latency_frames` can be called from either thread**, also while `process` runs. Read only what
  `set_param` last wrote, and never block.

## Parameters

Each parameter has an id, a name, a unit, a range, a default and flags:

| Flag | Means |
|---|---|
| (none) | A continuous value in `[min, max]`. |
| `FAIDER_PARAM_BOOLEAN` | A switch. The range must be 0 to 1, and Faider sends exactly 0 or 1. |
| `FAIDER_PARAM_STEPPED` | A choice. Faider rounds to whole numbers. |
| `FAIDER_PARAM_OUTPUT` | A reading (gain reduction, a detector's state). Faider never sets it, and shows it as a meter. |

Faider checks the table when the modifier loads, and **refuses** one where:
- ids repeat;
- `min > max`;
- the default is outside its range;
- a name or unit is `NULL`;
- a switch's range isn't 0 to 1.

Faider clamps every value to its range before calling `set_param`, and never passes a NaN.

Ids are stored in sessions, so **never renumber or reuse a parameter id.** Add new ids instead.

## Versions

- `api_version` must be `FAIDER_MODIFIER_API_VERSION`. A modifier made for another version is
  refused with that reason.
- `struct_size` (in the descriptor and in the table) lets later versions add fields at the end.
  Always set it with `sizeof`.

## Building

With CMake and MSVC:

```cmake
add_library(tremolo SHARED tremolo.c)
target_include_directories(tremolo PRIVATE path/to/faider/sdk/include)
```

The result is `tremolo.dll`.

## Installing

Put the DLL in `%APPDATA%\Faider-next\Extensions`.

At start, Faider Console loads every DLL there. Each one is first loaded **in a
separate process** (`faider-scan faider <dll>`), so an extension that crashes as it loads is
reported, not fatal. An extension loads whole or not at all: if any of its modifiers is malformed,
or its id is already taken, none of them load, and the reason is logged.

Its modifiers then appear under **Add section**, and in the `modifiers` command of the control
protocol. They can be used in stacks and sessions exactly like Faider's own.

## Checking an extension

`faider-scan faider path\to\your.dll` prints each modifier it offers, or why it was refused.
`tests/PluginHostTest.cpp` shows how to load one into a `Stack`, set its parameters and measure
what it does.
