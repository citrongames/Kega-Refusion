/* Generated data only. No commercial cartridge is required. */
#include <stdio.h>
#include <string.h>
#include <zlib.h>
#include "../src/mini2/cartridge.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main(void)
{
  uint8_t input[0x208] = {0}, rom[sizeof(input)];
  Mini2Word changes[] = {{0x200, 1, 0xffff}, {0x206, 2, 0x4321}};
  Mini2Profile test = {sizeof(input), 0, 0x1234, 3, changes, 2};
  size_t i, j;
  mini2_store(input + 0x18e, test.header);
  mini2_store(input + 0x200, 1);
  mini2_store(input + 0x206, 2);
  test.crc = crc32(0, input, sizeof(input));

  /* An unrelated edit, wrong original word or bad table entry must never
   * leave a partially restored cartridge, even at the last site. */
  memcpy(rom, input, sizeof(rom));
  rom[0x202] = 1;
  CHECK(!mini2_apply(rom, sizeof(rom), &test));
  rom[0x202] = 0;
  CHECK(!memcmp(input, rom, sizeof(rom)));
  changes[1].source = 0;
  CHECK(!mini2_apply(rom, sizeof(rom), &test));
  changes[1].source = 2;
  changes[1].offset = sizeof(rom);
  CHECK(!mini2_apply(rom, sizeof(rom), &test));
  changes[1].offset = 0x206;
  CHECK(!mini2_apply(rom, sizeof(rom)-1, &test));
  CHECK(!memcmp(input, rom, sizeof(rom)));

  for (i = 0; i < 2; ++i)
  {
    memcpy(rom, input, sizeof(rom));
    if (i) mini2_store(rom + 0x18e, test.sum);
    CHECK(mini2_apply(rom, sizeof(rom), &test));
    CHECK(mini2_word(rom + 0x200) == 0xffff);
    CHECK(mini2_word(rom + 0x206) == 0x4321);
    CHECK(mini2_word(rom + 0x18e) == (i ? 0x4320 : test.header));
    CHECK(!mini2_apply(rom, sizeof(rom), &test));
  }
  mini2_prepare(input, sizeof(input));
  CHECK(mini2_word(input + 0x200) == 1);

  for (i = 0; i < sizeof(mini2_profiles)/sizeof(mini2_profiles[0]); ++i)
  {
    const Mini2Profile *p = &mini2_profiles[i];
    CHECK(p->count && p->size >= 0x200);
    for (j = 0; j < i; ++j) CHECK(p->crc != mini2_profiles[j].crc);
    for (j = 0; j < p->count; ++j)
    {
      const Mini2Word *w = &p->words[j];
      CHECK(w->source != w->replacement);
      CHECK(!(w->offset & 1) && w->offset >= 0x200 && w->offset <= p->size - 2);
      CHECK(!j || p->words[j-1].offset < w->offset);
    }
  }
  return 0;
}
