//
// Created by cpasjuste on 09/12/18.
//
// PS4 IPTV: adapted copy (via the hardware-validated playback test) of pPlay src/player/video_texture.cpp (Cpasjuste/pplay @ 0399546,
// GPL-3.0). The mpv render path in onDraw() is unchanged: same FBO (GLTextureBuffer, RGBA8, screen
// size), same mpv_render_context_update/mpv_render_context_render calls and parameters. NG20: a picture drawn while the
// show gate says no is not shown (the quad is left out) until it says yes.
// Differences:
//   - constructed from the Mpv instance instead of pPlay's Main
//   - no fade texture (pPlay UI effect)
//   - the texture quad is only drawn once a frame of the current file has been rendered, so a
//     previous test's last frame is never shown; mpv rendering itself runs exactly as in pPlay
//   - the time spent in mpv_render_context_render is measured (diagnostics)
//

#include <algorithm>
#include <utility>
#include <array>
#include <new>
#include "video_texture.h"
#include "cross2d/platforms/gl2/gl_shaders.h"
#include "../../platform/clock.h"
#include "../loop_watch.h"
#include "../../platform/termination.h"
#ifdef PS4IPTV_HWDEC_VALIDATED
#include "../hwdec/validated/runtime.h"
#include <thread>
#include <chrono>
#endif

#if V7_NATIVE
#include "../../../scripts/mpv-ps4/v7_native_picture.h"
#include "../../native/screen.h"
#ifdef PS4IPTV_HWDEC_VALIDATED
#include "../hwdec/validated/platform.h"
#endif
#endif

using namespace c2d;

#if V7_NATIVE
// The native path: no framebuffer and no texture. mpv gives the decoded picture (scripts/mpv-ps4/v7_native_picture.h),
// native::screen draws it under the interface. Everything the player measures stays where it was: the same update and
// show-gate rules, frame counts and times, and the wait for mpv's time (now right before the flip, when the picture is
// already made).
class VideoTexture::UpscaleTarget {
};

VideoTexture::VideoTexture(Mpv *m, const c2d::Vector2f &size) : RectangleShape(size) { mpv = m; }

VideoTexture::~VideoTexture() { native::screen::clearVideo(); }

bool VideoTexture::tryGpuUpscale(int, int) { return false; }

void VideoTexture::stopGpuUpscale() {}

void VideoTexture::resetFrameStats() {
    framesRendered = 0;
    timing = RenderTiming();
}

namespace {
    native::VideoPicture toScreen(const v7_native_picture &p) {
        native::VideoPicture v;
        const bool pairs = p.format == V7_NATIVE_NV12 || p.format == V7_NATIVE_P010;
        for (int i = 0; i < 3; i++) {
            v.plane[i] = p.plane[i];
            v.pitch[i] = (uint32_t) p.stride[i];
        }
        v.format = p.format == V7_NATIVE_YUV420P ? native::sourceFormat(false, 8, false)
                 : native::sourceFormat(pairs, p.format == V7_NATIVE_NV12 ? 8 : 10, p.format == V7_NATIVE_P010);
        v.width = p.width;
        v.height = p.height;
        v.x = p.x;
        v.y = p.y;
        v.w = p.w;
        v.h = p.h;
        v.colour.matrix = p.matrix == V7_NATIVE_MATRIX_2020 ? native::Matrix::Bt2020
                        : p.matrix == V7_NATIVE_MATRIX_601 ? native::Matrix::Bt601 : native::Matrix::Bt709;
        v.colour.fullRange = p.full_range != 0;
        v.colour.transfer = p.transfer == V7_NATIVE_PQ ? native::Transfer::Pq
                          : p.transfer == V7_NATIVE_HLG ? native::Transfer::Hlg : native::Transfer::Sdr;
        v.colour.bt2020 = p.bt2020 != 0;
        for (int i = 0; i < 8; i++) {
            v.colour.primaries[i] = p.primaries[i];   // NATIVE5
        }
        v.colour.peakNits = p.peak_nits;
        v.serial = p.serial;
        v.text = p.text;
        v.textX = p.text_x;
        v.textY = p.text_y;
        v.textW = p.text_w;
        v.textH = p.text_h;
        v.textPitch = p.text_stride / 4;
        v.textSerial = p.text_serial;
        return v;
    }
}

