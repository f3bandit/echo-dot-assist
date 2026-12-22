/* Data Storm's OpenGL ES 2 renderer (gl.c): one context on one ANativeWindow, all calls on one thread */
#ifndef DATASTORM_STORM_GL_H
#define DATASTORM_STORM_GL_H
#include <android/native_window.h>
#include <stdint.h>

struct storm_gl;
/* vsync: 1 = swaps wait for the display (60 fps at most), 0 = not */
struct storm_gl *storm_gl_new(ANativeWindow *win, int w, int h, int vsync);
/* the atlas (storm_atlas: premultiplied RGBA), uploaded once */
int storm_gl_atlas(struct storm_gl *g, const uint8_t *rgba, int w, int h);
/* one frame: the background, then the quads (storm_quads), then the swap.  0 ok */
int storm_gl_frame(struct storm_gl *g, const float *quads, int n, uint32_t background);
void storm_gl_free(struct storm_gl *g);
#endif
