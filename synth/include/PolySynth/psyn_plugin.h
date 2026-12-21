#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Polyend Community Edition Loadable Synth Plugin Binary Format (.psyn)
 *
 * Compatible across:
 *   - Polyend Synth (Wave)
 *   - Polyend Play+ & Original Polyend Play (IMX)
 *   - Polyend Tracker+ & Polyend Tracker Mini
 *
 * Architecture: ARMv7E-M (Cortex-M7), Thumb-2, VFPv5 hard-float (-mfloat-abi=hard).
 */

#define PSYN_MAGIC 0x4E595350u /* "PSYN" in little-endian */
#define PSYN_API_VERSION 1u
#define PSYN_FLAG_HAS_SAMPLE_SLOTS 0x0001u    /* Set in PsynHeader::flags if engine uses SampleSlots */
#define PSYN_FLAG_SUPPORTS_IDLE_SLEEP 0x0002u /* Set in PsynHeader::flags if engine supports Voice Sleep */
#define PSYN_FLAG_HAS_VOICE_TICK_IDLE 0x0004u /* Set in PsynHeader::flags if PsynPluginApi appends voice_tick_idle */
#define PSYN_FLAG_HAS_RANDOMIZE_PATCH 0x0008u /* Set in PsynHeader::flags if PsynPluginApi appends randomize_patch */

/**
 * Binary header at byte offset 0 of every .psyn file on SD card (/Synths/<NAME>.psyn).
 * Total size: 128 bytes.
 */
typedef struct __attribute__((packed)) PsynHeader
{
    uint32_t magic;                /* PSYN_MAGIC (0x4E595350) */
    uint16_t api_version;          /* PSYN_API_VERSION (1) */
    uint16_t flags;                /* Reserved flags (0) */
    uint16_t type_id_wave;         /* InstrumentTypeId on Polyend Synth (or 0 for dynamic) */
    uint16_t type_id_play_tracker; /* InstrumentTypeId on Play/Tracker (or 0 for dynamic) */
    char code_name[8];             /* Short code name, e.g. "ACD", "CHIP" */
    char display_name[24];         /* Human-readable name, e.g. "Chiptune" */
    char patch_folder[16];         /* Folder under /Patches/<patch_folder>/ */
    uint8_t default_voices;        /* Default polyphony (1..8) */
    uint8_t max_voices;            /* Maximum polyphony (1..8) */
    uint8_t output_channels;       /* 0 = None, 1 = Mono, 2 = Stereo */
    uint8_t renders_aux_sends;     /* 1 if voice writes to aux_buffers (e.g. PERC), else 0 */
    uint32_t code_size;            /* Size of .text section in bytes (8-byte aligned) */
    uint32_t rodata_size;          /* Size of .rodata section in bytes (8-byte aligned) */
    uint32_t data_size;            /* Size of .data+.init_array in bytes (8-byte aligned) */
    uint32_t bss_size;             /* Size of .bss section in bytes (8-byte aligned) */
    uint32_t entry_offset;         /* Offset of psyn_plugin_entry from image base (| 1 for Thumb) */
    uint32_t init_array_offset;    /* Offset of .init_array from image base */
    uint32_t init_array_count;     /* Number of constructor pointers in .init_array */
    uint32_t reloc_count;          /* Number of uint32_t relocation offsets following image */
    uint32_t reserved[8];          /* Reserved for future expansion (zeroed) */
} PsynHeader;

#ifdef __cplusplus
static_assert(sizeof(PsynHeader) == 128, "PsynHeader must be 128 bytes");
#endif

/**
 * MIDI Event types matching polysynth::MidiEvent::Type.
 */
enum PsynMidiEventType
{
    PSYN_MIDI_CLOCK = 0,
    PSYN_MIDI_START = 1,
    PSYN_MIDI_STOP = 2,
    PSYN_MIDI_CONTINUE = 3,
    PSYN_MIDI_NOTE_ON = 4,
    PSYN_MIDI_NOTE_OFF = 5,
    PSYN_MIDI_CONTROL_CHANGE = 6,
    PSYN_MIDI_PROGRAM_CHANGE = 7,
    PSYN_MIDI_PITCH_BEND = 8,
    PSYN_MIDI_POLY_AFTERTOUCH = 9,
    PSYN_MIDI_CHANNEL_AFTERTOUCH = 10
};

