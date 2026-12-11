#include <stdio.h>
#include <string.h>

#include "check.h"
#include "library/cue_sheet.h"
#include "memory_source.h"

enum {
    OUTPUT_CAPACITY = 2048,
    STAGING = 16
};

static CueSheet sheet;
static PlaylistReader reader;
static char line[PLAYLIST_ENTRY_CAPACITY];

static bool read_named(const char *text, const char *audio, bool named)
{
    MemorySource memory = {.bytes = (const uint8_t *)text, .size = (uint32_t)strlen(text)};
    return cue_sheet_read(&sheet, &reader, memory_source(&memory), memory.size, audio, named, line,
                          sizeof line);
}

static bool read_sheet(const char *text, const char *audio)
{
    return read_named(text, audio, true);
}

static const char *text_at(uint16_t offset)
{
    return sheet.pool + offset;
}

static void check_text(const char *wanted, uint16_t offset)
{
    CHECK(offset != 0 || wanted[0] == '\0');
    CHECK_EQUAL(0, strcmp(wanted, text_at(offset)));
}

static const char ALBUM[] = "\xef\xbb\xbfREM GENRE \"Progressive Rock\"\r\n"
                            "REM DATE 1973\r\n"
                            "REM DISCNUMBER 2\r\n"
                            "REM COMMENT \"ExactAudioCopy v1.6\"\r\n"
                            "PERFORMER \"Pink Floyd\"\r\n"
                            "TITLE \"The Dark Side of the Moon\"\r\n"
                            "FILE \"Pink Floyd - The Dark Side of the Moon.wav\" WAVE\r\n"
                            "  TRACK 01 AUDIO\r\n"
                            "    TITLE \"Speak to Me\"\r\n"
                            "    INDEX 01 00:00:00\r\n"
                            "  TRACK 02 AUDIO\r\n"
                            "    TITLE \"Breathe\"\r\n"
                            "    PERFORMER \"Pink Floyd & Friends\"\r\n"
                            "    REM DATE 1999\r\n"
                            "    INDEX 00 01:05:70\r\n"
                            "    INDEX 01 01:07:32\r\n"
                            "  TRACK 03 AUDIO\r\n"
                            "    TITLE \"On the Run\"\r\n"
                            "    INDEX 01 03:56:01\r\n";

static void a_whole_album_sheet_gives_its_fields_and_tracks(void)
{
    CHECK(read_sheet(ALBUM, "Album.flac"));
    CHECK(sheet.text);
    CHECK_EQUAL(3, sheet.count);
    check_text("The Dark Side of the Moon", sheet.album[CUE_TITLE]);
    check_text("Pink Floyd", sheet.album[CUE_PERFORMER]);
    check_text("1973", sheet.album[CUE_DATE]);
    check_text("Progressive Rock", sheet.album[CUE_GENRE]);
    check_text("2", sheet.album[CUE_DISC]);
    CHECK_EQUAL(1, sheet.tracks[0].number);
    CHECK_EQUAL(0, sheet.tracks[0].start);
    CHECK_EQUAL(0, sheet.tracks[0].pregap);
    check_text("Speak to Me", sheet.tracks[0].title);
    CHECK_EQUAL(0, sheet.tracks[0].performer);
    CHECK_EQUAL((1 * 60 + 7) * 75 + 32, sheet.tracks[1].start);
    CHECK_EQUAL((1 * 60 + 5) * 75 + 70, sheet.tracks[1].pregap);
    check_text("Breathe", sheet.tracks[1].title);
    check_text("Pink Floyd & Friends", sheet.tracks[1].performer);
    CHECK_EQUAL(3, sheet.tracks[2].number);
    CHECK_EQUAL((3 * 60 + 56) * 75 + 1, sheet.tracks[2].start);
    CHECK_EQUAL(sheet.tracks[2].start, sheet.tracks[2].pregap);
}

static uint8_t output[OUTPUT_CAPACITY];

static bool write_output(void *context, uint32_t offset, const void *bytes, uint32_t length)
{
    (void)context;
    if (offset > OUTPUT_CAPACITY || length > OUTPUT_CAPACITY - offset) {
        return false;
    }
    memcpy(output + offset, bytes, length);
    return true;
}

static uint32_t u32_at(uint32_t offset)
{
    return (uint32_t)output[offset] | (uint32_t)output[offset + 1] << 8 |
           (uint32_t)output[offset + 2] << 16 | (uint32_t)output[offset + 3] << 24;
}

