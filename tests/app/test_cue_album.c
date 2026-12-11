#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/hash.h"
#include "engine/player.h"
#include "fake_hal.h"
#include "library/cue_sheet.h"
#include "library/library_browse.h"
#include "library/library_builder.h"
#include "memory_source.h"
#include "playback/spoken.h"

enum {
    BUILDER_MEMORY = 360 * 1024,
    SCRATCH_SIZE = 8 * 1024 * 1024,
    OUTPUT_CAPACITY = 64 * 1024,
    CUES_CAPACITY = CUE_STORE_DATA + 4096,
    PATH_CAPACITY = 260,
    ALBUM_MS = 900000,
    BONUS_MS = 180000,
    BOOK_MS = 1200000,
    SEED = 3
};

static const char ALBUM_PATH[] = "Music/Band/Image/Image.flac";
static const char BONUS_PATH[] = "Music/Band/Image/Image Bonus.flac";
static const char BOOK_PATH[] = "Audiobooks/Book/Book.flac";

static const BuilderTrack TRACKS[] = {
    {ALBUM_PATH, "Image", "Band", "Band", "Image", "Rock", 2003, 1, 1, ALBUM_MS, false, 3, 0, 0,
     false},
    {BONUS_PATH, "Bonus", "Band", "Band", "Image", "Rock", 2003, 1, 2, BONUS_MS, false, 0, 0, 0,
     false},
    {BOOK_PATH, "Book", "Reader", "Reader", "Book", "Audiobook", 2010, 1, 1, BOOK_MS, false, 2, 0,
     0, false},
};

static const uint32_t ALBUM_STARTS[] = {0, 5057, 33750};
static const char *const ALBUM_TITLES[] = {"Speak to Me", "", "On the Run"};
static const char *const ALBUM_PERFORMERS[] = {"", "", "Guest"};
static const uint32_t BOOK_STARTS[] = {0, 45000};
static const char *const BOOK_TITLES[] = {"Part One", "Part Two"};
static const char *const BOOK_PERFORMERS[] = {"", ""};

typedef struct Buffer {
    uint8_t *bytes;
    uint32_t size;
    uint32_t length;
} Buffer;

static uint8_t *library_bytes;
static MemorySource library_memory;
static Library library;
static Player player;
static uint8_t cues[CUES_CAPACITY];
static uint32_t cues_used;
static uint32_t cue_count;

static bool buffer_read(void *context, uint32_t offset, void *bytes, uint32_t length)
{
    Buffer *buffer = context;
    if (offset > buffer->size || length > buffer->size - offset) {
        return false;
    }
    memcpy(bytes, buffer->bytes + offset, length);
    return true;
}

static bool buffer_write(void *context, uint32_t offset, const void *bytes, uint32_t length)
{
    Buffer *buffer = context;
    if (offset > buffer->size || length > buffer->size - offset) {
        return false;
    }
    memcpy(buffer->bytes + offset, bytes, length);
    buffer->length = offset + length > buffer->length ? offset + length : buffer->length;
    return true;
}

static void build_library(void)
{
    uint8_t *memory = malloc(BUILDER_MEMORY);
    Buffer scratch = {.bytes = malloc(SCRATCH_SIZE), .size = SCRATCH_SIZE, .length = 0};
    Buffer output = {.bytes = malloc(OUTPUT_CAPACITY), .size = OUTPUT_CAPACITY, .length = 0};
    LibraryBuilder builder;
    library_builder_init(&builder, memory, BUILDER_MEMORY,
                         (BuilderScratch){buffer_read, buffer_write, &scratch, SCRATCH_SIZE});
    for (size_t index = 0; index < sizeof TRACKS / sizeof TRACKS[0]; index++) {
        CHECK_EQUAL(BUILDER_OK, library_builder_add_track(&builder, &TRACKS[index]));
    }
    uint32_t length = 0;
    CHECK_EQUAL(BUILDER_OK, library_builder_prepare(&builder));
    CHECK_EQUAL(BUILDER_OK,
                library_builder_finish(&builder, (ByteSink){buffer_write, &output}, 0, &length));
    free(memory);
    free(scratch.bytes);
    library_bytes = output.bytes;
    library_memory = (MemorySource){.bytes = library_bytes, .size = length};
    CHECK_EQUAL(LIBRARY_OK, library_open(&library, memory_source(&library_memory), length));
}