typedef struct PsynMidiEvent
{
    uint8_t type;       /* PsynMidiEventType */
    uint8_t channel;    /* MIDI channel */
    uint8_t data1;      /* note or CC id */
    uint8_t data2;      /* velocity or CC value */
    int16_t pitch_bend; /* Pitch bend (-8192..8191) */
    uint16_t reserved;
} PsynMidiEvent;

typedef struct PsynVoiceContext
{
    float tempo;
    float pitchbend_range_semitones;
} PsynVoiceContext;

/**
 * CE-CC: what a voice is doing now, for an editor to draw (PsynCeccApi::voice_get_live).
 *
 *   PSYN_LIVE_PARAM  param_id's value now, after its modulation, in the parameter's own units
 *                    (the units of its minValue / maxValue). stage and phase unused.
 *   PSYN_LIVE_ENV    an envelope: param_id is any one of its settings (its attack, say).
 *                    stage is a PSYN_ENV_* value, value its level 0..1, phase the progress through
 *                    the stage 0..1, or -1 to let the host work it out from the level.
 *   PSYN_LIVE_LFO    an LFO: param_id is its rate (or depth) setting. value is its output -1..1,
 *                    phase its position in the cycle 0..1. stage unused.
 */
#define PSYN_LIVE_PARAM 0u
#define PSYN_LIVE_ENV 1u
#define PSYN_LIVE_LFO 2u

#define PSYN_ENV_IDLE 0u
#define PSYN_ENV_ATTACK 1u
#define PSYN_ENV_HOLD 2u
#define PSYN_ENV_DECAY 3u
#define PSYN_ENV_SUSTAIN 4u
#define PSYN_ENV_RELEASE 5u
#define PSYN_ENV_LINEAR 0x80u /* or'd into stage: the envelope moves in straight lines, not curves */

typedef struct PsynLiveValue
{
    int16_t param_id;
    uint8_t kind;  /* PSYN_LIVE_* */
    uint8_t stage; /* PSYN_ENV_* for an envelope */
    float value;
    float phase;
} PsynLiveValue;

/**
 * CE-CC: an editor page's drawing (PsynCeccApi::editor_page). A page is one of the plugin's flat layout
 * sections (layoutFlat), by its index. The settings the drawing shows, by role:
 *
 *   PSYN_WIDGET_ENVELOPE  bind: attack, hold, decay, sustain, release (-1 for a part it lacks)
 *   PSYN_WIDGET_FILTER    bind: cutoff, resonance, type (an enum: lp / hp / bp / notch by name);
 *                         option: the type when there is no type setting (0 lp, 1 hp, 2 bp, 3 notch)
 *   PSYN_WIDGET_LFO       bind: rate, depth, shape (an enum: sine / tri / saw / square / random by name);
 *                         option: the shape when there is no shape setting (0 sine, 1 triangle,
 *                         2 saw up, 3 square, 4 random, 5 saw down)
 *   PSYN_WIDGET_WAVE      the voice's voice_render_graph, or the sound itself
 *   PSYN_WIDGET_CUSTOM    the plugin draws it (voice_draw)
 *
 * title names the drawing (up to 11 characters), or "" for the widget's own name.
 */
#define PSYN_WIDGET_AUTO 0u /* the editor picks, from the names (as without editor_page) */
#define PSYN_WIDGET_ENVELOPE 1u
#define PSYN_WIDGET_FILTER 2u
#define PSYN_WIDGET_LFO 3u
#define PSYN_WIDGET_WAVE 4u
#define PSYN_WIDGET_CUSTOM 5u

#define PSYN_PAGE_LINEAR_ENVELOPE 0x01u /* flags: the envelope is drawn with straight lines */

