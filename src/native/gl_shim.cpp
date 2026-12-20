// SPDX-License-Identifier: GPL-3.0-only
#include "gl_shim.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>

#include "../platform/log.h"

namespace native::glshim {

    namespace {
        struct Texture {
            UiTexture view;          // what the primitives take
            uint32_t *memory = nullptr;
            size_t bytes = 0;
            bool nearest = false, repeatS = true, repeatT = true;   // OpenGL's defaults (minification: linear here)
            bool opaque = false;
        };

        struct Attribute {
            GLuint buffer = 0;
            GLint size = 0;
            GLenum type = GL_FLOAT;
            GLsizei stride = 0;
            uintptr_t offset = 0;
            bool enabled = false;
        };

        struct Program {
            float matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        };

        struct State {
            int width = 1920, height = 1080;
            TextureMemory *memory = nullptr;
            UiScene scene;
            std::unordered_map<GLuint, Texture> textures;
            std::unordered_map<GLuint, std::vector<uint8_t>> buffers;
            std::unordered_map<GLuint, Program> programs;
            std::map<GLuint, GLuint> framebuffers;   // the texture attached (0: none)
            Attribute attributes[3];
            GLuint nextName = 1, buffer = 0, texture = 0, program = 0, framebuffer = 0;
            GLint viewport[4] = {0, 0, 1920, 1080}, scissor[4] = {0, 0, 1920, 1080};
            bool blend = false, scissorTest = false, covered = false;
            float clear[4] = {0, 0, 0, 0};
            GLenum error = GL_NO_ERROR;
            uint32_t generation = 0;
            std::vector<UiVertex> corners, list;
            Stats stats;
        } s;

        void fail(GLenum error, const char *what) {
            static int logged = 0;
            if (logged++ < 20) {
                LOG_E("native", "GL: %s (0x%04x)", what, (unsigned) error);
            }
            if (s.error == GL_NO_ERROR) {
                s.error = error;
            }
        }

        Texture *bound() {
            const auto it = s.textures.find(s.texture);
            return it == s.textures.end() ? nullptr : &it->second;
        }

        void release(Texture &t) {
            if (t.memory != nullptr) {
                s.memory->settle();
                s.memory->give(t.memory);
                s.stats.textureBytes -= t.bytes;
                s.stats.textures--;
                t.memory = nullptr;
                t.bytes = 0;
            }
            t.view = UiTexture();
        }

        void refresh(Texture &t) {
            t.view.nearest = t.nearest;
            t.view.repeat = t.repeatS && t.repeatT;
            t.view.opaque = t.opaque;
            t.view.generation = ++s.generation;
        }

        // rows of the app's pixels into a texture. The memory may be the GPU's own (written quickly, read very slowly):
        // written once, in order, never read. Returns whether every pixel was opaque.
        bool store(Texture &t, int x, int y, int w, int h, GLenum format, GLenum type, const void *pixels) {
            uint32_t all = 0xffffffffu;
            for (int row = 0; row < h; row++) {
                uint32_t *out = t.memory + (size_t) (y + row) * (size_t) t.view.pitch + x;
                if (format == GL_RGBA && type == GL_UNSIGNED_BYTE) {
                    const uint8_t *in = static_cast<const uint8_t *>(pixels) + (size_t) row * (size_t) w * 4;
                    memcpy(out, in, (size_t) w * 4);
                    for (int i = 0; i < w; i++) {
                        uint32_t v;
                        memcpy(&v, in + 4 * i, 4);
                        all &= v;
                    }
                } else {   // RGB 5:6:5, rows aligned to 4 bytes (OpenGL's default)
                    const size_t stride = ((size_t) w * 2 + 3) & ~(size_t) 3;
                    const uint8_t *in = static_cast<const uint8_t *>(pixels) + (size_t) row * stride;
                    for (int i = 0; i < w; i++) {
                        uint16_t v;
                        memcpy(&v, in + 2 * i, 2);
                        const uint32_t r = v >> 11, g = (v >> 5) & 63u, b = v & 31u;
                        out[i] = 0xff000000u | (b << 3 | b >> 2) << 16 | (g << 2 | g >> 4) << 8 | (r << 3 | r >> 2);
                    }
                }
            }
            s.stats.uploads++;
            s.stats.uploadedBytes += (uint64_t) w * (uint64_t) h * 4;
            return (all >> 24) == 255;
        }

