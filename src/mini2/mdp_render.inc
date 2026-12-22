/* The ordinary Mode 5 fetchers leave two unmerged planes in linebuf.
 * MDP adds an affine sampler, scaled objects and a seventh colour bit.
 * Keep the regular output path for borders, captures and filters. */
static PIXEL_OUT_T mdp_palette[256];

void mdp_palette_entry(unsigned index, unsigned rgb)
{
  mdp_palette[index] = pixel_lut[0][rgb];
  mdp_palette[index+128] = pixel_lut[1][rgb];
}

static inline unsigned mdp_vword(unsigned word)
{
  return (word & 0x8000) ? kr_mdp->video[word & 0x7fff] : ((uint16 *)vram)[word & 0x7fff];
}

static void mdp_affine(unsigned line, unsigned plane, int left, int end)
{
  static const unsigned bits[] = {5,6,0,7};
  unsigned ctrl = kr_mdp->control[plane];
  unsigned entry = ((ctrl & 31) << 11) + ((ctrl & 32) ? line * 8 : 0);
  unsigned pitch = bits[reg[16] & 3];
  unsigned base = plane ? (reg[4] & 7) << 12 : (reg[2] & 56) << 9;
  int xmax = (8 << pitch) - 1, ymax = (8 << bits[(reg[16] >> 4) & 3]) - 1;
  int dx = (int16)mdp_vword(entry), dy = (int16)mdp_vword(entry+1);
  uint32 fx = (mdp_vword(entry+4) << 16) | mdp_vword(entry+5);
  uint32 fy = (mdp_vword(entry+6) << 16) | mdp_vword(entry+7);
  uint8 *dest = &linebuf[1-plane][32];
  int x;
  if (!(ctrl & 32))
  {
    fx += line * (int16)mdp_vword(entry+2) + left * dx;
    fy += line * (int16)mdp_vword(entry+3) + left * dy;
  }
  for (x = left; x < end; ++x, fx += dx, fy += dy)
  {
    int u = (int32)fx >> 12, v = (int32)fy >> 12;
    unsigned tile;
    if (ctrl & 64) { u &= xmax; v &= ymax; }
    else
    {
      u = u < 0 ? 0 : (u > xmax ? xmax : u);
      v = v < 0 ? 0 : (v > ymax ? ymax : v);
    }
    tile = mdp_vword(base | ((v >> 3) << pitch) | (u >> 3));
    dest[x] = ((tile >> 9) & 0x70) | bg_pattern_cache[((tile & 0x1fff) << 6) | ((v & 7) << 3) | (u & 7)];
  }
}