static void put32(uint32_t offset, uint32_t value)
{
    for (uint32_t index = 0; index < 4; index++) {
        cues[offset + index] = (uint8_t)(value >> (8 * index));
    }
}

static void reset_cues(void)
{
    memset(cues, 0, sizeof cues);
    memcpy(cues, "ECUE", 4);
    cues[4] = CUE_STORE_VERSION;
    cues[6] = CUE_STORE_HEADER;
    put32(12, CUE_STORE_SLOTS);
    cues_used = CUE_STORE_DATA;
    cue_count = 0;
}

static uint16_t keep(CueSheet *sheet, const char *text)
{
    if (text[0] == '\0') {
        return 0;
    }
    uint16_t at = sheet->used;
    memcpy(sheet->pool + at, text, strlen(text) + 1);
    sheet->used = (uint16_t)(at + strlen(text) + 1);
    return at;
}

static bool write_cues(void *context, uint32_t offset, const void *bytes, uint32_t length)
{
    (void)context;
    if (offset > sizeof cues || length > sizeof cues - offset) {
        return false;
    }
    memcpy(cues + offset, bytes, length);
    return true;
}

static void add_sheet(const char *path, uint8_t count, const uint32_t *starts,
                      const char *const *titles, const char *const *performers)
{
    static CueSheet sheet;
    sheet = (CueSheet){.text = true, .count = count, .used = 1};
    for (uint8_t index = 0; index < count; index++) {
        sheet.tracks[index] = (CueTrack){.start = starts[index],
                                         .pregap = starts[index],
                                         .title = keep(&sheet, titles[index]),
                                         .performer = keep(&sheet, performers[index]),
                                         .number = (uint8_t)(index + 1),
                                         .file = 0};
    }
    uint32_t entry = cues_used;
    put32(CUE_STORE_HEADER + cue_count * CUE_STORE_SLOT,
          hash_update(HASH_START, path, strlen(path)));
    put32(CUE_STORE_HEADER + cue_count * CUE_STORE_SLOT + 4, entry);
    put32(8, ++cue_count);
    uint8_t staging[64];
    CHECK(cue_sheet_write(&sheet, (ByteSink){write_cues, NULL}, entry, staging, sizeof staging));
    cues_used = entry + cue_sheet_entry_size(&sheet);
}

static void start(bool with_cues)
{
    fake_hal_reset();
    if (with_cues) {
        fake_hal_add_file("/.echo/cues.bin", cues, sizeof cues);
    }
    player_init(&player, &library);
}

static uint16_t track_of(const char *path)
{
    uint32_t count = library_count(&library, LIBRARY_TRACKS);
    for (uint32_t index = 0; index < count; index++) {
        LibraryTrack track;
        char found[PATH_CAPACITY];
        if (library_read_track(&library, index, &track) &&
            library_read_string(&library, track.path, found, sizeof found) &&
            strcmp(found, path) == 0) {
            return (uint16_t)index;
        }
    }
    return 0;
}

static void play(const char *path)
{
    uint16_t track = track_of(path);
    LibraryTrack record;
    LibraryFolder folder;
    library_read_track(&library, track, &record);
    library_read_folder(&library, record.folder, &folder);
    BrowseQuery query = browse_root_query(BROWSE_FOLDER);
    browse_child(query, (BrowseItem){.kind = BROWSE_ITEM_FOLDER, .index = record.folder}, &query);
    uint32_t position = folder.subfolder_count;
    for (uint32_t index = 0; index < folder.track_count; index++) {
        uint16_t linked = 0;
        library_read_index(&library, LIBRARY_LINKS,
                           folder.first_link + folder.subfolder_count + index, &linked);
        position = linked == track ? folder.subfolder_count + index : position;
    }
    PlayerListStart list = {.source = query, .position = position, .seed = SEED, .in_order = true};
    CHECK(player_play_from(&player, list));
}

