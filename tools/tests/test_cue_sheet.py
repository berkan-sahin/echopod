import struct
import sys
import unittest
from pathlib import Path

TOOLS_DIRECTORY = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS_DIRECTORY))

import cue_sheet

ALBUM = ("﻿REM GENRE \"Progressive Rock\"\r\n"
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
         "    INDEX 01 03:56:01\r\n").encode("utf-8")

SPLIT = ("TITLE Split\n"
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
         "INDEX 01 00:00:00\n").encode("utf-8")


class CueSheetTest(unittest.TestCase):
    def test_a_whole_album_sheet_gives_its_fields_and_tracks(self):
        sheet = cue_sheet.read_sheet(ALBUM, "Album.flac")
        self.assertTrue(sheet.text)
        self.assertEqual({"title": "The Dark Side of the Moon", "performer": "Pink Floyd",
                          "date": "1973", "genre": "Progressive Rock", "disc": "2"}, sheet.album)
        self.assertEqual([(1, 0, 0, "Speak to Me", ""),
                          (2, (60 + 7) * 75 + 32, (60 + 5) * 75 + 70, "Breathe",
                           "Pink Floyd & Friends"),
                          (3, (3 * 60 + 56) * 75 + 1, (3 * 60 + 56) * 75 + 1, "On the Run", "")],
                         [(track.number, track.start, track.pregap, track.title, track.performer)
                          for track in sheet.tracks])

    def test_an_entry_holds_the_rows_and_their_texts(self):
        entry = cue_sheet.entry_bytes(cue_sheet.read_sheet(ALBUM, "Album.flac"))
        texts = b"Speak to Me\0Breathe\0Pink Floyd & Friends\0On the Run\0"
        self.assertEqual(12 + 3 * 16 + len(texts), len(entry))
        self.assertEqual((3, 1, 0, 5057, 12644, 0), struct.unpack_from("<6H", entry))
        first = 12 + 3 * 16
        self.assertEqual((0, 0, first, 0), struct.unpack_from("<IIII", entry, 12))
        self.assertEqual(((60 + 7) * 75 + 32, (60 + 5) * 75 + 70, first + 12, first + 20),
                         struct.unpack_from("<IIII", entry, 28))
        self.assertEqual(texts, entry[first:])

    def test_several_files_take_the_tracks_of_the_matching_one(self):
        sheet = cue_sheet.read_sheet(SPLIT, "02 - Song.flac")
        self.assertEqual([(2, 0, 0, "Song"), (3, (3 * 60 + 2) * 75, 3 * 60 * 75, "")],
                         [(track.number, track.start, track.pregap, track.title)
                          for track in sheet.tracks])
        intro = cue_sheet.read_sheet(SPLIT, "01 - Intro.flac")
        self.assertEqual(["Intro"], [track.title for track in intro.tracks])
        self.assertEqual("Split", intro.album["title"])
        self.assertIsNone(cue_sheet.read_sheet(SPLIT, "04 - Other.flac"))

    def test_a_single_file_sheet_named_after_the_file_fits_any_file_name(self):
        text = (b"file CDImage.wav WAVE\ntrack 1 audio\nindex 1 0:0:0\ntrack 2 audio\n"
                b"title Unquoted title here\nindex 1 120:30:74\n")
        sheet = cue_sheet.read_sheet(text, "Something else.flac")
        self.assertEqual([0, (120 * 60 + 30) * 75 + 74], [track.start for track in sheet.tracks])
        self.assertEqual("Unquoted title here", sheet.tracks[1].title)
        self.assertIsNone(cue_sheet.read_sheet(text, "Something else.flac", named=False))
        self.assertIsNotNone(cue_sheet.read_sheet(text, "CDImage.flac", named=False))

    def test_windows_1252_keeps_the_times_and_drops_the_text(self):
        text = (b"PERFORMER \"Bj\xf6rk\"\nTITLE \"Vespertine\"\nFILE \"x.wav\" WAVE\nTRACK 01 AUDIO\n"
                b"TITLE \"Hidden Place\"\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 05:28:00\n")
        sheet = cue_sheet.read_sheet(text, "x.flac")
        self.assertFalse(sheet.text)
        self.assertEqual("", sheet.album["performer"])
        self.assertEqual(["", ""], [track.title for track in sheet.tracks])
        self.assertEqual(8 + 2 * 16, len(cue_sheet.entry_bytes(sheet)))

    def test_times_out_of_order_reject_the_sheet(self):
        text = b"FILE a.wav WAVE\nTRACK 01 AUDIO\nINDEX 01 02:00:00\nTRACK 02 AUDIO\nINDEX 01 01:00:00\n"
        self.assertIsNone(cue_sheet.read_sheet(text, "a.flac"))

    def test_broken_lines_are_skipped(self):
        text = (b"TITLE\nTITLE \"First\"\nTITLE \"Second\"\nREM\nFILE a.wav WAVE\nTRACK xx AUDIO\n"
                b"INDEX 01 00:00:00\nTRACK 01 AUDIO\nINDEX 01 00:61:00\nINDEX 01 00:00:75\n"
                b"INDEX 01 1:2\nINDEX 01 00:00:00\nINDEX 01 00:09:00\nTRACK 02 AUDIO\n"
                b"TRACK 03 AUDIO\nINDEX 01 00:10:00\n")
        sheet = cue_sheet.read_sheet(text, "a.flac")
        self.assertEqual("First", sheet.album["title"])
        self.assertEqual([(1, 0), (3, 750)], [(track.number, track.start) for track in sheet.tracks])

    def test_a_sheet_without_files_has_no_tracks(self):
        self.assertIsNone(cue_sheet.read_sheet(b"TRACK 01 AUDIO\nINDEX 01 00:00:00\n", "a.flac"))
        self.assertIsNone(cue_sheet.read_sheet(b"", "a.flac"))

    def test_at_most_99_tracks_are_kept(self):
        text = "FILE a.wav WAVE\n" + "".join(
            f"TRACK {track} AUDIO\nINDEX 01 {track}:00:00\n" for track in range(1, 121))
        sheet = cue_sheet.read_sheet(text.encode(), "a.flac")
        self.assertEqual(99, len(sheet.tracks))
        self.assertEqual(99 * 60 * 75, sheet.tracks[98].start)

    def test_names_pick_the_sheet(self):
        self.assertTrue(cue_sheet.is_cue("Album.cue"))
        self.assertTrue(cue_sheet.is_cue("Album.CUE"))
        self.assertFalse(cue_sheet.is_cue(".cue"))
        self.assertFalse(cue_sheet.is_cue("Album.cue.txt"))
        self.assertTrue(cue_sheet.names_audio("Album.cue", "Album.flac"))
        self.assertTrue(cue_sheet.names_audio("Album.flac.Cue", "Album.flac"))
        self.assertFalse(cue_sheet.names_audio("album.cue", "Album.flac"))
        self.assertFalse(cue_sheet.names_audio("Alb.cue", "Album.flac"))
        self.assertEqual("B.cue", cue_sheet.sheet_for(["A.cue", "B.cue"], "B.flac"))
        self.assertEqual("Only.cue", cue_sheet.sheet_for(["Only.cue"], "B.flac"))
        self.assertIsNone(cue_sheet.sheet_for(["A.cue", "C.cue"], "B.flac"))

    def test_text_is_bounded_like_a_tag(self):
        self.assertEqual("a" * 255, cue_sheet.bounded_text("  " + "a" * 300))
        self.assertEqual("x" * 254 + "y", cue_sheet.bounded_text("x" * 254 + "é" + "y  "))

    def test_the_store_lists_entries_after_a_fixed_index(self):
        store = cue_sheet.CueStore()
        sheet = cue_sheet.read_sheet(ALBUM, "Album.flac")
        self.assertTrue(store.add(0x12345678, sheet))
        data = store.encode()
        self.assertEqual((b"ECUE", 1, 16, 1, 4096), cue_sheet.STORE_HEADER.unpack_from(data))
        self.assertEqual((0x12345678, cue_sheet.STORE_DATA),
                         cue_sheet.STORE_SLOT.unpack_from(data, 16))
        self.assertEqual(cue_sheet.entry_bytes(sheet), data[cue_sheet.STORE_DATA:])
        full = cue_sheet.CueStore(capacity=cue_sheet.STORE_DATA + 10)
        self.assertFalse(full.add(1, sheet))


if __name__ == "__main__":
    unittest.main()
