/* Data Storm drawn with OpenGL ES 2 on an ANativeWindow: the atlas as one texture, every visible cluster a quad of
 * one draw call, added onto the background (GL_ONE, GL_ONE; the atlas is premultiplied).  On Rinnegan's own
 * SurfaceFlinger layer this goes straight to the compositor: no TextureView, no RenderThread (docs: audit F1). */
#include "storm_gl.h"
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdlib.h>
#include <string.h>

struct storm_gl {
    EGLDisplay dpy; EGLContext ctx; EGLSurface surf;
    GLuint prog, tex; GLint a_pos, a_uv, u_screen, u_atlas, u_tex;
    float *v; unsigned short *idx; int cap;
    int w, h, aw, ah;
};

static const char *VS =
    "attribute vec2 aPos; attribute vec2 aUv; uniform vec2 uScreen; uniform vec2 uAtlas; varying vec2 vUv;\n"
    "void main() { gl_Position = vec4(aPos.x / uScreen.x * 2.0 - 1.0, 1.0 - aPos.y / uScreen.y * 2.0, 0.0, 1.0); vUv = aUv / uAtlas; }\n";
static const char *FS =
    "precision mediump float; uniform sampler2D uTex; varying vec2 vUv;\n"
    "void main() { gl_FragColor = texture2D(uTex, vUv); }\n";

static GLuint compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type); GLint ok = 0;
    glShaderSource(s, 1, &src, NULL); glCompileShader(s); glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(s); return 0; }
    return s;
}

void storm_gl_free(struct storm_gl *g)
{
    if (!g) return;
    if (g->dpy != EGL_NO_DISPLAY) {
        eglMakeCurrent(g->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g->surf != EGL_NO_SURFACE) eglDestroySurface(g->dpy, g->surf);
        if (g->ctx != EGL_NO_CONTEXT) eglDestroyContext(g->dpy, g->ctx);
        eglTerminate(g->dpy);
    }
    free(g->v); free(g->idx); free(g);
}

struct storm_gl *storm_gl_new(ANativeWindow *win, int w, int h, int vsync)
{
    struct storm_gl *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->dpy = EGL_NO_DISPLAY; g->ctx = EGL_NO_CONTEXT; g->surf = EGL_NO_SURFACE; g->w = w; g->h = h;
    g->dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g->dpy == EGL_NO_DISPLAY || !eglInitialize(g->dpy, NULL, NULL)) goto fail;
    const EGLint attrs[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0,
                             EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_NONE };
    EGLConfig cfg; EGLint n = 0;
    if (!eglChooseConfig(g->dpy, attrs, &cfg, 1, &n) || n < 1) goto fail;
    const EGLint ca[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    g->ctx = eglCreateContext(g->dpy, cfg, EGL_NO_CONTEXT, ca);
    if (g->ctx == EGL_NO_CONTEXT) goto fail;
    g->surf = eglCreateWindowSurface(g->dpy, cfg, win, NULL);
    if (g->surf == EGL_NO_SURFACE || !eglMakeCurrent(g->dpy, g->surf, g->surf, g->ctx)) goto fail;
    eglSwapInterval(g->dpy, vsync);
    GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
    if (!vs || !fs) goto fail;
    g->prog = glCreateProgram(); glAttachShader(g->prog, vs); glAttachShader(g->prog, fs); glLinkProgram(g->prog);
    GLint ok = 0; glGetProgramiv(g->prog, GL_LINK_STATUS, &ok);
    if (!ok) goto fail;
    g->a_pos = glGetAttribLocation(g->prog, "aPos"); g->a_uv = glGetAttribLocation(g->prog, "aUv");
    g->u_screen = glGetUniformLocation(g->prog, "uScreen"); g->u_atlas = glGetUniformLocation(g->prog, "uAtlas");
    g->u_tex = glGetUniformLocation(g->prog, "uTex");
    return g;
fail:
    storm_gl_free(g);
    return NULL;
}

int storm_gl_atlas(struct storm_gl *g, const uint8_t *rgba, int w, int h)
{
    if (!g->tex) glGenTextures(1, &g->tex);
    glBindTexture(GL_TEXTURE_2D, g->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    g->aw = w; g->ah = h;
    return glGetError() == GL_NO_ERROR ? 0 : -1;
}

int storm_gl_frame(struct storm_gl *g, const float *quads, int n, uint32_t background)
{
    if (n > 16383) n = 16383;                                  /* 16-bit indices */
    if (n > g->cap) {
        int cap = n + 256 > 16383 ? 16383 : n + 256;
        unsigned short *idx = realloc(g->idx, sizeof *idx * 6 * cap);
        if (!idx) return -1;
        g->idx = idx;
        for (int q = 0; q < cap; q++) {
            int v = q * 4; unsigned short *o = idx + 6 * q;
            o[0] = v; o[1] = v + 1; o[2] = v + 2; o[3] = v; o[4] = v + 2; o[5] = v + 3;
        }
        g->cap = cap;
    }
    glViewport(0, 0, g->w, g->h);
    glClearColor((background >> 16 & 255) / 255.f, (background >> 8 & 255) / 255.f, (background & 255) / 255.f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (n > 0 && g->tex) {
        glUseProgram(g->prog);
        glUniform2f(g->u_screen, g->w, g->h); glUniform2f(g->u_atlas, g->aw, g->ah); glUniform1i(g->u_tex, 0);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, g->tex);
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE);
        glVertexAttribPointer(g->a_pos, 2, GL_FLOAT, GL_FALSE, 16, quads);
        glEnableVertexAttribArray(g->a_pos);
        glVertexAttribPointer(g->a_uv, 2, GL_FLOAT, GL_FALSE, 16, quads + 2);
        glEnableVertexAttribArray(g->a_uv);
        glDrawElements(GL_TRIANGLES, n * 6, GL_UNSIGNED_SHORT, g->idx);
    }
    return eglSwapBuffers(g->dpy, g->surf) ? 0 : -1;
}