        bool supported(GLenum format, GLenum type) {
            return (format == GL_RGBA && type == GL_UNSIGNED_BYTE) || (format == GL_RGB && type == GL_UNSIGNED_SHORT_5_6_5);
        }

        void addTriangles(GLenum mode, const std::vector<UiVertex> &v, std::vector<UiVertex> &out) {
            out.clear();
            const size_t n = v.size();
            auto tri = [&](size_t a, size_t b, size_t c) {
                out.push_back(v[a]);
                out.push_back(v[b]);
                out.push_back(v[c]);
            };
            if (mode == GL_TRIANGLES) {
                out.assign(v.begin(), v.begin() + (ptrdiff_t) (n / 3 * 3));
            } else if (mode == GL_TRIANGLE_STRIP) {
                for (size_t i = 0; i + 3 <= n; i++) {
                    tri(i, i + 1, i + 2);
                }
            } else if (mode == GL_TRIANGLE_FAN) {
                for (size_t i = 1; i + 2 <= n; i++) {
                    tri(0, i, i + 1);
                }
            } else if (mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP) {
                // one pixel wide, as a thin rectangle across the line
                const size_t step = mode == GL_LINES ? 2 : 1, ends = mode == GL_LINE_LOOP ? n : n == 0 ? 0 : n - 1;
                for (size_t i = 0; i < ends; i += step) {
                    UiVertex a = v[i], b = v[(i + 1) % n], c = b, d = a;
                    const bool flat = std::abs(b.x - a.x) >= std::abs(b.y - a.y);
                    (flat ? a.y : a.x) -= 0.5f, (flat ? b.y : b.x) -= 0.5f;
                    (flat ? c.y : c.x) += 0.5f, (flat ? d.y : d.x) += 0.5f;
                    for (const UiVertex &corner: {a, b, c, a, c, d}) {
                        out.push_back(corner);
                    }
                }
            }
        }
    }

    void (*readPixels)(int, int, int, int, void *) = nullptr;

    void start(int width, int height, TextureMemory *memory) {
        s.width = width;
        s.height = height;
        s.memory = memory;
        s.viewport[0] = s.viewport[1] = s.scissor[0] = s.scissor[1] = 0;
        s.viewport[2] = s.scissor[2] = width;
        s.viewport[3] = s.scissor[3] = height;
        s.scene.begin(width, height);
    }

    UiScene &scene() { return s.scene; }

    void cover(bool on) { s.covered = on; }

    bool covered() { return s.covered; }

    void nextPicture() { s.scene.begin(s.width, s.height); }

    const Stats &stats() { return s.stats; }
}

using namespace native;
using namespace native::glshim;

extern "C" {

// ---- names and state -------------------------------------------------------------------------------------------------
GLenum glGetError(void) {
    const GLenum e = s.error;
    s.error = GL_NO_ERROR;
    return e;
}

const GLubyte *glGetString(GLenum name) {
    switch (name) {
        case GL_VENDOR: return (const GLubyte *) "V7 Player";
        case GL_RENDERER: return (const GLubyte *) "V7 native (GNM compute)";
        case GL_VERSION: return (const GLubyte *) "OpenGL ES 2.0 (V7 subset)";
        case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte *) "none";
        default: return (const GLubyte *) "";
    }
}

void glGetIntegerv(GLenum name, GLint *v) {
    if (name == GL_VIEWPORT) {
        memcpy(v, s.viewport, sizeof(s.viewport));
    } else if (name == GL_SCISSOR_BOX) {
        memcpy(v, s.scissor, sizeof(s.scissor));
    } else {
        *v = name == GL_MAX_TEXTURE_SIZE ? 8192 : name == GL_FRAMEBUFFER_BINDING ? (GLint) s.framebuffer
                : name == GL_TEXTURE_BINDING_2D ? (GLint) s.texture : name == GL_CURRENT_PROGRAM ? (GLint) s.program : 0;
    }
}

void glEnable(GLenum what) {
    if (what == GL_BLEND) s.blend = true;
    if (what == GL_SCISSOR_TEST) s.scissorTest = true;
}

void glDisable(GLenum what) {
    if (what == GL_BLEND) s.blend = false;
    if (what == GL_SCISSOR_TEST) s.scissorTest = false;
}