static void an_entry_holds_the_rows_and_their_texts(void)
{
    CHECK(read_sheet(ALBUM, "Album.flac"));
    uint32_t size = cue_sheet_entry_size(&sheet);
    uint32_t texts = sizeof "Speak to Me" + sizeof "Breathe" + sizeof "Pink Floyd & Friends" +
                     sizeof "On the Run";
    CHECK_EQUAL(12, cue_sheet_rows_at(3));
    CHECK_EQUAL(12 + 3 * CUE_ENTRY_ROW + texts, size);
    memset(output, 0xAA, sizeof output);
    uint8_t staging[STAGING];
    CHECK(cue_sheet_write(&sheet, (ByteSink){write_output, NULL}, 100, staging, sizeof staging));
    CHECK_EQUAL(3, output[100] | output[101] << 8);
    CHECK_EQUAL(1, output[102] | output[103] << 8);
    CHECK_EQUAL(0, output[104] | output[105] << 8);
    CHECK_EQUAL(5057, output[106] | output[107] << 8);
    CHECK_EQUAL(12644, output[108] | output[109] << 8);
    CHECK_EQUAL(0, output[110] | output[111] << 8);
    uint32_t rows = 100 + 12;
    uint32_t first_text = 12 + 3 * CUE_ENTRY_ROW;
    CHECK_EQUAL(sheet.tracks[1].start, u32_at(rows + CUE_ENTRY_ROW));
    CHECK_EQUAL(sheet.tracks[1].pregap, u32_at(rows + CUE_ENTRY_ROW + 4));
    CHECK_EQUAL(first_text, u32_at(rows + 8));
    CHECK_EQUAL(0, u32_at(rows + 12));
    uint32_t breathe = u32_at(rows + CUE_ENTRY_ROW + 8);
    uint32_t friends = u32_at(rows + CUE_ENTRY_ROW + 12);
    CHECK_EQUAL(first_text + sizeof "Speak to Me", breathe);
    CHECK_EQUAL(breathe + sizeof "Breathe", friends);
    CHECK_EQUAL(0, strcmp("Speak to Me", (const char *)output + 100 + first_text));
    CHECK_EQUAL(0, strcmp("Breathe", (const char *)output + 100 + breathe));
    CHECK_EQUAL(0, strcmp("Pink Floyd & Friends", (const char *)output + 100 + friends));
    CHECK_EQUAL(0, strcmp("On the Run", (const char *)output + 100 + u32_at(rows + 40)));
    CHECK_EQUAL(0xAA, output[100 + size]);
}

static const char SPLIT[] = "TITLE Split\n"
                            "FILE \"01 - Intro.flac\" WAVE\n"
                            "TRACK 01 AUDIO\n"
                            "TITLE Intro\n"
                            "INDEX 01 00:00:00\n"
                            "TRACK 02 AUDIO\n"
                            "TITLE Song\n"
                            "INDEX 00 02:10:00\n"
                            "FILE \"sub\\02 - SONG.wav\" WAVE\n"
                            "INDEX 01 00:00:00\n"
                            "TRACK 03 AUDIO\n"
                            "INDEX 00 03:00:00\n"
                            "INDEX 01 03:02:00\n"
                            "FILE \"03 - Outro.flac\" WAVE\n"
                            "TRACK 04 AUDIO\n"
                            "INDEX 01 00:00:00\n";

static void several_files_take_the_tracks_of_the_matching_one(void)
{
    CHECK(read_sheet(SPLIT, "02 - Song.flac"));
    CHECK_EQUAL(2, sheet.count);
    CHECK_EQUAL(2, sheet.tracks[0].number);
    check_text("Song", sheet.tracks[0].title);
    CHECK_EQUAL(0, sheet.tracks[0].start);
    CHECK_EQUAL(0, sheet.tracks[0].pregap);
    CHECK_EQUAL(3, sheet.tracks[1].number);
    CHECK_EQUAL((3 * 60 + 2) * 75, sheet.tracks[1].start);
    CHECK_EQUAL(3 * 60 * 75, sheet.tracks[1].pregap);
    CHECK(read_sheet(SPLIT, "01 - Intro.flac"));
    CHECK_EQUAL(1, sheet.count);
    check_text("Intro", sheet.tracks[0].title);
    check_text("Split", sheet.album[CUE_TITLE]);
    CHECK(!read_sheet(SPLIT, "04 - Other.flac"));
    CHECK_EQUAL(0, sheet.count);
}

static void a_single_file_sheet_named_after_the_file_fits_any_file_name(void)
{
    static const char TEXT[] = "file CDImage.wav WAVE\n"
                               "track 1 audio\n"
                               "index 1 0:0:0\n"
                               "track 2 audio\n"
                               "title Unquoted title here\n"
                               "index 1 120:30:74\n";
    CHECK(read_sheet(TEXT, "Something else.flac"));
    CHECK_EQUAL(2, sheet.count);
    CHECK_EQUAL((120 * 60 + 30) * 75 + 74, sheet.tracks[1].start);
    check_text("Unquoted title here", sheet.tracks[1].title);
    CHECK(!read_named(TEXT, "Something else.flac", false));
    CHECK(read_named(TEXT, "CDImage.flac", false));
}