void VideoTexture::onDraw(c2d::Transform &transform, bool draw) {
    c2d::RectangleShape::onDraw(transform, false);   // its children, nothing of its own
    if (mpv->getContext() == nullptr) {
        return;
    }
    // while the screen waits: the hardware decoder's services, and mpv's next picture ends the wait
    mpv_render_context *const context = mpv->getContext();   // lives longer than this pass
    native::screen::whileWaiting([context]() {
#ifdef PS4IPTV_HWDEC_VALIDATED
        v7hw::pump();
#endif
        return (mpv_render_context_update(context) & MPV_RENDER_UPDATE_FRAME) != 0;
    });
    const bool update = mpv_render_context_update(mpv->getContext()) & MPV_RENDER_UPDATE_FRAME;
    const bool ready = !showGate || !((draw && update) || heldBack) || showGate();
    double renderMs = 0;
    bool count = false;   // a picture to count when it is on the screen
#ifdef PS4IPTV_HWDEC_VALIDATED
    constexpr auto later = (int64_t) (native::PICTURES_LATER * 1e6);
    mpv_render_frame_info info{};
    if (draw && update)
        mpv_render_context_get_info(mpv->getContext(), {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info});
#endif
    if (draw && update) {
        // mpv keeps the picture it gives and the three before (vo_v7native.c); older ones are its own again
        native::screen::settleVideo(pictureSerial > 2 ? pictureSerial - 2 : 0);
        int zero{0};
        int size[2] = {(int) getSize().x, (int) getSize().y};
        v7_native_picture picture{};
        mpv_render_param r_params[] = {
                {MPV_RENDER_PARAM_SW_SIZE,               size},
                {MPV_RENDER_PARAM_SW_POINTER,            &picture},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &zero},
                {MPV_RENDER_PARAM_INVALID,               nullptr}
        };
        const double t0 = clockx::monotonic();
#ifdef PS4IPTV_HWDEC_VALIDATED
        const int64_t startTime = mpv_get_time_us(mpv->getHandle());
#endif
        static bool renderedOnce = false;   // main thread only: the first video drawing since V7 started
        if (!std::exchange(renderedOnce, true)) exitflow::step(exitflow::Step::FirstRender);
        const int result = mpv_render_context_render(mpv->getContext(), r_params);
        if (result >= 0 && picture.valid) {
            native::screen::setVideo(toScreen(picture));
            pictureSerial = picture.serial;
        } else {
            native::screen::clearVideo();   // (the picture before is mpv's again)
        }
#ifdef PS4IPTV_HWDEC_VALIDATED
        if (result >= 0) {
            if (ready) {
                v7hw::rendered(info.flags, info.target_time > 0 ? info.target_time + later : 0, startTime,
                               mpv_get_time_us(mpv->getHandle()));
                count = true;
            } else {
                heldFlags = info.flags;
            }
        }
#endif
        renderMs = (clockx::monotonic() - t0) * 1000.0;
        timing.add(renderMs);
        if (result >= 0) {
            framesRendered++;
            heldBack = !ready;
        }
        loopwatch::video(renderMs, 0);
    } else if (heldBack && ready) {
        heldBack = false;
#ifdef PS4IPTV_HWDEC_VALIDATED
        v7hw::rendered(heldFlags, 0, 0, 0);   // shown now; untimed (mpv's target for it has passed)
        count = true;
#endif
    }
#ifdef PS4IPTV_HWDEC_VALIDATED
    if (count) {
        double until = 0;
        if (draw && update && (info.flags & MPV_RENDER_FRAME_INFO_PRESENT) && info.target_time > 0) {
            const double left = (double) (info.target_time + later - v7hw::swapLeadUs() - mpv_get_time_us(mpv->getHandle())) * 1e-6;
            until = native::screen::seconds() + std::min(left, 0.08);
        }
        const v7hw::Ticket ticket = v7hw::takeTicket();
        native::screen::atTime(until, [ticket](double at) {
            v7hw::shown(ticket, (int64_t) hwi_clock() - (int64_t) ((native::screen::seconds() - at) * 1e6));
        });
    }
#else
    (void) count;
#endif
    if (draw && framesRendered > 0 && !heldBack) {
        native::screen::drawVideo();
        timing.quads++;
    }
}

#else

class VideoTexture::UpscaleTarget : public GLTextureBuffer {
public:
    UpscaleTarget(const Vector2f &size, GLuint program) : GLTextureBuffer(size, Format::RGBA8), program(program) {}

    ~UpscaleTarget() override {
        if (vertices) glDeleteBuffers(1, &vertices);
    }