static void mdp_objects(unsigned line, uint8 *out, int width)
{
  /* Pixel centres sampled when an 8-pixel pattern shrinks. */
  static const uint8 sample[8][7] = {
    {0}, {4}, {2,6}, {1,4,6}, {1,3,5,7}, {0,2,4,5,7},
    {0,2,3,4,6,7}, {0,1,2,4,5,6,7}
  };
  unsigned table = (reg[5] & 127) << 8, link = 0;
  unsigned control = kr_mdp->control[4], scale = control & 128;
  uint32 visited[4] = {0};
  uint8 selected[128];
  unsigned count = 0, index;
  unsigned budget = config.no_sprite_limit ? 512 : width / 8;
  unsigned limit = config.no_sprite_limit ? 128 : width / 16;
  while (!(visited[link >> 5] & (1u << (link & 31))))
  {
    unsigned base = table | (link << 2);
    unsigned shape = mdp_vword(base + 1), xpos = mdp_vword(base + 3);
    unsigned trans = ((control & 31) << 11) + ((xpos >> 9) << 3);
    unsigned sy = scale ? (mdp_vword(trans + 3) & 32767) >> 6 : 64;
    unsigned rows = 1 + ((shape >> 8) & 3), cols = 1 + ((shape >> 10) & 3);
    unsigned y = (line + 128 - mdp_vword(base)) & 1023;
    visited[link >> 5] |= 1u << (link & 31);
    if (y < rows * sy / 8)
    {
      if (!(xpos & 511)) break;
      selected[count++] = link;
      if (count == limit || cols >= budget) break;
      budget -= cols;
    }
    link = shape & 127;
  }
  /* M2 charges full source widths even when a sprite is reduced or
   * clipped. Its final selected object sees the residual budget, also
   * when the chain ends naturally (39 columns out of 40 is observable). */
  for (index = 0; index < count; ++index)
  {
    unsigned base = table | (selected[index] << 2);
    unsigned shape = mdp_vword(base + 1), xpos = mdp_vword(base + 3);
    unsigned trans = ((control & 31) << 11) + ((xpos >> 9) << 3);
    unsigned sy = scale ? (mdp_vword(trans + 3) & 32767) >> 6 : 64;
    unsigned rows = 1 + ((shape >> 8) & 3), cols = 1 + ((shape >> 10) & 3);
    unsigned y = (line + 128 - mdp_vword(base)) & 1023;
    unsigned sx, attr, cell, bank, reverse;
    unsigned cells = index + 1 == count && budget < cols ? budget : cols;
    int x = (int)(xpos & 511) - 128;
    sx = scale ? (mdp_vword(trans) & 32767) >> 6 : 64;
    if (sx > 64) sx = 64;
    y = (y << 6) / sy;
    attr = mdp_vword(base + 2);
    attr = (attr + ((attr & 0x1000) ? rows - 1 - (y >> 3) : (y >> 3))) & 0xffff;
    reverse = attr & 0x800;
    bank = scale ? (shape & 0x1000) << 3 : 0;
    for (cell = 0; cell < cells; ++cell, attr += rows)
    {
      unsigned pal = ((attr >> 9) & 48) | ((attr >> 8) & 128) | ((scale && (shape & 0x4000)) ? 64 : 0);
      unsigned col = reverse ? cols - cell - 1 : cell;
      int left = x + (int)(col * sx / 8);
      int len = (int)((col + 1) * sx / 8) - (int)(col * sx / 8);
      unsigned row = bank | ((attr & 2047) << 4) | (((y & 7) ^ ((attr & 0x1000) ? 7 : 0)) << 1);
      unsigned pattern;
      int k;
      if (!len || (left < 0 && len < 8) || left >= width) continue;
      pattern = (mdp_vword(row) << 16) | mdp_vword(row+1);
      for (k = left < 0 ? -left : 0; k < len && left + k < width; ++k)
      {
        unsigned u = len == 8 ? k : sample[len][k];
        unsigned value = (pattern >> (4 * ((attr & 0x800) ? u : 7-u))) & 15;
        if (value && !out[left+k]) out[left+k] = pal | value;
      }
    }
  }
}

static void mdp_render_line(int line)
{
  uint8 sprites[320] = {0};
  uint8 *a = &linebuf[1][32], *b = &linebuf[0][32];
  int width = bitmap.viewport.w, x;
  unsigned back = reg[7] & 127;
  int edge = (reg[17] & 31) << 4;
  int right = reg[17] & 128;
  int window = (line >= ((reg[18] & 31) << 3)) == (reg[18] >> 7);
  if (width > 320 || width <= 0) return;
  if (edge > width) edge = width;
  if (kega_sprite_hint_active) memset(kega_sprite_hint_line, 0, sizeof(kega_sprite_hint_line));
  if ((reg[1] & 64) && !(reg[0] & 1))
  {
    if (bg_list_index)
    {
      update_bg_pattern_cache(bg_list_index);
      bg_list_index = 0;
    }
    render_bg(line);
    if ((kr_mdp->control[0] & 128) && !window && !(kega_debug_video_mask & 1))
      mdp_affine(line, 0, right ? 0 : edge, right ? edge : width);
    if ((kr_mdp->control[1] & 128) && !(kega_debug_video_mask & 2))
      mdp_affine(line, 1, 0, width);
    if (!(kega_debug_video_mask & 8)) mdp_objects(line, sprites, width);
    for (x = 0; x < width; ++x)
    {
      unsigned fg = a[x], bg = b[x], obj = sprites[x];
      unsigned high = (fg | bg) & 64;
      unsigned top = (fg & 15) && ((fg & 64) || !(bg & 64) || !(bg & 15)) ? fg : bg;
      unsigned color = (top & 15) ? (top & 63) : back;
      unsigned visible = obj && ((obj & 128) || !(top & 64) || !(top & 15));
      if (visible && kega_sprite_hint_active) kega_sprite_hint_line[32 + x] = 1;
      if (!(reg[12] & 8)) color = (visible ? obj : color) | 128;
      else
      {
        if (high) color |= 128;
        if (visible)
        {
          if ((obj & 62) == 62) color = (obj & 1) ? color & 127 : color ^ 128;
          else color = obj | (color & 128);
        }
      }
      b[x] = color;
    }
  }
  else memset(b, back | 128, width);
  memset(b - bitmap.viewport.x, back | 128, bitmap.viewport.x);
  memset(b + width, back | 128, bitmap.viewport.x);
  remap_line(line);
}