static void windows_1252_keeps_the_times_and_drops_the_text(void)
{
    static const char TEXT[] = "PERFORMER \"Bj\xf6rk\"\n"
                               "TITLE \"Vespertine\"\n"
                               "FILE \"x.wav\" WAVE\n"
                               "TRACK 01 AUDIO\n"
                               "TITLE \"Hidden Place\"\n"
                               "INDEX 01 00:00:00\n"
                               "TRACK 02 AUDIO\n"
                               "INDEX 01 05:28:00\n";
    CHECK(read_sheet(TEXT, "x.flac"));
    CHECK(!sheet.text);
    CHECK_EQUAL(2, sheet.count);
    CHECK_EQUAL(0, sheet.album[CUE_PERFORMER]);
    CHECK_EQUAL(0, sheet.album[CUE_TITLE]);
    CHECK_EQUAL(0, sheet.tracks[0].title);
    CHECK_EQUAL(5 * 60 * 75 + 28 * 75, sheet.tracks[1].start);
    CHECK_EQUAL(8 + 2 * CUE_ENTRY_ROW, cue_sheet_entry_size(&sheet));
}

static void times_out_of_order_reject_the_sheet(void)
{
    static const char TEXT[] = "FILE a.wav WAVE\n"
                               "TRACK 01 AUDIO\n"
                               "INDEX 01 02:00:00\n"
                               "TRACK 02 AUDIO\n"
                               "INDEX 01 01:00:00\n";
    CHECK(!read_sheet(TEXT, "a.flac"));
}

static void broken_lines_are_skipped(void)
{
    static const char TEXT[] = "TITLE\n"
                               "TITLE \"First\"\n"
                               "TITLE \"Second\"\n"
                               "REM\n"
                               "FILE a.wav WAVE\n"
                               "TRACK xx AUDIO\n"
                               "INDEX 01 00:00:00\n"
                               "TRACK 01 AUDIO\n"
                               "INDEX 01 00:61:00\n"
                               "INDEX 01 00:00:75\n"
                               "INDEX 01 1:2\n"
                               "INDEX 01 00:00:00\n"
                               "INDEX 01 00:09:00\n"
                               "TRACK 02 AUDIO\n"
                               "TRACK 03 AUDIO\n"
                               "INDEX 01 00:10:00\n";
    CHECK(read_sheet(TEXT, "a.flac"));
    check_text("First", sheet.album[CUE_TITLE]);
    CHECK_EQUAL(2, sheet.count);
    CHECK_EQUAL(1, sheet.tracks[0].number);
    CHECK_EQUAL(0, sheet.tracks[0].start);
    CHECK_EQUAL(3, sheet.tracks[1].number);
    CHECK_EQUAL(750, sheet.tracks[1].start);
}

static void a_sheet_without_files_has_no_tracks(void)
{
    CHECK(!read_sheet("TRACK 01 AUDIO\nINDEX 01 00:00:00\n", "a.flac"));
    CHECK(!read_sheet("", "a.flac"));
}

static void at_most_99_tracks_are_kept(void)
{
    static char text[16384];
    size_t used = 0;
    used += (size_t)snprintf(text + used, sizeof text - used, "FILE a.wav WAVE\n");
    for (int track = 1; track <= 120; track++) {
        used += (size_t)snprintf(text + used, sizeof text - used,
                                 "TRACK %d AUDIO\nINDEX 01 %d:00:00\n", track, track);
    }
    CHECK(read_sheet(text, "a.flac"));
    CHECK_EQUAL(CUE_SHEET_TRACKS, sheet.count);
    CHECK_EQUAL(99 * 60 * 75, sheet.tracks[98].start);
}

static void names_pick_the_sheet(void)
{
    CHECK(cue_sheet_is_cue("Album.cue"));
    CHECK(cue_sheet_is_cue("Album.CUE"));
    CHECK(!cue_sheet_is_cue(".cue"));
    CHECK(!cue_sheet_is_cue("Album.cue.txt"));
    CHECK(cue_sheet_names_audio("Album.cue", "Album.flac"));
    CHECK(cue_sheet_names_audio("Album.flac.Cue", "Album.flac"));
    CHECK(!cue_sheet_names_audio("album.cue", "Album.flac"));
    CHECK(!cue_sheet_names_audio("Album 2.cue", "Album.flac"));
    CHECK(!cue_sheet_names_audio("Alb.cue", "Album.flac"));
}

int main(void)
{
    static const TestCase cases[] = {
        TEST_CASE(a_whole_album_sheet_gives_its_fields_and_tracks),
        TEST_CASE(an_entry_holds_the_rows_and_their_texts),
        TEST_CASE(several_files_take_the_tracks_of_the_matching_one),
        TEST_CASE(a_single_file_sheet_named_after_the_file_fits_any_file_name),
        TEST_CASE(windows_1252_keeps_the_times_and_drops_the_text),
        TEST_CASE(times_out_of_order_reject_the_sheet),
        TEST_CASE(broken_lines_are_skipped),
        TEST_CASE(a_sheet_without_files_has_no_tracks),
        TEST_CASE(at_most_99_tracks_are_kept),
        TEST_CASE(names_pick_the_sheet),
    };
    return test_run_all(cases, TEST_CASE_COUNT(cases));
}
