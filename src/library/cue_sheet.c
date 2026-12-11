#include "library/cue_sheet.h"

#include <stddef.h>

#include "tags_internal.h"

enum {
    NO_FILE = 0xFF,
    NUMBER_LIMIT = 10000,
    SECONDS_PER_MINUTE = 60,
    TIME_PARTS = 3,
    SUFFIX_LENGTH = 4
};

#define UNSET UINT32_MAX

typedef struct Parse {
    CueSheet *sheet;
    const char *audio;
    bool named;
    uint8_t files;
    uint8_t current_file;
    uint8_t matched;
    uint8_t gap_file;
    bool album_done;
    bool taking;
    uint32_t gap;
} Parse;

typedef struct Out {
    ByteSink sink;
    uint32_t offset;
    uint8_t *buffer;
    uint32_t capacity;
    uint32_t used;
    bool ok;
} Out;

static char folded(char character)
{
    return character >= 'A' && character <= 'Z' ? (char)(character - 'A' + 'a') : character;
}

static uint32_t length_of(const char *text)
{
    uint32_t length = 0;
    while (text[length] != '\0') {
        length++;
    }
    return length;
}

static bool is_gap(char character)
{
    return character == ' ' || character == '\t';
}

static const char *skip_gaps(const char *text)
{
    while (is_gap(*text)) {
        text++;
    }
    return text;
}

static uint32_t word_length(const char *text)
{
    uint32_t length = 0;
    while (text[length] != '\0' && !is_gap(text[length])) {
        length++;
    }
    return length;
}

static bool same_word(const char *text, uint32_t length, const char *word)
{
    uint32_t index = 0;
    for (; index < length && word[index] != '\0'; index++) {
        if (folded(text[index]) != word[index]) {
            return false;
        }
    }
    return index == length && word[index] == '\0';
}

static uint32_t value_of(const char *rest, const char **start)
{
    bool quoted = *rest == '"';
    *start = rest + quoted;
    uint32_t length = 0;
    while ((*start)[length] != '\0' && (!quoted || (*start)[length] != '"')) {
        length++;
    }
    return length;
}

static uint32_t file_name_of(const char *rest, const char **start)
{
    uint32_t length = value_of(rest, start);
    if (*rest == '"') {
        return length;
    }
    uint32_t cut = length;
    while (cut > 0 && !is_gap(rest[cut - 1])) {
        cut--;
    }
    while (cut > 0 && is_gap(rest[cut - 1])) {
        cut--;
    }
    return cut > 0 ? cut : length;
}

static uint32_t stem_length(const char *name, uint32_t length)
{
    uint32_t stem = length;
    for (uint32_t index = 1; index < length; index++) {
        stem = name[index] == '.' ? index : stem;
    }
    return stem;
}

static bool same_stem(const char *file, uint32_t length, const char *audio)
{
    for (uint32_t index = length; index > 0; index--) {
        if (file[index - 1] == '/' || file[index - 1] == '\\') {
            file += index;
            length -= index;
            break;
        }
    }
    uint32_t audio_length = length_of(audio);
    uint32_t stem = stem_length(file, length);
    if (stem != stem_length(audio, audio_length)) {
        return false;
    }
    for (uint32_t index = 0; index < stem; index++) {
        if (folded(file[index]) != folded(audio[index])) {
            return false;
        }
    }
    return true;
}

static bool number_of(const char *text, uint32_t length, uint32_t *value)
{
    uint32_t number = 0;
    for (uint32_t index = 0; index < length; index++) {
        if (text[index] < '0' || text[index] > '9') {
            return false;
        }
        number = number < NUMBER_LIMIT ? number * 10 + (uint32_t)(text[index] - '0') : number;
    }
    *value = number;
    return length > 0;
}

