#pragma once
#include "base.h"
#include <gl/GL.h>
#include "libretro.h"
#include <mmsystem.h>
#include <array>

namespace retro {
// Hardware cores render into a private FBO. Pixel conversion and presentation use
// exactly the same surface as software cores, including the desktop overlays.
struct Hardware {
    HWND window{};
    HDC dc{};
    HGLRC context{};
    GLuint fbo{}, texture{}, depth{};
    unsigned maxWidth{}, maxHeight{};
    retro_hw_render_callback hooks{};
    using Bind = void(APIENTRY*)(GLenum, GLuint);
    Bind bind{};
    static retro_proc_address_t lookup(const char* name) {
        auto p = wglGetProcAddress(name);
        if (!p || reinterpret_cast<uintptr_t>(p) <= 3 || p == reinterpret_cast<PROC>(-1))
            p = GetProcAddress(GetModuleHandleW(L"opengl32.dll"), name);
        return reinterpret_cast<retro_proc_address_t>(p);
    }
    template <typename F> F proc(const char* name) {
        auto fn = reinterpret_cast<F>(lookup(name));
        need(fn != nullptr);
        return fn;
    }
    void open(const retro_game_geometry& geom) {
        WNDCLASS wc{};
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = DefWindowProc;
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpszClassName = L"SodaArcade.GL";
        RegisterClass(&wc);
        window = CreateWindow(wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance,
                              nullptr);
        need(window != nullptr);
        dc = GetDC(window);
        PIXELFORMATDESCRIPTOR desc{};
        desc.nSize = sizeof(desc);
        desc.nVersion = 1;
        desc.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        desc.iPixelType = PFD_TYPE_RGBA;
        desc.cColorBits = 32;
        desc.cDepthBits = 24;
        desc.cStencilBits = 8;
        need(SetPixelFormat(dc, ChoosePixelFormat(dc, &desc), &desc));
        context = wglCreateContext(dc);
        need(context && wglMakeCurrent(dc, context));
        if (hooks.context_type == RETRO_HW_CONTEXT_OPENGL_CORE) {
            auto create = proc<HGLRC(WINAPI*)(HDC, HGLRC, const int*)>("wglCreateContextAttribsARB");
            const int attr[] = {
                0x2091, int(hooks.version_major), 0x2092, int(hooks.version_minor), 0x9126, 1, 0};
            auto next = create(dc, nullptr, attr);
            need(next != nullptr);
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(context);
            context = next;
            need(wglMakeCurrent(dc, context));
        }
        maxWidth = std::clamp(geom.max_width, 1920u, 4096u);
        maxHeight = std::clamp(geom.max_height, 1080u, 4096u);
        using Gen = void(APIENTRY*)(GLsizei, GLuint*);
        bind = proc<Bind>("glBindFramebuffer");
        proc<Gen>("glGenFramebuffers")(1, &fbo);
        bind(0x8d40, fbo);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, 0x8058, maxWidth, maxHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        proc<void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint)>("glFramebufferTexture2D")(
            0x8d40, 0x8ce0, GL_TEXTURE_2D, texture, 0);
        proc<Gen>("glGenRenderbuffers")(1, &depth);
        proc<Bind>("glBindRenderbuffer")(0x8d41, depth);
        proc<void(APIENTRY*)(GLenum, GLenum, GLsizei, GLsizei)>("glRenderbufferStorage")(
            0x8d41, 0x88f0, maxWidth, maxHeight);
        proc<void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint)>("glFramebufferRenderbuffer")(0x8d40, 0x821a,
                                                                                           0x8d41, depth);
        need(proc<GLenum(APIENTRY*)(GLenum)>("glCheckFramebufferStatus")(0x8d40) == 0x8cd5);
        glViewport(0, 0, geom.base_width, geom.base_height);
        if (hooks.context_reset)
            hooks.context_reset();
    }
    void read(Pixels& pic) {
        if (!bind || pic.w > maxWidth || pic.h > maxHeight)
            return;
        GLint previous{}, pack{}, stride{};
        glGetIntegerv(0x8caa, &previous);
        glGetIntegerv(0x88ed, &pack);
        glGetIntegerv(GL_PACK_ROW_LENGTH, &stride);
        auto bindBuffer = proc<Bind>("glBindBuffer");
        bindBuffer(0x88eb, 0);
        bind(0x8ca8, fbo);
        glPixelStorei(GL_PACK_ROW_LENGTH, 0);
        glReadPixels(0, 0, pic.w, pic.h, 0x80e1, GL_UNSIGNED_BYTE, pic.data.data());
        glPixelStorei(GL_PACK_ROW_LENGTH, stride);
        bindBuffer(0x88eb, pack);
        bind(0x8ca8, previous);
        if (hooks.bottom_left_origin) {
            auto line = pic.w * 4;
            for (UINT y = 0; y < pic.h / 2; y++) {
                auto p = pic.data.begin() + y * line;
                std::swap_ranges(p, p + line, pic.data.begin() + (pic.h - y - 1) * line);
            }
        }
    }
    ~Hardware() {
        if (context) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(context);
        }
        if (dc)
            ReleaseDC(window, dc);
        if (window)
            DestroyWindow(window);
    }
};
struct Audio {
    HWAVEOUT out{};
    struct Block {
        WAVEHDR header{};
        std::array<int16_t, 2048> data{};
    };
    std::array<Block, 6> queue{};
    unsigned index{}, used{};
    void open(unsigned rate) {
        if (rate < 8000 || rate > 192000)
            return;
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, rate, rate * 4, 4, 16, 0};
        if (waveOutOpen(&out, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            out = nullptr;
    }
    void push(const int16_t* samples, size_t frames) {
        if (!out || !samples)
            return;
        while (frames) {
            auto& block = queue[index];
            auto& h = block.header;
            if (h.dwFlags & WHDR_INQUEUE)
                return;
            auto n = std::min<size_t>(frames, 1024 - used);
            memcpy(block.data.data() + used * 2, samples, n * 4);
            samples += n * 2;
            frames -= n;
            used += unsigned(n);
            if (used == 1024) {
                if (!(h.dwFlags & WHDR_PREPARED)) {
                    h.lpData = reinterpret_cast<LPSTR>(block.data.data());
                    h.dwBufferLength = 4096;
                    waveOutPrepareHeader(out, &h, sizeof(h));
                }
                waveOutWrite(out, &h, sizeof(h));
                used = 0;
                index = (index + 1) % unsigned(queue.size());
            }
        }
    }
    ~Audio() {
        if (out) {
            waveOutReset(out);
            for (auto& block : queue)
                if (block.header.dwFlags & WHDR_PREPARED)
                    waveOutUnprepareHeader(out, &block.header, sizeof(WAVEHDR));
            waveOutClose(out);
        }
    }
};
} // namespace retro
