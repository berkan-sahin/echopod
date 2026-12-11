#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "library/byte_source.h"
#include "library/library_builder.h"
#include "library/playlist_reader.h"
#include "library/track_tags.h"

enum {
    CUE_SHEET_TRACKS = 99,
    CUE_SHEET_POOL = 4096,
    CUE_FRAMES_PER_SECOND = 75,
    CUE_STORE_HEADER = 16,
    CUE_STORE_SLOTS = 4096,
    CUE_STORE_SLOT = 8,
    CUE_STORE_DATA = CUE_STORE_HEADER + CUE_STORE_SLOTS * CUE_STORE_SLOT,
    CUE_STORE_VERSION = 1,
    CUE_ENTRY_HEADER = 4,
    CUE_ENTRY_GAP = 2,
    CUE_ENTRY_ROW = 16
};

typedef enum CueField {
    CUE_TITLE,
    CUE_PERFORMER,
    CUE_DATE,
    CUE_GENRE,
    CUE_DISC,
    CUE_FIELD_COUNT
} CueField;

typedef struct CueTrack {
    uint32_t start;
    uint32_t pregap;
    uint16_t title;
    uint16_t performer;
    uint8_t number;
    uint8_t file;
} CueTrack;

typedef struct CueSheet {
    bool text;
    uint8_t count;
    uint16_t used;
    uint16_t album[CUE_FIELD_COUNT];
    CueTrack tracks[CUE_SHEET_TRACKS];
    char pool[CUE_SHEET_POOL];
} CueSheet;

bool cue_sheet_read(CueSheet *sheet, PlaylistReader *reader, ByteSource source, uint32_t size,
                    const char *audio_name, bool named, char *line, uint32_t line_capacity);
uint32_t cue_sheet_rows_at(uint32_t count);
uint32_t cue_sheet_entry_size(const CueSheet *sheet);
bool cue_sheet_write(const CueSheet *sheet, ByteSink sink, uint32_t offset, uint8_t *buffer,
                     uint32_t capacity);
void cue_sheet_apply(const CueSheet *sheet, TrackTags *tags);
bool cue_sheet_is_cue(const char *name);
bool cue_sheet_names_audio(const char *cue_name, const char *audio_name);