static bool playing(const char *path)
{
    const char *actual = fake_hal_audio_playing_path();
    return actual != NULL && actual[0] == '/' && strcmp(path, actual + 1) == 0;
}

static void standard_cues(void)
{
    reset_cues();
    add_sheet(BOOK_PATH, 2, BOOK_STARTS, BOOK_TITLES, BOOK_PERFORMERS);
    add_sheet(ALBUM_PATH, 3, ALBUM_STARTS, ALBUM_TITLES, ALBUM_PERFORMERS);
}

static void a_cue_album_plays_its_tracks_as_chapters(void)
{
    standard_cues();
    start(true);
    play(ALBUM_PATH);
    CHECK(playing(ALBUM_PATH));
    PlayerStatus status = player_status(&player);
    CHECK(!status.spoken);
    CHECK_EQUAL(3, status.chapters);
    CHECK_EQUAL(0, status.chapter);
    CHECK_EQUAL(67426, chapter_start_ms(&player.chapters, 1));
    CHECK_EQUAL(450000, chapter_start_ms(&player.chapters, 2));
    fake_hal_audio_set_position(67425);
    CHECK_EQUAL(0, player_status(&player).chapter);
    fake_hal_audio_set_position(67426);
    CHECK_EQUAL(1, player_status(&player).chapter);
    fake_hal_audio_set_position(ALBUM_MS - 1);
    CHECK_EQUAL(2, player_status(&player).chapter);
}

static void a_track_without_a_sheet_has_no_chapters(void)
{
    standard_cues();
    start(true);
    play(BONUS_PATH);
    CHECK_EQUAL(0, player_status(&player).chapters);
}

static void without_cues_bin_a_cue_album_has_no_chapters(void)
{
    standard_cues();
    start(false);
    play(ALBUM_PATH);
    CHECK(playing(ALBUM_PATH));
    CHECK_EQUAL(0, player_status(&player).chapters);
}

static void a_sheet_with_another_count_is_not_used(void)
{
    reset_cues();
    add_sheet(ALBUM_PATH, 2, ALBUM_STARTS, ALBUM_TITLES, ALBUM_PERFORMERS);
    start(true);
    play(ALBUM_PATH);
    CHECK_EQUAL(0, player_status(&player).chapters);
}

static void a_long_track_coarsens_the_step_but_keeps_order(void)
{
    static const uint32_t LONG[] = {0, 80000, 80001};
    static const char *const NONE[] = {"", "", ""};
    reset_cues();
    add_sheet(ALBUM_PATH, 3, LONG, NONE, NONE);
    start(true);
    play(ALBUM_PATH);
    CHECK_EQUAL(3, player_status(&player).chapters);
    CHECK_EQUAL(2, player.chapters.step);
    CHECK_EQUAL(1066666, chapter_start_ms(&player.chapters, 1));
    CHECK_EQUAL(1066666, chapter_start_ms(&player.chapters, 2));
}

static void a_spoken_file_with_a_sheet_has_its_chapters(void)
{
    standard_cues();
    start(true);
    play(BOOK_PATH);
    PlayerStatus status = player_status(&player);
    CHECK(status.spoken);
    CHECK_EQUAL(2, status.chapters);
    CHECK_EQUAL(600000, chapter_start_ms(&player.chapters, 1));
}

int main(void)
{
    build_library();
    static const TestCase cases[] = {
        TEST_CASE(a_cue_album_plays_its_tracks_as_chapters),
        TEST_CASE(a_track_without_a_sheet_has_no_chapters),
        TEST_CASE(without_cues_bin_a_cue_album_has_no_chapters),
        TEST_CASE(a_sheet_with_another_count_is_not_used),
        TEST_CASE(a_long_track_coarsens_the_step_but_keeps_order),
        TEST_CASE(a_spoken_file_with_a_sheet_has_its_chapters),
    };
    int result = test_run_all(cases, TEST_CASE_COUNT(cases));
    free(library_bytes);
    return result;
}