static void blendIs(GLenum source, GLenum destination) {
    if (source != GL_SRC_ALPHA || destination != GL_ONE_MINUS_SRC_ALPHA) {
        fail(GL_INVALID_ENUM, "only the blending SRC_ALPHA, ONE_MINUS_SRC_ALPHA exists");
    }
}

void glBlendFunc(GLenum source, GLenum destination) { blendIs(source, destination); }

void glBlendFuncSeparate(GLenum source, GLenum destination, GLenum, GLenum) { blendIs(source, destination); }

void glBlendEquationSeparate(GLenum, GLenum) {}

void glDepthMask(GLboolean) {}

void glPixelStorei(GLenum, GLint) {}

void glFinish(void) {}

void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { s.viewport[0] = x, s.viewport[1] = y, s.viewport[2] = w, s.viewport[3] = h; }

void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { s.scissor[0] = x, s.scissor[1] = y, s.scissor[2] = w, s.scissor[3] = h; }

void glClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) { s.clear[0] = r, s.clear[1] = g, s.clear[2] = b, s.clear[3] = a; }

void glClear(GLbitfield mask) {
    if ((mask & GL_COLOR_BUFFER_BIT) == 0 || s.framebuffer != 0) {
        return;
    }
    uint32_t v = 0xff000000u;   // the screen is opaque, whatever the colour's alpha says
    for (int i = 0; i < 3; i++) {
        v |= (uint32_t) (std::min(std::max(s.clear[i], 0.0f), 1.0f) * 255 + 0.5f) << (8 * i);
    }
    s.scene.clear(v);
}

void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *pixels) {
    if (format != GL_RGBA || type != GL_UNSIGNED_BYTE) {
        fail(GL_INVALID_ENUM, "glReadPixels: RGBA bytes only");
        return;
    }
    if (readPixels != nullptr && s.framebuffer == 0) {
        readPixels(x, y, w, h, pixels);
    } else {
        memset(pixels, 0, (size_t) w * (size_t) h * 4);
    }
}

// ---- buffers and attributes ------------------------------------------------------------------------------------------
void glGenBuffers(GLsizei n, GLuint *names) {
    for (GLsizei i = 0; i < n; i++) s.buffers[names[i] = s.nextName++];
}

void glDeleteBuffers(GLsizei n, const GLuint *names) {
    for (GLsizei i = 0; i < n; i++) s.buffers.erase(names[i]);
}

void glBindBuffer(GLenum, GLuint name) { s.buffer = name; }

void glBufferData(GLenum, GLsizeiptr size, const GLvoid *data, GLenum) {
    const auto it = s.buffers.find(s.buffer);
    if (it == s.buffers.end()) {
        fail(GL_INVALID_OPERATION, "glBufferData without a buffer");
        return;
    }
    if (data != nullptr) {
        it->second.assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + size);
    } else {
        it->second.assign((size_t) size, 0);
    }
}

void glBufferSubData(GLenum, GLintptr offset, GLsizeiptr size, const GLvoid *data) {
    const auto it = s.buffers.find(s.buffer);
    if (it == s.buffers.end() || offset < 0 || size < 0 || (size_t) offset + (size_t) size > it->second.size()) {
        fail(GL_INVALID_VALUE, "glBufferSubData outside of the buffer");
        return;
    }
    memcpy(it->second.data() + offset, data, (size_t) size);
}

void glEnableVertexAttribArray(GLuint i) {
    if (i < 3) s.attributes[i].enabled = true;
}

void glDisableVertexAttribArray(GLuint i) {
    if (i < 3) s.attributes[i].enabled = false;
}

void glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean, GLsizei stride, const GLvoid *pointer) {
    if (i < 3) {
        s.attributes[i] = {s.buffer, size, type, stride, (uintptr_t) pointer, s.attributes[i].enabled};
    }
}

void glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (s.covered) {
        return;
    }
    const Attribute &position = s.attributes[0], &colour = s.attributes[1], &place = s.attributes[2];
    if (count < 1 || first < 0 || !position.enabled || position.size != 2 || position.type != GL_FLOAT || s.framebuffer != 0) {
        s.stats.ignored++;
        return;
    }
    const auto program = s.programs.find(s.program);
    if (program == s.programs.end()) {
        s.stats.ignored++;
        return;
    }
    const size_t from = (size_t) first, n = (size_t) count;
    auto source = [&](const Attribute &a, size_t bytes, size_t &stride) -> const uint8_t * {
        stride = a.stride != 0 ? (size_t) a.stride : bytes;
        if (a.buffer == 0) {
            return reinterpret_cast<const uint8_t *>(a.offset);   // the app's own memory
        }
        const auto it = s.buffers.find(a.buffer);
        if (it == s.buffers.end() || a.offset + (from + n - 1) * stride + bytes > it->second.size()) {
            return nullptr;
        }
        return it->second.data() + a.offset;
    };
    size_t positionStride = 0, colourStride = 0, placeStride = 0;
    const uint8_t *positions = source(position, 8, positionStride);
    const uint8_t *colours = colour.enabled && colour.size == 4 && colour.type == GL_UNSIGNED_BYTE ? source(colour, 4, colourStride) : nullptr;
    const uint8_t *places = place.enabled && place.size == 2 && place.type == GL_FLOAT ? source(place, 8, placeStride) : nullptr;
    if (positions == nullptr || (colour.enabled && colours == nullptr) || (place.enabled && places == nullptr)) {
        fail(GL_INVALID_OPERATION, "glDrawArrays outside of its buffer");
        return;
    }
    const UiTexture *texture = nullptr;
    if (places != nullptr) {
        const Texture *t = bound();
        if (t == nullptr || t->memory == nullptr) {
            s.stats.ignored++;
            return;   // a texture without memory draws nothing
        }
        texture = &t->view;
    }
    const float *m = program->second.matrix;
    s.corners.resize(n);
    for (size_t i = 0; i < n; i++) {
        UiVertex &v = s.corners[i];
        float at[2];
        memcpy(at, positions + (from + i) * positionStride, 8);
        const double x = (double) m[0] * at[0] + (double) m[4] * at[1] + m[12], y = (double) m[1] * at[0] + (double) m[5] * at[1] + m[13];
        const double w = (double) m[3] * at[0] + (double) m[7] * at[1] + m[15];
        // clip coordinates -> the window (its first row is the bottom one) -> rows from the top
        v.x = (float) ((x / w + 1) * 0.5 * s.viewport[2] + s.viewport[0]);
        v.y = (float) (s.height - ((y / w + 1) * 0.5 * s.viewport[3] + s.viewport[1]));
        if (colours != nullptr) {
            memcpy(v.rgba, colours + (from + i) * colourStride, 4);
        } else {
            memset(v.rgba, 255, 4);
        }
        v.u = v.v = 0;
        if (places != nullptr) {
            memcpy(&v.u, places + (from + i) * placeStride, 4);
            memcpy(&v.v, places + (from + i) * placeStride + 4, 4);
        }
    }
    addTriangles(mode, s.corners, s.list);
    UiRect clip = {s.viewport[0], s.height - s.viewport[1] - s.viewport[3], s.viewport[0] + s.viewport[2], s.height - s.viewport[1]};
    if (s.scissorTest) {
        clip.x0 = std::max(clip.x0, s.scissor[0]);
        clip.x1 = std::min(clip.x1, s.scissor[0] + s.scissor[2]);
        clip.y0 = std::max(clip.y0, s.height - s.scissor[1] - s.scissor[3]);
        clip.y1 = std::min(clip.y1, s.height - s.scissor[1]);
    }
    s.scene.triangles(s.list.data(), s.list.size(), texture, s.blend, clip);
    s.stats.draws++;
}

// ---- textures --------------------------------------------------------------------------------------------------------
void glActiveTexture(GLenum) {}

void glGenTextures(GLsizei n, GLuint *names) {
    for (GLsizei i = 0; i < n; i++) s.textures[names[i] = s.nextName++];
}

void glDeleteTextures(GLsizei n, const GLuint *names) {
    for (GLsizei i = 0; i < n; i++) {
        const auto it = s.textures.find(names[i]);
        if (it != s.textures.end()) {
            release(it->second);
            s.textures.erase(it);
        }
        if (s.texture == names[i]) s.texture = 0;
    }
}

GLboolean glIsTexture(GLuint name) { return s.textures.count(name) ? GL_TRUE : GL_FALSE; }

void glBindTexture(GLenum, GLuint name) { s.texture = name; }