static bool time_of(const char *text, uint32_t length, uint32_t *frames)
{
    uint32_t parts[TIME_PARTS];
    uint32_t part = 0;
    uint32_t start = 0;
    for (uint32_t index = 0; index <= length; index++) {
        if (index == length || text[index] == ':') {
            if (part == TIME_PARTS || !number_of(text + start, index - start, &parts[part])) {
                return false;
            }
            part++;
            start = index + 1;
        }
    }
    if (part != TIME_PARTS || parts[1] >= SECONDS_PER_MINUTE || parts[2] >= CUE_FRAMES_PER_SECOND) {
        return false;
    }
    *frames = (parts[0] * SECONDS_PER_MINUTE + parts[1]) * CUE_FRAMES_PER_SECOND + parts[2];
    return true;
}

static uint16_t keep_text(CueSheet *sheet, const char *text, uint32_t length)
{
    char decoded[TRACK_TAG_TEXT_CAPACITY];
    tag_decode(decoded, (const uint8_t *)text, length, TAG_UTF8);
    uint32_t size = length_of(decoded);
    if (size == 0 || sheet->used + size + 1 > CUE_SHEET_POOL) {
        return 0;
    }
    uint16_t at = sheet->used;
    for (uint32_t index = 0; index <= size; index++) {
        sheet->pool[at + index] = decoded[index];
    }
    sheet->used = (uint16_t)(at + size + 1);
    return at;
}

static void take_file(Parse *parse, const char *rest)
{
    const char *name = rest;
    uint32_t length = file_name_of(rest, &name);
    if (parse->files < NO_FILE) {
        parse->current_file = parse->files++;
    }
    if (parse->matched == NO_FILE && same_stem(name, length, parse->audio)) {
        parse->matched = parse->current_file;
    }
}

static void take_track(Parse *parse, const char *rest)
{
    CueSheet *sheet = parse->sheet;
    uint32_t number = 0;
    parse->album_done = true;
    parse->taking = sheet->count < CUE_SHEET_TRACKS && number_of(rest, word_length(rest), &number);
    if (parse->taking) {
        sheet->tracks[sheet->count++] = (CueTrack){.start = UNSET,
                                                   .pregap = UNSET,
                                                   .title = 0,
                                                   .performer = 0,
                                                   .number = (uint8_t)(number > 255 ? 255 : number),
                                                   .file = NO_FILE};
        parse->gap_file = NO_FILE;
    }
}

static void take_index(Parse *parse, const char *rest)
{
    uint32_t which = 0;
    uint32_t frames = 0;
    uint32_t length = word_length(rest);
    const char *time = skip_gaps(rest + length);
    if (!parse->taking || !number_of(rest, length, &which) ||
        !time_of(time, word_length(time), &frames)) {
        return;
    }
    CueTrack *track = &parse->sheet->tracks[parse->sheet->count - 1];
    if (which == 0) {
        parse->gap = frames;
        parse->gap_file = parse->current_file;
    } else if (which == 1 && track->start == UNSET) {
        track->start = frames;
        track->file = parse->current_file;
        track->pregap = parse->gap_file == parse->current_file ? parse->gap : frames;
    }
}

static uint16_t *text_slot(Parse *parse, const char *line, uint32_t length, const char **rest)
{
    CueSheet *sheet = parse->sheet;
    CueTrack *track = parse->taking ? &sheet->tracks[sheet->count - 1] : NULL;
    bool title = same_word(line, length, "title");
    if (title || same_word(line, length, "performer")) {
        if (!parse->album_done) {
            return &sheet->album[title ? CUE_TITLE : CUE_PERFORMER];
        }
        return track == NULL ? NULL : title ? &track->title : &track->performer;
    }
    if (parse->album_done || !same_word(line, length, "rem")) {
        return NULL;
    }
    uint32_t key = word_length(*rest);
    const char *name = *rest;
    *rest = skip_gaps(*rest + key);
    if (same_word(name, key, "date")) {
        return &sheet->album[CUE_DATE];
    }
    if (same_word(name, key, "genre")) {
        return &sheet->album[CUE_GENRE];
    }
    return same_word(name, key, "discnumber") ? &sheet->album[CUE_DISC] : NULL;
}

