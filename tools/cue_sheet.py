"""CUE sheets, read the way the player's library scan reads them (src/library/cue_sheet.c)."""

import struct
from dataclasses import dataclass, field

TRACKS = 99
POOL = 4096
FRAMES_PER_SECOND = 75
TEXT_CAPACITY = 256
NUMBER_LIMIT = 10000
NO_FILE = 0xFF
SUFFIX = ".cue"
GAPS = " \t"
ASCII_FOLD = str.maketrans("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "abcdefghijklmnopqrstuvwxyz")

STORE_MAGIC = b"ECUE"
STORE_VERSION = 1
STORE_HEADER = struct.Struct("<4sHHII")
STORE_SLOT = struct.Struct("<II")
STORE_SLOTS = 4096
STORE_DATA = STORE_HEADER.size + STORE_SLOTS * STORE_SLOT.size
STORE_BYTES = 1024 * 1024
ENTRY_HEAD = struct.Struct("<HH")
ENTRY_GAP = struct.Struct("<H")
ENTRY_ROW = struct.Struct("<IIII")

ALBUM_FIELDS = ("title", "performer", "date", "genre", "disc")
REM_FIELDS = {"date": "date", "genre": "genre", "discnumber": "disc"}


@dataclass
class CueTrack:
    number: int
    file: int = NO_FILE
    start: int = None
    pregap: int = None
    title: str = ""
    performer: str = ""


@dataclass
class CueSheet:
    text: bool
    album: dict = field(default_factory=lambda: dict.fromkeys(ALBUM_FIELDS, ""))
    tracks: list = field(default_factory=list)


def decode(data):
    try:
        return data.decode("utf-8-sig"), True
    except UnicodeDecodeError:
        return data.decode("cp1252", errors="replace"), False


def lines(text):
    for line in text.splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            yield line


def folded(text):
    return text.translate(ASCII_FOLD)


def split_word(text):
    end = 0
    while end < len(text) and text[end] not in GAPS:
        end += 1
    return text[:end], text[end:].lstrip(GAPS)


def value_of(rest):
    if rest.startswith('"'):
        return rest[1:].split('"', 1)[0]
    return rest


def file_name_of(rest):
    if rest.startswith('"'):
        return value_of(rest)
    cut = len(rest)
    while cut and rest[cut - 1] not in GAPS:
        cut -= 1
    while cut and rest[cut - 1] in GAPS:
        cut -= 1
    return rest[:cut] if cut else rest


def stem_of(name):
    dot = name.rfind(".")
    return name[:dot] if dot >= 1 else name


def same_stem(file_name, audio_name):
    base = file_name[max(file_name.rfind("/"), file_name.rfind("\\")) + 1:]
    return folded(stem_of(base)) == folded(stem_of(audio_name))


def number_of(text):
    if not text or any(character not in "0123456789" for character in text):
        return None
    number = 0
    for character in text:
        number = number * 10 + int(character) if number < NUMBER_LIMIT else number
    return number


def time_of(text):
    parts = [number_of(part) for part in text.split(":")]
    if len(parts) != 3 or None in parts or parts[1] >= 60 or parts[2] >= FRAMES_PER_SECOND:
        return None
    return (parts[0] * 60 + parts[1]) * FRAMES_PER_SECOND + parts[2]


def is_space(character):
    return character.isspace()


def bounded_text(text):
    """The player keeps a tag in 255 bytes, trimmed, after the same clean-up as tags."""
    kept, length, content_end, started = [], 0, 0, False
    for character in text:
        if character == "\0" or (not started and is_space(character)):
            continue
        size = len(character.encode("utf-8"))
        if length + size >= TEXT_CAPACITY:
            continue
        kept.append(character)
        length += size
        started = True
        if not is_space(character):
            content_end = len(kept)
    return "".join(kept[:content_end])


class Parse:
    def __init__(self, sheet, audio_name, named, clean):
        self.sheet = sheet
        self.audio_name = audio_name
        self.named = named
        self.clean = clean
        self.files = 0
        self.current_file = NO_FILE
        self.matched = NO_FILE
        self.gap_file = NO_FILE
        self.gap = 0
        self.album_done = False
        self.taking = False
        self.used = 1

    def keep_text(self, value):
        text = bounded_text(self.clean(value))
        size = len(text.encode("utf-8"))
        if size == 0 or self.used + size + 1 > POOL:
            return ""
        self.used += size + 1
        return text

    def take_file(self, rest):
        if self.files < NO_FILE:
            self.current_file = self.files
            self.files += 1
        if self.matched == NO_FILE and same_stem(file_name_of(rest), self.audio_name):
            self.matched = self.current_file

    def take_track(self, rest):
        self.album_done = True
        number = number_of(split_word(rest)[0])
        self.taking = len(self.sheet.tracks) < TRACKS and number is not None
        if self.taking:
            self.sheet.tracks.append(CueTrack(number=min(number, 255)))
            self.gap_file = NO_FILE

    def take_index(self, rest):
        which_text, after = split_word(rest)
        which = number_of(which_text)
        frames = time_of(split_word(after)[0])
        if not self.taking or which is None or frames is None:
            return
        track = self.sheet.tracks[-1]
        if which == 0:
            self.gap = frames
            self.gap_file = self.current_file
        elif which == 1 and track.start is None:
            track.start = frames
            track.file = self.current_file
            track.pregap = self.gap if self.gap_file == self.current_file else frames

    def text_target(self, command, rest):
        sheet = self.sheet
        track = sheet.tracks[-1] if self.taking else None
        if command in ("title", "performer"):
            if not self.album_done:
                return sheet.album, command, rest
            return (None, None, rest) if track is None else (track, command, rest)
        if self.album_done or command != "rem":
            return None, None, rest
        key, after = split_word(rest)
        name = REM_FIELDS.get(folded(key))
        return (sheet.album, name, after) if name else (None, None, after)

    def take_line(self, line):
        word, rest = split_word(line)
        command = folded(word)
        if command == "file":
            self.take_file(rest)
        elif command == "track":
            self.take_track(rest)
        elif command == "index":
            self.take_index(rest)
        elif self.sheet.text:
            target, name, rest = self.text_target(command, rest)
            if target is None:
                return
            if isinstance(target, dict):
                if not target[name]:
                    target[name] = self.keep_text(value_of(rest))
            elif not getattr(target, name):
                setattr(target, name, self.keep_text(value_of(rest)))

    def choose(self):
        wanted = 0 if self.files == 1 and self.named else self.matched
        kept = [track for track in self.sheet.tracks
                if wanted != NO_FILE and track.file == wanted and track.start is not None]
        if any(later.start < earlier.start for earlier, later in zip(kept, kept[1:])):
            kept = []
        self.sheet.tracks = kept


def read_sheet(data, audio_name, named=True, clean=str):
    """The sheet's tracks for audio_name, or None when it has none for it."""
    text, utf8 = decode(data)
    sheet = CueSheet(text=utf8)
    parse = Parse(sheet, audio_name, named, clean)
    for line in lines(text):
        parse.take_line(line)
    parse.choose()
    return sheet if sheet.tracks else None


def is_cue(name):
    return len(name) > len(SUFFIX) and folded(name[-len(SUFFIX):]) == SUFFIX


def names_audio(cue_name, audio_name):
    prefix = cue_name[:-len(SUFFIX)]
    return prefix in (audio_name, stem_of(audio_name))


def sheet_for(cue_names, audio_name):
    """Of a folder's .cue names in name order, the one that goes with audio_name."""
    for name in cue_names:
        if names_audio(name, audio_name):
            return name
    return cue_names[0] if len(cue_names) == 1 else None


def text_size(text):
    return len(text.encode("utf-8")) + 1 if text else 0


def rows_at(count):
    return (ENTRY_HEAD.size + count * ENTRY_GAP.size + 3) & ~3


def step_of(sheet):
    starts = [0] + [track.start for track in sheet.tracks]
    return max(later - earlier for earlier, later in zip(starts, starts[1:])) // 0xFFFF + 1


def entry_bytes(sheet):
    """An entry: the player's chapter table (count, step and gaps in step frames), then a row
    per track (start and pregap in CUE frames, title and performer offsets), then the texts."""
    count = len(sheet.tracks)
    step = step_of(sheet)
    units = [0] + [track.start // step for track in sheet.tracks]
    rows = bytearray(ENTRY_HEAD.pack(count, step))
    for earlier, later in zip(units, units[1:]):
        rows += ENTRY_GAP.pack(later - earlier)
    rows += bytes(rows_at(count) - len(rows))
    texts = bytearray()
    at = rows_at(count) + count * ENTRY_ROW.size
    for track in sheet.tracks:
        places = []
        for text in (track.title, track.performer):
            places.append(at + len(texts) if text else 0)
            if text:
                texts += text.encode("utf-8") + b"\0"
        rows += ENTRY_ROW.pack(track.start, track.pregap, *places)
    return bytes(rows + texts)


class CueStore:
    """cues.bin: chapter lists of the tracks that have a CUE sheet, keyed by path hash."""

    def __init__(self, capacity=STORE_BYTES):
        self.capacity = capacity
        self.slots = []
        self.body = bytearray()

    def add(self, path_hash, sheet):
        entry = entry_bytes(sheet)
        offset = STORE_DATA + len(self.body)
        if len(self.slots) >= STORE_SLOTS or offset + len(entry) > self.capacity:
            return False
        self.slots.append((path_hash, offset))
        self.body += entry
        return True

    def encode(self):
        header = STORE_HEADER.pack(STORE_MAGIC, STORE_VERSION, STORE_HEADER.size, len(self.slots),
                                   STORE_SLOTS)
        index = b"".join(STORE_SLOT.pack(*slot) for slot in self.slots)
        index += bytes(STORE_SLOTS * STORE_SLOT.size - len(index))
        return header + index + bytes(self.body)