void glTexParameteri(GLenum, GLenum name, GLint value) {
    Texture *t = bound();
    if (t == nullptr) {
        return;
    }
    if (name == GL_TEXTURE_MAG_FILTER) t->nearest = value == GL_NEAREST;
    if (name == GL_TEXTURE_WRAP_S) t->repeatS = value == GL_REPEAT;
    if (name == GL_TEXTURE_WRAP_T) t->repeatT = value == GL_REPEAT;
    refresh(*t);
}

void glTexImage2D(GLenum, GLint level, GLint, GLsizei w, GLsizei h, GLint, GLenum format, GLenum type, const GLvoid *pixels) {
    Texture *t = bound();
    if (t == nullptr || level != 0 || s.memory == nullptr) {
        return;
    }
    if (w < 0 || h < 0 || w > 8192 || h > 8192 || !supported(format, type)) {
        fail(GL_INVALID_VALUE, "glTexImage2D: a size or format that does not exist here");
        return;
    }
    if (w == 0 || h == 0) {
        release(*t);
        return;
    }
    const int pitch = (w + 15) & ~15;
    const size_t bytes = (size_t) pitch * (size_t) h * 4;
    if (t->memory == nullptr || t->bytes != bytes) {
        release(*t);
        t->memory = static_cast<uint32_t *>(s.memory->take(bytes));
        if (t->memory == nullptr) {
            s.stats.refusedTextures++;
            fail(GL_OUT_OF_MEMORY, "no texture memory");
            return;
        }
        t->bytes = bytes;
        s.stats.textureBytes += bytes;
        s.stats.textures++;
    } else {
        s.memory->settle();   // written again in its place
    }
    t->view.texels = t->memory;
    t->view.width = w;
    t->view.height = h;
    t->view.pitch = pitch;
    if (pixels != nullptr) {
        t->opaque = store(*t, 0, 0, w, h, format, type, pixels);
    } else {
        memset(t->memory, 0, bytes);
        t->opaque = false;
    }
    refresh(*t);
}

void glTexSubImage2D(GLenum, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const GLvoid *pixels) {
    Texture *t = bound();
    if (t == nullptr || t->memory == nullptr || level != 0 || pixels == nullptr) {
        return;
    }
    if (x < 0 || y < 0 || w < 1 || h < 1 || x + w > t->view.width || y + h > t->view.height || !supported(format, type)) {
        fail(GL_INVALID_VALUE, "glTexSubImage2D outside of the texture");
        return;
    }
    s.memory->settle();
    const bool opaque = store(*t, x, y, w, h, format, type, pixels);
    t->opaque = opaque && (t->opaque || (w == t->view.width && h == t->view.height));
    refresh(*t);
}

// ---- framebuffers: none can be drawn into (the app has none without its own video texture) ----------------------------
void glGenFramebuffers(GLsizei n, GLuint *names) {
    for (GLsizei i = 0; i < n; i++) s.framebuffers[names[i] = s.nextName++] = 0;
}

void glDeleteFramebuffers(GLsizei n, const GLuint *names) {
    for (GLsizei i = 0; i < n; i++) {
        s.framebuffers.erase(names[i]);
        if (s.framebuffer == names[i]) s.framebuffer = 0;
    }
}

GLboolean glIsFramebuffer(GLuint name) { return s.framebuffers.count(name) ? GL_TRUE : GL_FALSE; }

void glBindFramebuffer(GLenum, GLuint name) { s.framebuffer = name; }

void glFramebufferTexture2D(GLenum, GLenum, GLenum, GLuint texture, GLint) {
    if (s.framebuffers.count(s.framebuffer)) s.framebuffers[s.framebuffer] = texture;
}

GLenum glCheckFramebufferStatus(GLenum) { return GL_FRAMEBUFFER_UNSUPPORTED; }

// ---- programs: the kernel is always the same one ---------------------------------------------------------------------
GLuint glCreateShader(GLenum) { return s.nextName++; }

void glShaderSource(GLuint, GLsizei, const GLchar *const *, const GLint *) {}

void glShaderBinary(GLsizei, const GLuint *, GLenum, const GLvoid *, GLsizei) {}

void glCompileShader(GLuint) {}

void glGetShaderiv(GLuint, GLenum name, GLint *v) { *v = name == GL_COMPILE_STATUS ? GL_TRUE : 0; }