static void take_line(Parse *parse, const char *line)
{
    uint32_t length = word_length(line);
    const char *rest = skip_gaps(line + length);
    if (same_word(line, length, "file")) {
        take_file(parse, rest);
    } else if (same_word(line, length, "track")) {
        take_track(parse, rest);
    } else if (same_word(line, length, "index")) {
        take_index(parse, rest);
    } else if (parse->sheet->text) {
        uint16_t *slot = text_slot(parse, line, length, &rest);
        if (slot != NULL && *slot == 0) {
            const char *value = rest;
            uint32_t size = value_of(rest, &value);
            *slot = keep_text(parse->sheet, value, size);
        }
    }
}

static void choose(const Parse *parse)
{
    CueSheet *sheet = parse->sheet;
    uint8_t wanted = parse->files == 1 && parse->named ? 0 : parse->matched;
    uint8_t kept = 0;
    for (uint8_t index = 0; index < sheet->count; index++) {
        CueTrack track = sheet->tracks[index];
        if (wanted != NO_FILE && track.file == wanted && track.start != UNSET) {
            sheet->tracks[kept++] = track;
        }
    }
    for (uint8_t index = 1; index < kept; index++) {
        if (sheet->tracks[index].start < sheet->tracks[index - 1].start) {
            kept = 0;
        }
    }
    sheet->count = kept;
}

bool cue_sheet_read(CueSheet *sheet, PlaylistReader *reader, ByteSource source, uint32_t size,
                    const char *audio_name, bool named, char *line, uint32_t line_capacity)
{
    sheet->count = 0;
    sheet->used = 1;
    sheet->pool[0] = '\0';
    for (uint32_t field = 0; field < CUE_FIELD_COUNT; field++) {
        sheet->album[field] = 0;
    }
    playlist_reader_open(reader, source, size);
    sheet->text = reader->utf8;
    Parse parse = {.sheet = sheet,
                   .audio = audio_name,
                   .named = named,
                   .files = 0,
                   .current_file = NO_FILE,
                   .matched = NO_FILE,
                   .gap_file = NO_FILE,
                   .album_done = false,
                   .taking = false,
                   .gap = 0};
    while (playlist_reader_next(reader, line, line_capacity)) {
        take_line(&parse, line);
    }
    choose(&parse);
    return sheet->count > 0;
}

static uint32_t text_size(const CueSheet *sheet, uint16_t offset)
{
    return offset == 0 ? 0 : length_of(sheet->pool + offset) + 1;
}

uint32_t cue_sheet_rows_at(uint32_t count)
{
    return (CUE_ENTRY_HEADER + count * CUE_ENTRY_GAP + 3) & ~3u;
}

static uint32_t step_of(const CueSheet *sheet)
{
    uint32_t widest = 0;
    uint32_t previous = 0;
    for (uint8_t index = 0; index < sheet->count; index++) {
        uint32_t gap = sheet->tracks[index].start - previous;
        widest = gap > widest ? gap : widest;
        previous = sheet->tracks[index].start;
    }
    return widest / UINT16_MAX + 1;
}

uint32_t cue_sheet_entry_size(const CueSheet *sheet)
{
    uint32_t size = cue_sheet_rows_at(sheet->count) + (uint32_t)sheet->count * CUE_ENTRY_ROW;
    for (uint8_t index = 0; index < sheet->count; index++) {
        size += text_size(sheet, sheet->tracks[index].title) +
                text_size(sheet, sheet->tracks[index].performer);
    }
    return size;
}

bool cue_sheet_is_cue(const char *name)
{
    uint32_t length = length_of(name);
    return length > SUFFIX_LENGTH &&
           same_word(name + length - SUFFIX_LENGTH, SUFFIX_LENGTH, ".cue");
}

bool cue_sheet_names_audio(const char *cue_name, const char *audio_name)
{
    uint32_t prefix = length_of(cue_name) - SUFFIX_LENGTH;
    uint32_t audio_length = length_of(audio_name);
    if (prefix != audio_length && prefix != stem_length(audio_name, audio_length)) {
        return false;
    }
    for (uint32_t index = 0; index < prefix; index++) {
        if (cue_name[index] != audio_name[index]) {
            return false;
        }
    }
    return true;
}

static void flush(Out *out)
{
    if (out->used > 0 && out->ok) {
        out->ok = out->sink.write(out->sink.context, out->offset, out->buffer, out->used);
    }
    out->offset += out->used;
    out->used = 0;
}

