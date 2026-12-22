/*
 * Kega Refusion: isolated 32X video compositor, 2026.
 * Display decoding/priority rules adapted from PicoDrive pico/32x/draw.c:
 * (C) notaz, 2009,2010
 * (C) irixxxx, 2019-2026
 * Licensed under the accompanying noncommercial MAME-style LICENSE.
 * See PROVENANCE.md for donor revision, local changes and integration limits.
 */
#include "compositor.h"

static uint16_t bgr555_to_rgb565(uint16_t color)
{
    const unsigned green = (color >> 5) & 31u;
    /* Replicate the high green bit: full white stays 0xffff. Priority is
     * tested separately and never leaks into the output color. */
    return (uint16_t)(((color & 31u) << 11) |
                      (((green << 1) | (green >> 4)) << 5) |
                      ((color >> 10) & 31u));
}

static unsigned md_position(const Kega32xVideoLine *line, unsigned x)
{
    return line->md_width == KEGA32X_VIDEO_WIDTH ? x : (x * 4u + 2u) / 5u;
}

Kega32xVideoResult kega32x_decode_line(Kega32xDecodedLine *decoded,
                                      const Kega32xVideoLine *line)
{
    unsigned x, offset, shift;
    if (!decoded || !line || line->mode < KEGA32X_VIDEO_BLANK ||
        line->mode > KEGA32X_VIDEO_RLE)
        return KEGA32X_VIDEO_INVALID_ARGUMENT;
    if (line->mode == KEGA32X_VIDEO_BLANK) {
        decoded->enabled = decoded->priority_invert = 0;
        return KEGA32X_VIDEO_OK;
    }
    if (!line->framebuffer || line->line > 255u ||
        (line->mode != KEGA32X_VIDEO_DIRECT && !line->palette_bgr555))
        return KEGA32X_VIDEO_INVALID_ARGUMENT;

    decoded->enabled = 1;
    decoded->priority_invert = line->priority_invert != 0;
    offset = line->framebuffer[line->line];
    shift = line->pixel_shift && (offset & 255u) != 255u;
    switch (line->mode) {
    case KEGA32X_VIDEO_PACKED:
        /* Decode both palette indices from one framebuffer word. A shifted
         * row begins with a low byte and ends with a high byte. */
        x = 0;
        if (shift)
            decoded->colors[x++] = line->palette_bgr555[line->framebuffer[offset++] & 255u];
        for (; x + 1 < KEGA32X_VIDEO_WIDTH; x += 2) {
            const uint16_t pair = line->framebuffer[offset++ & 65535u];
            decoded->colors[x] = line->palette_bgr555[pair >> 8];
            decoded->colors[x + 1] = line->palette_bgr555[pair & 255u];
        }
        if (x < KEGA32X_VIDEO_WIDTH)
            decoded->colors[x] = line->palette_bgr555[line->framebuffer[offset & 65535u] >> 8];
        break;
    case KEGA32X_VIDEO_DIRECT:
        for (x = 0; x < KEGA32X_VIDEO_WIDTH; ++x)
            decoded->colors[x] = line->framebuffer[(offset + x + shift) & 65535u];
        break;
    case KEGA32X_VIDEO_RLE: {
        unsigned remaining = 0;
        uint16_t color = 0;
        if (shift) {
            const uint16_t run = line->framebuffer[offset++ & 65535u];
            remaining = run >> 8; /* (length + 1) minus the skipped pixel. */
            color = line->palette_bgr555[run & 255u];
        }
        for (x = 0; x < KEGA32X_VIDEO_WIDTH; ++x) {
            if (!remaining) {
                const uint16_t run = line->framebuffer[offset++ & 65535u];
                remaining = (run >> 8) + 1u;
                color = line->palette_bgr555[run & 255u];
            }
            --remaining;
            decoded->colors[x] = color;
        }
        break;
    }
    default:
        break; /* Validated before any output; blank was handled above. */
    }
    return KEGA32X_VIDEO_OK;
}

/* Inlining with a constant NULL keeps the ordinary indexed path specialized;
 * resolved rows replace only the color source, sharing all priority rules. */
static inline void mix_md_rgb565(uint16_t *dst, const Kega32xDecodedLine *decoded,
                                 const Kega32xVideoLine *line, const uint16_t *rgb)
{
    unsigned x;
    if (!decoded->enabled) {
        for (x = 0; x < KEGA32X_VIDEO_WIDTH; ++x) {
            const unsigned md_x = md_position(line, x);
            dst[x] = rgb ? rgb[md_x] : line->md_palette_rgb565[line->md_indices[md_x]];
        }
        return;
    }
    if (line->md_width == KEGA32X_VIDEO_WIDTH) {
        for (x = 0; x < KEGA32X_VIDEO_WIDTH; ++x) {
            const uint16_t color = decoded->colors[x];
            const unsigned priority = (color >> 15) ^ decoded->priority_invert;
            dst[x] = (line->md_transparent[x] | priority) ? bgr555_to_rgb565(color)
                : (rgb ? rgb[x] : line->md_palette_rgb565[line->md_indices[x]]);
        }
        return;
    }
    /* H32: sample = 4*x + 2 on the quarter-H40 grid. The 32X origin
     * is 13 units after MD, so the first three pixels are MD-only and
     * (sample - 13) / 4 = x - 3 for all subsequent pixel centers. */
    for (x = 0; x < KEGA32X_VIDEO_WIDTH; ++x) {
        const unsigned md_x = (x * 4u + 2u) / 5u;
        if (x >= 3) {
            const uint16_t color = decoded->colors[x - 3];
            const unsigned priority = (color >> 15) ^ decoded->priority_invert;
            if (line->md_transparent[md_x] || priority) {
                dst[x] = bgr555_to_rgb565(color);
                continue;
            }
        }
        dst[x] = rgb ? rgb[md_x] : line->md_palette_rgb565[line->md_indices[md_x]];
    }
}

Kega32xVideoResult kega32x_mix_rgb565(uint16_t *dst, size_t dst_pixels,
                                     const Kega32xDecodedLine *decoded,
                                     const Kega32xVideoLine *line)
{
    if (!dst || !decoded || !line || dst_pixels < KEGA32X_VIDEO_WIDTH ||
        decoded->enabled > 1u || decoded->priority_invert > 1u ||
        !line->md_indices || !line->md_palette_rgb565 ||
        (line->md_width != 256u && line->md_width != KEGA32X_VIDEO_WIDTH) ||
        (decoded->enabled && !line->md_transparent))
        return KEGA32X_VIDEO_INVALID_ARGUMENT;
    if (line->md_rgb565)
        mix_md_rgb565(dst, decoded, line, line->md_rgb565);
    else
        mix_md_rgb565(dst, decoded, line, NULL);
    return KEGA32X_VIDEO_OK;
}

Kega32xVideoResult kega32x_compose_rgb565(uint16_t *dst, size_t dst_pixels,
                                        const Kega32xVideoLine *line)
{
    Kega32xDecodedLine decoded;
    Kega32xVideoResult result;
    if (!dst || dst_pixels < KEGA32X_VIDEO_WIDTH)
        return KEGA32X_VIDEO_INVALID_ARGUMENT;
    result = kega32x_decode_line(&decoded, line);
    if (result != KEGA32X_VIDEO_OK) return result;
    return kega32x_mix_rgb565(dst, dst_pixels, &decoded, line);
}