typedef struct PsynEditorPage
{
    uint8_t widget; /* PSYN_WIDGET_* */
    uint8_t option;
    uint8_t flags; /* PSYN_PAGE_* */
    uint8_t reserved;
    int16_t bind[6]; /* parameter ids by role, -1 none */
    char title[12];
} PsynEditorPage;

/**
 * CE-CC: one drawing command (PsynCeccApi::voice_draw). Coordinates are pixels in the drawing's box,
 * 0,0 top left; anything outside is cut off.
 *
 *   PSYN_DRAW_LINE   x0,y0 to x1,y1
 *   PSYN_DRAW_RECT   a filled box, corners x0,y0 and x1,y1
 *   PSYN_DRAW_FRAME  a box's outline
 *   PSYN_DRAW_POINT  a round dot at x0,y0, x1 its radius in pixels
 *   PSYN_DRAW_STRIP  starts a line through points at x0,y0; each PSYN_DRAW_TO after it adds a
 *                    point (x0,y0). Its colour and width are the STRIP's.
 *
 * width is the line width in 1/16 pixel (16 = 1 pixel; 0 means 16). color is a PSYN_COLOR_*:
 * the editor's own colours, so a drawing follows the theme.
 */
#define PSYN_DRAW_LINE 1u
#define PSYN_DRAW_RECT 2u
#define PSYN_DRAW_FRAME 3u
#define PSYN_DRAW_POINT 4u
#define PSYN_DRAW_STRIP 5u
#define PSYN_DRAW_TO 6u

#define PSYN_COLOR_DRAWING 0u    /* the drawing's line */
#define PSYN_COLOR_GRID 1u       /* grid and guides */
#define PSYN_COLOR_SELECTED 2u   /* the selected setting's part */
#define PSYN_COLOR_MODULATION 3u /* what moves now */
#define PSYN_COLOR_DIM 4u        /* quiet detail */
#define PSYN_COLOR_TEXT 5u
#define PSYN_COLOR_CHANGED 6u /* gold */
#define PSYN_COLOR_MACRO 7u

typedef struct PsynDrawCmd
{
    uint8_t op;    /* PSYN_DRAW_* */
    uint8_t color; /* PSYN_COLOR_* */
    uint8_t width;
    uint8_t reserved;
    int16_t x0, y0, x1, y1;
} PsynDrawCmd;

typedef struct PsynSampleData
{
    const int16_t* data;
    uint32_t size;
    uint8_t channels;
    uint8_t ready;
    uint16_t wave_size;
    uint32_t sample_rate;
} PsynSampleData;

typedef struct PsynParamDesc
{
    const char* display_name;
    float default_value;
    float min_value;
    float max_value;
    uint8_t has_default;
    uint8_t curve;                /* 0=Linear, 1=Exponential, 2=ExponentialSteep, 3=Power */
    uint8_t macro_op;             /* 0=Add, 1=Mult */
    uint8_t is_enum;              /* 0 or 1 */
    uint8_t midi_cc;              /* 0xFF if none */
    uint8_t invalidates_metadata; /* 0 or 1 */
    uint16_t reserved;
} PsynParamDesc;

typedef struct PsynMacroModDesc
{
    int16_t param_id; /* -1 if none */
    uint16_t reserved;
    float amount;
} PsynMacroModDesc;

typedef struct PsynMacroDesc
{
    const char* display_name;
    uint8_t bipolar;
    uint8_t modifier_count;
    uint16_t reserved;
    PsynMacroModDesc modifiers[8];
} PsynMacroDesc;

typedef struct PsynSampleSlotDesc
{
    const char* display_name;
    const char* default_sample_path;
    uint8_t type; /* 0=Sample, 1=WaveTable */
    uint8_t section;
    uint8_t subsection;
    uint8_t reserved;
} PsynSampleSlotDesc;

typedef struct PsynLayoutElement
{
    uint8_t type; /* 0=Empty, 1=Param, 2=SampleSlot */
    uint8_t reserved;
    int16_t id;
} PsynLayoutElement;