    bool prepare() {
        position = glGetAttribLocation(program, "VertexCoord");
        coordinates = glGetAttribLocation(program, "TexCoord");
        matrix = glGetUniformLocation(program, "MVPMatrix");
        sourceSize = glGetUniformLocation(program, "TextureSize");
        sourceSampler = glGetUniformLocation(program, "Texture");
        if (position < 0 || coordinates < 0 || matrix < 0 || sourceSize < 0 || sourceSampler < 0) return false;
        // VideoTexture's normal quad has texture row zero at the top.
        constexpr GLfloat data[] = {-1, 1, 0, 0, -1, -1, 0, 1, 1, 1, 1, 0, 1, -1, 1, 1};
        glGenBuffers(1, &vertices);
        glBindBuffer(GL_ARRAY_BUFFER, vertices);
        glBufferData(GL_ARRAY_BUFFER, sizeof(data), data, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, texID);
        textureParameters();
        glBindTexture(GL_TEXTURE_2D, 0);
        return vertices && verify();
    }

    void draw() const {
        const auto window = c2d_renderer->getSize();
        blit(texID, getSize(), 0, (int) window.x, (int) window.y);
    }

private:
    GLuint program, vertices = 0;
    GLint position = -1, coordinates = -1, matrix = -1, sourceSize = -1, sourceSampler = -1;

    static void textureParameters() {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    void blit(GLuint texture, const Vector2f &size, GLuint framebuffer, int width, int height) const {
        constexpr GLfloat identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, width, height);
        glUseProgram(program);
        glUniformMatrix4fv(matrix, 1, GL_FALSE, identity);
        glUniform2f(sourceSize, size.x, size.y);
        glUniform1i(sourceSampler, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glBindBuffer(GL_ARRAY_BUFFER, vertices);
        glEnableVertexAttribArray(position);
        glVertexAttribPointer(position, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), nullptr);
        glEnableVertexAttribArray(coordinates);
        glVertexAttribPointer(coordinates, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
                              reinterpret_cast<void *>(2 * sizeof(GLfloat)));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray(coordinates);
        glDisableVertexAttribArray(position);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glUseProgram(0);
    }

    bool verify() const {
        // One tiny readback before playback, to reject a linked program that
        // samples the wrong texture, colors or orientation on a real driver.
        const GLTextureBuffer output({16, 16}, Format::RGBA8), input({2, 2}, Format::RGBA8);
        if (!output.available || !input.available) return false;
        constexpr std::array<uint8_t, 16> colors = {224, 16, 48, 255, 16, 192, 64, 255,
                                                   48, 32, 240, 255, 208, 216, 232, 255};
        std::array<GLint, 4> viewport{};
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, input.texID);
        textureParameters();
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, colors.data());
        blit(input.texID, {2, 2}, output.fbo, 16, 16);
        bool pixelsMatch = true;
        for (int i = 0; i < 4; ++i) {
            std::array<uint8_t, 4> got{};
            glReadPixels((i & 1) ? 13 : 2, i >= 2 ? 2 : 13, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got.data());
            for (size_t c = 0; c < got.size(); ++c) {
                pixelsMatch &= std::abs((int) got[c] - colors[i * 4 + c]) <= 2;
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        return pixelsMatch;
    }
};

VideoTexture::VideoTexture(Mpv *m, const c2d::Vector2f &size) : GLTextureBuffer(size, Format::RGBA8) {
    mpv = m;
}

VideoTexture::~VideoTexture() = default;

bool VideoTexture::tryGpuUpscale(int width, int height) {
    if (width < 1 || height < 1 || width >= getSize().x || height >= getSize().y
        || getSize().x * height != getSize().y * width) {
        return false;
    }
    auto *shader = static_cast<GLShader *>(c2d_renderer->getShaderList()->get("interpolation-quilez"));
    if (!shader || glIsProgram(shader->GetProgram()) != GL_TRUE) {
        return false;
    }
    GLint linked = GL_FALSE;
    glGetProgramiv(shader->GetProgram(), GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) return false;

    try {
        auto target = std::make_unique<UpscaleTarget>(Vector2f{float(width), float(height)}, shader->GetProgram());
        if (!target->available || !target->fbo || !target->prepare()) return false;
        upscale = std::move(target);
    } catch (const std::bad_alloc &) {
        return false;
    }
    return true;
}

void VideoTexture::stopGpuUpscale() {
    upscale.reset();
}

void VideoTexture::resetFrameStats() {
    framesRendered = 0;
    timing = RenderTiming();
}

