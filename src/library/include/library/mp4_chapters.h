#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "library/byte_source.h"

enum {
    MP4_CHAPTERS_MAX = 255,
    CHAPTERS_KEPT = 160,
    CHAPTER_FRAMES_PER_SECOND = 75
};

typedef struct Chapters {
    uint16_t count;
    uint16_t step;
    uint16_t gaps[CHAPTERS_KEPT];
} Chapters;

bool mp4_chapters_read(Chapters *chapters, ByteSource source, uint32_t size);
uint32_t chapter_start_ms(const Chapters *chapters, uint16_t index);
uint16_t chapter_at(const Chapters *chapters, uint32_t position_ms);
