#pragma once
// Qt exposes only GLES 2 constants on Android. The shared renderer uses ES 3
// and checks for optional border/sRGB features before submitting them.
#ifdef Q_OS_ANDROID
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#define GL_BGRA GL_BGRA_EXT
#define GL_CLAMP_TO_BORDER GL_CLAMP_TO_BORDER_EXT
#define GL_FRAMEBUFFER_SRGB GL_FRAMEBUFFER_SRGB_EXT
#endif