static void put(Out *out, const void *bytes, uint32_t length)
{
    const uint8_t *from = bytes;
    for (uint32_t index = 0; index < length; index++) {
        out->buffer[out->used++] = from[index];
        if (out->used == out->capacity) {
            flush(out);
        }
    }
}

static void put_word(Out *out, uint32_t value, uint32_t size)
{
    uint8_t bytes[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16),
                        (uint8_t)(value >> 24)};
    put(out, bytes, size);
}

static void set_text(TrackTags *tags, TagField field, const char *text)
{
    if (text[0] == '\0') {
        return;
    }
    uint32_t index = 0;
    for (; text[index] != '\0' && index + 1 < TRACK_TAG_TEXT_CAPACITY; index++) {
        tags->text[field][index] = text[index];
    }
    tags->text[field][index] = '\0';
}

void cue_sheet_apply(const CueSheet *sheet, TrackTags *tags)
{
    if (!sheet->text) {
        return;
    }
    const char *album_title = sheet->pool + sheet->album[CUE_TITLE];
    const char *album_performer = sheet->pool + sheet->album[CUE_PERFORMER];
    const CueTrack *track = &sheet->tracks[0];
    bool single = sheet->count == 1;
    set_text(tags, TAG_ALBUM, album_title);
    set_text(tags, TAG_ALBUM_ARTIST, album_performer);
    set_text(tags, TAG_ARTIST, album_performer);
    set_text(tags, TAG_DATE, sheet->pool + sheet->album[CUE_DATE]);
    set_text(tags, TAG_GENRE, sheet->pool + sheet->album[CUE_GENRE]);
    set_text(tags, TAG_DISC, sheet->pool + sheet->album[CUE_DISC]);
    set_text(tags, TAG_TITLE, single ? sheet->pool + track->title : album_title);
    if (single) {
        char number[4] = {(char)('0' + track->number / 100), (char)('0' + track->number / 10 % 10),
                          (char)('0' + track->number % 10), '\0'};
        set_text(tags, TAG_ARTIST, sheet->pool + track->performer);
        set_text(tags, TAG_TRACK, number);
    }
}

static uint32_t place_text(const CueSheet *sheet, uint16_t offset, uint32_t *at)
{
    uint32_t place = offset == 0 ? 0 : *at;
    *at += text_size(sheet, offset);
    return place;
}

bool cue_sheet_write(const CueSheet *sheet, ByteSink sink, uint32_t offset, uint8_t *buffer,
                     uint32_t capacity)
{
    Out out = {.sink = sink,
               .offset = offset,
               .buffer = buffer,
               .capacity = capacity,
               .used = 0,
               .ok = true};
    uint32_t step = step_of(sheet);
    uint32_t previous = 0;
    put_word(&out, sheet->count, CUE_ENTRY_GAP);
    put_word(&out, step, CUE_ENTRY_GAP);
    for (uint8_t index = 0; index < sheet->count; index++) {
        put_word(&out, sheet->tracks[index].start / step - previous, CUE_ENTRY_GAP);
        previous = sheet->tracks[index].start / step;
    }
    uint32_t at = cue_sheet_rows_at(sheet->count);
    put_word(&out, 0, at - CUE_ENTRY_HEADER - (uint32_t)sheet->count * CUE_ENTRY_GAP);
    at += (uint32_t)sheet->count * CUE_ENTRY_ROW;
    for (uint8_t index = 0; index < sheet->count; index++) {
        const CueTrack *track = &sheet->tracks[index];
        put_word(&out, track->start, 4);
        put_word(&out, track->pregap, 4);
        put_word(&out, place_text(sheet, track->title, &at), 4);
        put_word(&out, place_text(sheet, track->performer, &at), 4);
    }
    for (uint8_t index = 0; index < sheet->count; index++) {
        const CueTrack *track = &sheet->tracks[index];
        put(&out, sheet->pool + track->title, text_size(sheet, track->title));
        put(&out, sheet->pool + track->performer, text_size(sheet, track->performer));
    }
    flush(&out);
    return out.ok;
}