/**
 * Host services table passed to psyn_plugin_entry().
 */
typedef struct PsynHostApi
{
    uint32_t api_version;
    float sample_rate;
    uint32_t block_size;

    /* Dynamic memory allocation from the external SDRAM plugin pool */
    void* (*slot_alloc)(size_t size, size_t alignment);
    void (*slot_free)(void* ptr);

    /* Host Patch accessors */
    bool (*patch_get_param_value)(const void* host_patch, int param_id, float* out_val);
    bool (*patch_get_param_final_value)(const void* host_patch, int param_id, float* out_val);
    void (*patch_set_param_value)(void* host_patch,
                                  int param_id,
                                  bool has_val,
                                  float val,
                                  int source);
    bool (*patch_get_sample)(const void* host_patch, int slot_id, PsynSampleData* out_sample);

    /* Host Metadata builder callbacks (used inside create_metadata) */
    void (*meta_set_info)(void* meta_builder,
                          int output_channels,
                          bool macros_affect_cc,
                          bool renders_aux_sends,
                          int max_voices);
    void (*meta_set_param_count)(void* meta_builder, int count);
    void (*meta_set_param)(void* meta_builder, int param_id, const PsynParamDesc* desc);
    void (*meta_add_sample_slot)(void* meta_builder, const PsynSampleSlotDesc* desc);
    void (*meta_add_flat_section)(void* meta_builder,
                                  const char* name,
                                  const char* short_name,
                                  const PsynLayoutElement* elements,
                                  int count);
    int (*meta_add_33_section)(void* meta_builder,
                               const char* name,
                               const char* short_name,
                               const PsynLayoutElement* elements,
                               int count);
    void (*meta_add_33_subsection)(void* meta_builder,
                                   int section_idx,
                                   const char* name,
                                   const PsynLayoutElement* elements,
                                   int count);
    void (*meta_set_default_macro)(void* meta_builder, int macro_idx, const PsynMacroDesc* desc);

    /* Direct SD Card File & WAV I/O (appended at end of PsynHostApi for v1 ABI compatibility) */
    int32_t (*read_file)(const char* path, void* buffer, uint32_t max_len);
    int32_t (*write_file)(const char* path, const void* data, uint32_t len);
    bool (*load_wav_file)(const char* path,
                          int16_t** out_pcm_data,
                          uint32_t* out_sample_count,
                          uint8_t* out_channels,
                          uint32_t* out_sample_rate);
    void (*free_wav_file)(int16_t* pcm_data);
} PsynHostApi;

/**
 * Plugin interface table returned by psyn_plugin_entry().
 */
typedef struct PsynPluginApi
{
    void (*create_metadata)(const void* host_patch, void* meta_builder);
    int (*format_param)(const void* host_patch,
                        int param_id,
                        float value,
                        char* out_buf,
                        int out_buf_len);

    void* (*create_voice)(int voice_idx);
    void (*destroy_voice)(void* voice);
    void (*voice_set_patch)(void* voice, void* host_patch);
    void (*voice_on_midi_event)(void* voice,
                                const PsynVoiceContext* ctx,
                                const PsynMidiEvent* event);
    void (*voice_on_param_change)(void* voice, int param_id, bool has_value, float value);
    void (*voice_render_audio)(void* voice,
                               const PsynVoiceContext* ctx,
                               float* out_left,
                               float* out_right,
                               float* const* aux_buffers,
                               int aux_count);
    void (*voice_render_post_process)(void* voice,
                                      const PsynVoiceContext* ctx,
                                      float* out_left,
                                      float* out_right);
    void (*voice_render_graph)(void* voice, float* out_points, int count);
    /* Return true while the voice is actively producing sound (used for voice allocation/stealing
     * and, when PSYN_FLAG_SUPPORTS_IDLE_SLEEP is set, to sleep idle voices). If NULL, the host
     * treats the voice as active. */
    bool (*voice_is_active)(void* voice);
    bool (*voice_handles_note)(void* voice, uint8_t note);
    bool (*voice_handles_any_note)(void* voice);
    int (*voice_get_last_note)(void* voice);
    bool (*voice_get_current_velocity)(void* voice, float* out_vel);
    void (*voice_clear_previous_notes)(void* voice);
    void (*voice_reset)(void* voice);

    /* Optional extension (only present when PSYN_FLAG_HAS_VOICE_TICK_IDLE is set in PsynHeader::flags):
     * Advances idle-voice state (e.g., free-running LFO phase, modulation counters) for one audio block
     * without rendering audio, called when Voice Sleep is Off and voice_is_active(voice) is false.
     * If NULL (with PSYN_FLAG_HAS_VOICE_TICK_IDLE set) or flag unset, host falls back to voice_render_audio
     * when Voice Sleep is Off. */
    void (*voice_tick_idle)(void* voice, const PsynVoiceContext* ctx);

    /* Optional extension (only present when PSYN_FLAG_HAS_RANDOMIZE_PATCH is set in PsynHeader::flags):
     * Randomizes synth patch parameters in-place via host->patch_set_param_value() while preserving
     * musical tuning, audibility, and user macro assignments. */
    void (*randomize_patch)(void* host_patch, uint32_t seed);

} PsynPluginApi;