void glGetShaderInfoLog(GLuint, GLsizei size, GLsizei *length, GLchar *text) {
    if (size > 0) *text = 0;
    if (length != nullptr) *length = 0;
}

void glDeleteShader(GLuint) {}

GLuint glCreateProgram(void) {
    const GLuint name = s.nextName++;
    s.programs[name] = Program();
    return name;
}

void glAttachShader(GLuint, GLuint) {}

void glBindAttribLocation(GLuint, GLuint, const GLchar *) {}

void glLinkProgram(GLuint) {}

void glGetProgramiv(GLuint, GLenum name, GLint *v) { *v = name == GL_LINK_STATUS ? GL_TRUE : 0; }

void glGetProgramInfoLog(GLuint, GLsizei size, GLsizei *length, GLchar *text) {
    if (size > 0) *text = 0;
    if (length != nullptr) *length = 0;
}

void glDeleteProgram(GLuint name) { s.programs.erase(name); }

GLboolean glIsProgram(GLuint name) { return s.programs.count(name) ? GL_TRUE : GL_FALSE; }

void glUseProgram(GLuint name) { s.program = name; }

GLint glGetAttribLocation(GLuint, const GLchar *) { return -1; }

GLint glGetUniformLocation(GLuint, const GLchar *name) { return strcmp(name, "MVPMatrix") == 0 ? 0 : -1; }

void glUniformMatrix4fv(GLint location, GLsizei, GLboolean, const GLfloat *v) {
    const auto it = s.programs.find(s.program);
    if (location == 0 && it != s.programs.end()) memcpy(it->second.matrix, v, sizeof(it->second.matrix));
}

void glUniform1i(GLint, GLint) {}

void glUniform2f(GLint, GLfloat, GLfloat) {}

void glUniform4f(GLint, GLfloat, GLfloat, GLfloat, GLfloat) {}

#ifdef __PS4__
// SDL's video driver for the PS4 is in the library but never started (SDL_Init without SDL_INIT_VIDEO): what it would
// call fails, and libScePigletv2VSH is neither linked nor loaded.
void glPigletGetShaderBinarySCE(GLuint, GLsizei, GLsizei *length, GLenum *, GLvoid *) {
    if (length != nullptr) *length = 0;
}

int scePigletSetConfigurationVSH(const void *) { return 0; }

EGLBoolean eglBindAPI(EGLenum) { return EGL_FALSE; }
EGLBoolean eglChooseConfig(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) { return EGL_FALSE; }
EGLContext eglCreateContext(EGLDisplay, EGLConfig, EGLContext, const EGLint *) { return nullptr; }
EGLSurface eglCreatePbufferSurface(EGLDisplay, EGLConfig, const EGLint *) { return nullptr; }
EGLSurface eglCreateWindowSurface(EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint *) { return nullptr; }
EGLBoolean eglDestroyContext(EGLDisplay, EGLContext) { return EGL_FALSE; }
EGLBoolean eglDestroySurface(EGLDisplay, EGLSurface) { return EGL_FALSE; }
EGLBoolean eglGetConfigAttrib(EGLDisplay, EGLConfig, EGLint, EGLint *) { return EGL_FALSE; }
EGLDisplay eglGetDisplay(EGLNativeDisplayType) { return nullptr; }
EGLint eglGetError(void) { return EGL_NOT_INITIALIZED; }
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *) { return nullptr; }
EGLBoolean eglInitialize(EGLDisplay, EGLint *, EGLint *) { return EGL_FALSE; }
EGLBoolean eglMakeCurrent(EGLDisplay, EGLSurface, EGLSurface, EGLContext) { return EGL_FALSE; }
EGLenum eglQueryAPI(void) { return EGL_NONE; }
const char *eglQueryString(EGLDisplay, EGLint) { return ""; }
EGLBoolean eglSwapBuffers(EGLDisplay, EGLSurface) { return EGL_FALSE; }
EGLBoolean eglSwapInterval(EGLDisplay, EGLint) { return EGL_FALSE; }
EGLBoolean eglTerminate(EGLDisplay) { return EGL_FALSE; }
EGLBoolean eglWaitGL(void) { return EGL_FALSE; }
EGLBoolean eglWaitNative(EGLint) { return EGL_FALSE; }
#endif
}