void VideoTexture::onDraw(c2d::Transform &transform, bool draw) {
    if (mpv->getContext() == nullptr) {  // mpv init failed: nothing to render
        GLTextureBuffer::onDraw(transform, false);
        return;
    }
    bool update = mpv_render_context_update(mpv->getContext()) & MPV_RENDER_UPDATE_FRAME;
    // NG20: may what is drawn now be shown (setShowGate)? Asked only for a new picture or one held back.
    const bool ready = !showGate || !((draw && update) || heldBack) || showGate();
    double renderMs = 0, waitMs = 0;   // NG13-FIX2: this pass's part (player/loop_watch.h)
#ifdef PS4IPTV_HWDEC_VALIDATED
    mpv_render_frame_info info{};
    // Render ahead, then cooperatively wait for the VO target while servicing
    // native lifecycle jobs. Same timing order as the physical HWDG13 runner.
    if (draw && update)
        mpv_render_context_get_info(mpv->getContext(), {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info});
#endif
    if (draw && update) {
        int zero{0};
        const GLTextureBuffer &target = upscale ? static_cast<const GLTextureBuffer &>(*upscale) : *this;
        mpv_opengl_fbo mpv_fbo{
                .fbo = (int) target.fbo,
                .w = (int) target.getSize().x, .h = (int) target.getSize().y,
                .internal_format = GL_RGBA8};
        mpv_render_param r_params[] = {
                {MPV_RENDER_PARAM_OPENGL_FBO, &mpv_fbo},
                {MPV_RENDER_PARAM_FLIP_Y,     &zero},
#ifdef PS4IPTV_HWDEC_VALIDATED
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &zero},
#endif
                {MPV_RENDER_PARAM_INVALID,    nullptr}
        };

        double t0 = clockx::monotonic();
#ifdef PS4IPTV_HWDEC_VALIDATED
        const int64_t startTime = mpv_get_time_us(mpv->getHandle());
#endif
        static bool renderedOnce = false;   // main thread only: the first video drawing since V7 started
        if (!std::exchange(renderedOnce, true)) exitflow::step(exitflow::Step::FirstRender);
        int result = mpv_render_context_render(mpv->getContext(), r_params);
#ifdef PS4IPTV_HWDEC_VALIDATED
        // NG23: a picture counts as shown at the swap that shows it. One the show gate holds back is counted when the
        // gate lets it through (below): NG22's colour hold rendered the first picture, kept it off the screen until
        // the clock started, and the swap counter took the hold for a frozen picture (play-colour-hlg, 250 ms)
        if (result >= 0) {
            if (ready) {
                v7hw::rendered(info.flags, info.target_time, startTime, mpv_get_time_us(mpv->getHandle()));
            } else {
                heldFlags = info.flags;
            }
        }
#endif
        renderMs = (clockx::monotonic() - t0) * 1000.0;
        timing.add(renderMs);
        if (result >= 0) {
            framesRendered++;
            heldBack = !ready;
        }
    } else if (heldBack && ready) {
        heldBack = false;
#ifdef PS4IPTV_HWDEC_VALIDATED
        v7hw::rendered(heldFlags, 0, 0, 0);   // shown now; untimed (mpv's target for it has passed)
#endif
    }

    const bool visible = draw && framesRendered > 0 && !heldBack;
    const double quadStart = visible ? clockx::monotonic() : 0;
    if (visible && upscale) {
        upscale->draw();
    } else {
        GLTextureBuffer::onDraw(transform, visible);
    }
    if (visible) {
        timing.quads++;
        timing.quadTotalMs += (clockx::monotonic() - quadStart) * 1000;
    }
#ifdef PS4IPTV_HWDEC_VALIDATED
    // The video quad is already queued. Give the following SDL swap a little
    // lead time to reach the intended refresh even if a short sleep overshoots.
    if ((info.flags & MPV_RENDER_FRAME_INFO_PRESENT) && info.target_time > 0) {
        const double waitStart = clockx::monotonic();
        const int64_t start = mpv_get_time_us(mpv->getHandle());
        const int64_t until = std::min(info.target_time - v7hw::swapLeadUs(), start + 50000);
        while (!exitflow::requested()) {
            const int64_t remaining = until - mpv_get_time_us(mpv->getHandle());
            if (remaining <= 0) break;
            v7hw::pump();
            std::this_thread::sleep_for(std::chrono::microseconds(std::min<int64_t>(remaining, 1000)));
        }
        waitMs = (clockx::monotonic() - waitStart) * 1000.0;
    }
#endif
    if (draw && update) {
        loopwatch::video(renderMs, waitMs);
    }
}

#endif   // V7_NATIVE
