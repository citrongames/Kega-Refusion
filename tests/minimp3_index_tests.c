/* Original index fixture: allocation failure followed by a retry. */
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
static int fail_next_allocation;
static void *test_realloc(void *ptr, size_t size)
{
    if (fail_next_allocation) { fail_next_allocation = 0; return NULL; }
    return realloc(ptr, size);
}
#define realloc test_realloc
#define MINIMP3_IMPLEMENTATION
#include "minimp3_ex.h"
#undef realloc

int main(void)
{
    mp3dec_ex_t decoder = {0};
    mp3dec_frame_info_t info = {0};
    unsigned char frame[4] = {0xff, 0xfb, 0x90, 0};
    /* Skip VBR discovery and PCM decoding; exercise the real index allocator. */
    decoder.start_offset = 1;
    decoder.buffer_samples = 1;
    info.channels = 2;
    info.hz = 44100;
    info.layer = 3;
    fail_next_allocation = 1;
    assert(mp3dec_load_index(&decoder, frame, 4, 0, 4, 0, &info) == MP3D_E_MEMORY);
    assert(!fail_next_allocation && !decoder.index.frames && !decoder.index.capacity);
    assert(mp3dec_load_index(&decoder, frame, 4, 0, 4, 0, &info) == 0);
    assert(decoder.index.frames && decoder.index.num_frames == 1);
    mp3dec_frame_t *original = decoder.index.frames;
    decoder.index.num_frames = decoder.index.capacity;
    size_t capacity = decoder.index.capacity;
    fail_next_allocation = 1;
    assert(mp3dec_load_index(&decoder, frame, 4, 0, 4, 4, &info) == MP3D_E_MEMORY);
    assert(decoder.index.frames == original && decoder.index.capacity == capacity);
    assert(mp3dec_load_index(&decoder, frame, 4, 0, 4, 4, &info) == 0);
    assert(decoder.index.num_frames == capacity + 1);
    free(decoder.index.frames);
    puts("minimp3: initial allocation and growth failures preserve retryable index");
    return 0;
}