/**
 * CE-CC extensions, kept apart from PsynPluginApi so they never meet the extensions Polyend adds
 * there (which are found by PsynHeader::flags bits and their place at the end of that table).
 *
 * A plugin that has them defines a global PsynCeccApi named psyn_cecc_api (the C++ bridge does
 * it in PSYN_REGISTER_CPP_VOICE) and keeps it referenced from psyn_plugin_entry, so the linker
 * keeps it. psyn_builder.py finds the symbol and writes, in the header,
 *
 *   reserved[6] = PSYN_CECC_MAGIC
 *   reserved[7] = the table's offset from the image base
 *
 * Firmware that doesn't know these leaves them alone (they are reserved, and ignored). CE-CC
 * firmware uses the table only when both magics match; its fields past `size` are taken as NULL,
 * so later versions add fields at the end and raise size.
 *
 *   voice_get_live  up to max PsynLiveValue entries about what the voice is doing now; returns
 *                   how many. Called from the UI thread about 25 times a second while the voice
 *                   may be rendering: read only.
 *   param_help      one line of help for a parameter (about 60 characters at most) or NULL; the
 *                   text must stay valid while the plugin is loaded (a string literal).
 *   editor_page     fills in the drawing of flat section `section` and returns 1, or returns 0 to
 *                   let the editor pick.
 *   voice_draw      draws a PSYN_WIDGET_CUSTOM page into a w x h pixel box: up to max commands,
 *                   returning how many; selected_param is the setting the cursor is on (-1 none).
 *                   UI thread, on the voice that started last (or the first): read only.
 *
 * Any of them may be NULL.
 */
#define PSYN_CECC_MAGIC 0x43434543u /* "CECC" in little-endian */
#define PSYN_CECC_VERSION 1u
#define PSYN_CECC_HEADER_MAGIC_WORD 6 /* PsynHeader::reserved[6] */
#define PSYN_CECC_HEADER_OFFSET_WORD 7 /* PsynHeader::reserved[7] */

typedef struct PsynCeccApi
{
    uint32_t magic;   /* PSYN_CECC_MAGIC */
    uint16_t version; /* PSYN_CECC_VERSION */
    uint16_t size;    /* sizeof(PsynCeccApi) the plugin was built with */
    int (*voice_get_live)(void* voice, PsynLiveValue* out, int max);
    const char* (*param_help)(int param_id);
    int (*editor_page)(int section, PsynEditorPage* out);
    int (*voice_draw)(void* voice, int section, int selected_param, int w, int h, PsynDrawCmd* out, int max);
} PsynCeccApi;

typedef const PsynPluginApi* (*PsynEntryFn)(const PsynHostApi* host);

const PsynPluginApi* psyn_plugin_entry(const PsynHostApi* host);

#ifdef __cplusplus
}
#endif
