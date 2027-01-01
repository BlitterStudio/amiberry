"""ROM-free regression checks of CPU, chipset, memory and RTC production paths."""

import os
from pathlib import Path
import platform
import re
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
HEADER = r"""
#include <cassert>
#include <cstdint>
#include <ctime>
#include <vector>
#include <atomic>
#include <thread>
#include <cstring>
using uae_u8 = uint8_t;
using uae_s8 = int8_t;
using uae_u16 = uint16_t;
using uae_s16 = int16_t;
using uae_u32 = uint32_t;
using uae_s32 = int32_t;
using uae_u64 = uint64_t;
using uae_s64 = int64_t;
using uaecptr = uint32_t;
"""


def source(path):
    return (ROOT / path).read_text(encoding="utf-8")


def function(text, signature):
    start = text.index(signature)
    while ";" in text[start:text.index("{", start)]:
        start = text.index(signature, start + len(signature))
    return text[start:text.index("\n}", start) + 2]


def denise_write_batch():
    header = source("src/include/drawing.h")
    capacity = re.search(r"^constexpr int DENISE_FAST_WRITE_BATCH_SIZE\b.*$", header, re.M)[0]
    return capacity + "\n" + function(header, "struct denise_reg_write {") + ";\n"


def staged_denise_writes(custom):
    return "\n".join((
        re.search(r"^static int denise_fast_write_count;$", custom, re.M)[0],
        re.search(r"^static struct denise_reg_write denise_fast_writes\[.*$", custom, re.M)[0],
        re.search(r"^static std::vector<struct denise_reg_write> denise_fast_write_spill;$", custom, re.M)[0],
        function(custom, "void custom_clear_denise_write_batch("),
        function(custom, "static inline void stage_denise_reg_write("),
        function(custom, "static void flush_denise_write_batch("),
        function(custom, "static void next_denise_rga("),
    )) + "\n"


def denise_cck(text):
    helpers = "\n".join(function(text, sig) for sig in (
        "static inline bool denise_nontrigger_bpldat(",
        "static inline bool try_aga_bpldat_write(",
    ))
    template = re.search(r"^template<bool fast_bpldata = false>$", text, re.M)[0]
    cck = function(text, "static inline __attribute__((always_inline)) void do_denise_cck(")
    return helpers + "\n" + template + "\n" + \
        cck.split("\n#else", 1)[0] + "\n" + cck[cck.index("{"):]


def aga_stable_hires(text):
    return function(text, "struct AgaStableSample") + ";\n" + "\n".join(
        function(text, sig) for sig in (
            "static inline AgaStableSample finish_aga_stable_sample(",
            "static inline AgaStableSample compose_aga_stable_sample(",
            "static inline uae_u8 denise_single_sprite_colour_aga(",
            "static NOINLINE void lts_aga_stable_samples(",
            "static void lts_aga_stable_half(int cnt,",
            "static void lts_aga_collision_half(int cnt,",
        )
    ) + "\n"


def aga_sprite_burst(text):
    return function(text, "enum AgaSpriteBurstEvent") + ";\n" + "\n".join(
        function(text, sig) for sig in (
            "static inline bool aga_sprite_half_without_match(",
            "static inline bool aga_sprite_half_lores_clock(",
            "static inline uae_u32 aga_sprite_burst_sample(",
            "static inline int aga_sprite_burst_next_pixel(",
            "static inline unsigned aga_sprite_burst_shift(",
            "static inline uae_u64 aga_sprite_burst_shift_mask(",
            "static inline bool denise_sprite_burst_aga(",
            "static inline void denise_sprite_burst_event_aga(",
            "static inline void denise_sprite_burst_events_aga(",
        )
    ) + "\n"


def aga_dpf_reference():
    """Frozen pre-folding arithmetic; independent of production lookup tables."""
    return r"""
static uae_u8 reference_aga_dpf_index(uae_u8 pix, bool priority, unsigned offset) {
    unsigned pf[2] = {};
    for (unsigned plane = 0; plane < 8; ++plane)
        pf[plane & 1] |= ((pix >> plane) & 1) << (plane / 2);
    uae_u8 val = priority ? (pf[1] ? pf[1] : pf[0]) : (pf[0] ? pf[0] : pf[1]);
    const bool second = priority ? pf[1] != 0 : pf[0] == 0 && pf[1] != 0;
    static const unsigned offsets[] = {0, 2, 4, 8, 16, 32, 64, 128};
    if (second)
        val += offsets[offset];
    return val;
}

static uae_u32 reference_decode_pixel_aga(uae_u8 pix) {
    switch (bplmode) {
        default:
            return denise_colors.acolors[pix ^ bplcon4_denise_xor_val];
        case CMODE_DUALPF: {
            uae_u8 val = reference_aga_dpf_index(
                pix, (bplcon2_denise & 0x40) != 0, (bplcon3_denise >> 10) & 7);
            val ^= bplcon4_denise_xor_val;
            return denise_colors.acolors[val];
        }
        case CMODE_EXTRAHB: {
            pix ^= bplcon4_denise_xor_val;
            if (pix & 0x20) {
                uae_u32 v = (denise_colors.color_regs_aga[pix & 31] >> 1) & 0x7f7f7f;
                return CONVERT_RGB(v);
            }
            return denise_colors.acolors[pix];
        }
        case CMODE_HAM:
            return decode_ham_pixel_aga(pix);
        case CMODE_EXTRAHB_ECS_KILLEHB:
            pix ^= bplcon4_denise_xor_val;
            return denise_colors.acolors[pix & 31];
    }
}
"""


def generate_linetoscr(directory):
    """Run the native generator in its expected two-level output directory."""
    directory = Path(directory)
    work = directory / "src" / "tools" / "gen"
    work.mkdir(parents=True)
    (directory / "sysconfig.h").write_text("", encoding="utf-8")
    (directory / "sysdeps.h").write_text(
        "#include <cstring>\n"
        "#ifdef _WIN32\n"
        "#include <fcntl.h>\n#include <stdlib.h>\n"
        "static const int binary_output = _set_fmode(_O_BINARY);\n"
        "#endif\n",
        encoding="utf-8",
    )
    binary = directory / "genlinetoscr"
    command = shlex.split(os.environ.get("CXX", "c++"))
    subprocess.run(command + [
        "-std=c++17", "-O2", "-I", str(directory),
        str(ROOT / "src/genlinetoscr.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], cwd=work, check=True, timeout=30)
    return sorted((directory / "src").glob("linetoscr*.cpp"))


def cpu_request_modes(text):
    constant = re.search(r"^static constexpr uae_u32 CPU_THREAD_REQUEST_IACK\b.*$", text, re.M)[0]
    return constant + "\n" + function(text, "static inline bool cpu_thread_request_pending(") + "\n"


def served_credit(text):
    """The progress credit of served requests (newcpu.cpp): what
    service_cpu_indirect_request() adds to and the chipset loop takes."""
    insn = re.search(r"^#define CPU_THREAD_INSN_CREDIT\b.*$", text, re.M)[0]
    start = text.index("static uae_s64 cpu_thread_served_credit;")
    return ("\n" + insn + "\n" + text[start:text.index("\n", start) + 1] +
            function(text, "static inline uae_s64 cpu_thread_take_served_credit("))


def wake_main(text):
    """cpu_thread_wake_nap(), cpu_thread_wake_main() and the nap state they
    signal (newcpu.cpp)."""
    start = text.index("static std::mutex cpu_thread_nap_lock;")
    end = text.index("static void cpu_thread_wake_main();", start)
    return ("\n#ifndef NOINLINE\n#define NOINLINE __attribute__((noinline))\n#endif\n" + text[start:end] +
            function(text, "static NOINLINE void cpu_thread_wake_nap(") +
            function(text, "static NOINLINE void cpu_thread_wake_main("))


def run_cpp(code):
    with tempfile.TemporaryDirectory(prefix="amiberry-regression-") as directory:
        cpp = Path(directory) / "test.cpp"
        binary = Path(directory) / "test"
        cpp.write_text(HEADER + code, encoding="utf-8")
        command = shlex.split(os.environ.get("CXX", "c++"))
        subprocess.run(
            command + ["-std=c++17", "-O2", "-pthread", str(cpp), "-o", str(binary)],
            check=True,
        )
        return subprocess.run(
            [str(binary)], check=True, timeout=30, stdout=subprocess.PIPE, text=True
        ).stdout


class EmulatorRegressions(unittest.TestCase):
    def test_osd_columns_match_full_upload_across_surface_and_owner_transitions(self):
        renderer = source("src/osdep/opengl_renderer.cpp")
        header = source("src/osdep/opengl_renderer.h")
        cache = function(header, "struct OsdUploadCache") + ";\n"
        overlay = function(header, "struct GLOverlayState") + ";\n"
        methods = "\n".join(function(renderer, signature) for signature in (
            "void OpenGLRenderer::render_osd(",
            "void OpenGLRenderer::sync_osd_texture(",
            "void OpenGLRenderer::destroy_shaders(",
            "void OpenGLRenderer::destroy_context(",
            "bool OpenGLRenderer::init_context(",
        ))
        run_cpp(r"""
#include <algorithm>
#include <array>
#include <map>
#include <string>
using GLuint = unsigned;
using GLint = int;
using GLenum = unsigned;
using GLfloat = float;
using GLubyte = unsigned char;
using SDL_GLContext = void*;
struct SDL_Window {};
struct SDL_Surface { int w, h, pitch; void* pixels; };
struct AmigaMonitor { SDL_Surface* statusline_surface = nullptr; };
struct amigadisplay { bool picasso_on = false; };
AmigaMonitor AMonitors[2];
amigadisplay adisplays[2];
constexpr int STATUSLINE_CHIPSET = 1, STATUSLINE_RTG = 2;
struct { int leds_on_screen = STATUSLINE_CHIPSET | STATUSLINE_RTG; } currprefs;
enum {
    GL_TEXTURE0, GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER,
    GL_NEAREST, GL_UNPACK_ROW_LENGTH, GL_RGBA, GL_UNSIGNED_BYTE, GL_BLEND,
    GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SCISSOR_TEST, GL_ARRAY_BUFFER,
    GL_STATIC_DRAW, GL_FLOAT, GL_FALSE, GL_TRIANGLE_FAN, GL_FRAMEBUFFER,
    GL_UNPACK_ALIGNMENT, GL_VERSION, GL_RENDERER, GL_VENDOR,
    GL_SHADING_LANGUAGE_VERSION, GL_EXTENSIONS, INVALID_SWAP_INTERVAL
};
struct Texture { int w = 0, h = 0; SDL_GLContext context = nullptr; std::vector<uint8_t> pixels; };
std::map<GLuint, Texture> textures;
GLuint next_texture = 1, bound_texture = 0;
SDL_GLContext current_context = reinterpret_cast<void*>(1);
uintptr_t next_context = 2;
int row_length = 0;
size_t upload_bytes = 0;
unsigned upload_calls = 0;
std::vector<float> vertex_data;
std::array<int, 4> viewport{};
struct Draw {
    std::vector<uint8_t> pixels;
    std::vector<float> vertices;
    std::array<int, 4> viewport;
    int w, h;
} last_draw;
bool glIsTexture(GLuint name) { return textures.count(name) != 0; }
void glGenTextures(int n, GLuint* names) {
    while (n--) { *names = next_texture++; textures[*names++].context = current_context; }
}
void glDeleteTextures(int n, const GLuint* names) { while (n--) textures.erase(*names++); }
void glBindTexture(GLenum, GLuint name) { bound_texture = name; }
void glActiveTexture(GLenum) {}
void glTexParameteri(GLenum, GLenum, GLint) {}
void glPixelStorei(GLenum key, GLint value) { if (key == GL_UNPACK_ROW_LENGTH) row_length = value; }
void transfer(int x, int y, int w, int h, const void* pixels) {
    auto& t = textures.at(bound_texture);
    assert(x >= 0 && y >= 0 && x + w <= t.w && y + h <= t.h);
    assert(row_length >= x + w); // actual source pitch, not the narrow upload width
    const auto* src = static_cast<const uint8_t*>(pixels);
    for (int row = 0; row < h; ++row)
        std::memcpy(t.pixels.data() + (size_t(y + row) * t.w + x) * 4,
                    src + size_t(row) * row_length * 4, size_t(w) * 4);
    upload_bytes += size_t(w) * h * 4;
    ++upload_calls;
}
void glTexImage2D(GLenum, int, int, int w, int h, int, GLenum, GLenum, const void* pixels) {
    auto& t = textures.at(bound_texture);
    t.w = w; t.h = h; t.pixels.assign(size_t(w) * h * 4, 0xcd);
    transfer(0, 0, w, h, pixels);
}
void glTexSubImage2D(GLenum, int, int x, int y, int w, int h, GLenum, GLenum, const void* pixels) {
    transfer(x, y, w, h, pixels);
}
void glEnable(GLenum) {}
void glDisable(GLenum) {}
void glBlendFunc(GLenum, GLenum) {}
void glViewport(int x, int y, int w, int h) { viewport = {x, y, w, h}; }
void glUseProgram(GLuint) {}
void glUniform1i(GLint, int) {}
void glBindVertexArray(GLuint) {}
void glEnableVertexAttribArray(GLuint) {}
void glDisableVertexAttribArray(GLuint) {}
void glBindBuffer(GLenum, GLuint) {}
void glBufferData(GLenum, size_t size, const void* data, GLenum) {
    const auto* floats = static_cast<const float*>(data);
    vertex_data.assign(floats, floats + size / sizeof(float));
}
void glVertexAttribPointer(GLuint, int, GLenum, int, int, const void*) {}
void glDrawArrays(GLenum, int, int) {
    const auto& t = textures.at(bound_texture);
    last_draw = {t.pixels, vertex_data, viewport, t.w, t.h};
}
bool glIsProgram(GLuint n) { return n != 0; }
bool glIsBuffer(GLuint n) { return n != 0; }
bool glIsVertexArray(GLuint n) { return n != 0; }
void glDeleteProgram(GLuint) {}
void glDeleteBuffers(int, const GLuint*) {}
void glDeleteVertexArrays(int, const GLuint*) {}
void glBindFramebuffer(GLenum, GLuint) {}
const GLubyte* glGetString(GLenum) { return reinterpret_cast<const GLubyte*>("test"); }
void crtemu_destroy(void*) {}
void destroy_external_shader(void*) {}
void destroy_shader_preset(void*) {}
void on_screen_joystick_gl_context_destroyed(SDL_GLContext) {}
void minigl_display_release_importer() {}
void amiberry_hw_vsync_pacing_set_blocking(bool) {}
void SDL_GL_DestroyContext(SDL_GLContext context) {
    for (auto i = textures.begin(); i != textures.end(); )
        if (i->second.context == context) i = textures.erase(i); else ++i;
}
SDL_GLContext SDL_GL_CreateContext(SDL_Window*) { return reinterpret_cast<void*>(next_context++); }
bool SDL_GL_MakeCurrent(SDL_Window*, SDL_GLContext context) { current_context = context; return true; }
bool gl_platform_init() { return true; }
const char* SDL_GetError() { return ""; }
#define _T(x) x
template<class... T> void write_log(T...) {}
int pixel_format = 0;
void resolve_gl_pixel_format(int, GLenum&, GLenum&, int&) {}
""" + cache + overlay + r"""
struct OpenGLRenderer {
    GLOverlayState m_overlay;
    OsdUploadCache m_osd_upload;
    SDL_GLContext m_gl_context = current_context;
    struct {
        void* crtemu = nullptr; void* external = nullptr; void* preset = nullptr;
        std::string loaded_name;
        bool bezel_enabled = false;
        GLuint resolve_framebuffer = 0, resolve_texture = 0;
        int resolve_width = 0, resolve_height = 0;
    } m_shader;
    struct {} m_external_upload;
    struct {
        int current_interval = 0; float cached_refresh_rate = 0; bool gl_initialized = false;
    } m_vsync;
    struct { std::string vendor, renderer, version, glsl_version; bool valid = false; } m_gl_info;
    struct { GLenum fmt = 0, type = 0; int bpp = 4; } m_gl_format;
    uint64_t m_frame_failed_generation = 0;
    bool m_minigl_importer_ref = false, m_minigl_probed = false;
    bool has_context() const { return m_gl_context != 0; }
    bool init_osd_shader() { return true; }
    void cache_shader_parameters() {}
    void destroy_shader_resolve_target() {}
    void destroy_bezel() {}
    void destroy_minigl_import() {}
    void destroy_frame_import() {}
    void render_osd(int, int, int, int, int);
    void sync_osd_texture(int, int, int);
    void destroy_shaders();
    void destroy_context();
    bool init_context(SDL_Window*);
};
""" + methods + "\n" + source("tests/osd_full_upload_reference.inc") + r"""
struct Surface {
    std::vector<uint8_t> storage;
    SDL_Surface surface;
    Surface(int w, int h, int padding, int alignment)
        : storage(size_t(w + padding) * 4 * h + alignment, 0xa5),
          surface{w, h, (w + padding) * 4, storage.data() + alignment} { clear(); }
    void clear() {
        for (int y = 0; y < surface.h; ++y)
            std::memset(static_cast<uint8_t*>(surface.pixels) + size_t(y) * surface.pitch, 0, surface.w * 4);
    }
    void pixel(int x, int y, uint32_t value) {
        std::memcpy(static_cast<uint8_t*>(surface.pixels) + size_t(y) * surface.pitch + x * 4, &value, 4);
    }
};
size_t compare(OpenGLRenderer& r, Surface& s, int monid = 0, bool dirty = true) {
    current_context = r.m_gl_context ? r.m_gl_context : current_context;
    AMonitors[monid].statusline_surface = &s.surface;
    if (dirty) r.sync_osd_texture(monid, s.surface.w, s.surface.h);
    const auto source_before = s.storage;
    const size_t before = upload_bytes;
    r.render_osd(monid, 3, 5, s.surface.w + 7, s.surface.h + 9);
    const size_t used = upload_bytes - before;
    assert(row_length == 0);
    const Draw candidate = last_draw;
    GLuint reference;
    glGenTextures(1, &reference);
    osd_full_upload_reference(&s.surface, reference, r.m_overlay,
                              3, 5, s.surface.w + 7, s.surface.h + 9);
    assert(candidate.pixels == last_draw.pixels);
    assert(candidate.vertices == last_draw.vertices);
    assert(candidate.viewport == last_draw.viewport);
    assert(candidate.w == s.surface.w && candidate.h == s.surface.h);
    assert(s.storage == source_before);
    assert(row_length == 0);
    glDeleteTextures(1, &reference);
    return used;
}
int main() {
    // All bytes count, including RGB under zero alpha. Padding is deliberately
    // nonzero; the source pointer is also tested unaligned.
    for (int w : {1, 3, 7, 17, 67}) for (int h : {1, 3, 11})
    for (int pad : {0, 1, 5}) for (int alignment : {0, 1}) {
        OpenGLRenderer r;
        Surface s(w, h, pad, alignment);
        if (alignment) s.pixel(w - 1, h - 1, 0xff123456u);
        compare(r, s);
        s.clear();
        compare(r, s); // conservative first dirty frame clears/seeds empty bounds
        assert(compare(r, s) == 0);
        for (int bit = 0; bit < 32; ++bit) {
            s.clear();
            s.pixel((bit * 7) % w, bit % h, uint32_t(1) << bit);
            compare(r, s); // moves, shrinks, and changes channels without alpha
            assert(compare(r, s) == size_t(h) * 4); // stable one-column transfer
        }
        s.clear();
        s.pixel(0, 0, 0xffffffffu);
        s.pixel(w - 1, h - 1, 0x01000000u);
        compare(r, s); // bounds from different rows, growing to both extremes
        s.clear();
        s.pixel(w / 2, h / 2, 0x00800000u);
        compare(r, s); // must erase both old extremes
        assert(compare(r, s) == size_t(h) * 4);
        s.clear();
        compare(r, s); // nonempty -> empty must clear prior pixels
        assert(compare(r, s) == 0);
        const unsigned calls = upload_calls;
        r.render_osd(0, 3, 5, w + 7, h + 9); // unchanged, not dirty
        assert(upload_calls == calls);
        glDeleteTextures(1, &r.m_overlay.osd_texture); // stale nonzero GL name
        s.pixel(w - 1, h - 1, 0xff123456u);
        compare(r, s, 0, false); // recreation must fully upload even without dirty
        r.destroy_shaders();
    }
    OpenGLRenderer a, b;
    Surface narrow(7, 3, 2, 1), wide(17, 5, 3, 0), same_width_new_height(17, 9, 1, 1);
    narrow.pixel(6, 2, 0xff123456u); wide.pixel(16, 4, 0x12345678u);
    same_width_new_height.pixel(0, 8, 0x01000000u);
    compare(a, narrow, 0);
    compare(b, wide, 1);
    compare(a, wide, 0); // other owner's dimensions must not suppress reallocation
    compare(b, narrow, 1);
    compare(a, same_width_new_height, 0);
    compare(b, wide, 1);
    Surface replacement(17, 5, 7, 1);
    replacement.pixel(1, 4, 0x00800000u);
    compare(a, wide);
    compare(a, replacement); // same texture size, different surface/pitch/content
    for (int cycle = 0; cycle < 3; ++cycle) {
        a.destroy_shaders();
        compare(a, wide, 0, false);
        compare(a, narrow);
        a.destroy_context();
        SDL_Window window;
        assert(a.init_context(&window));
        // Recycled GLuints may name unrelated textures in the new context.
        Texture alien;
        alien.w = 7; alien.h = 3; alien.context = a.m_gl_context;
        alien.pixels.assign(7 * 3 * 4, 0xee);
        textures[a.m_overlay.osd_texture] = alien;
        compare(a, narrow, 0, false);
        compare(a, narrow);
        a.m_gl_context = 0;
        a.destroy_shaders(); // no-context early return must invalidate metadata too
        textures[a.m_overlay.osd_texture].pixels.assign(7 * 3 * 4, 0xdd);
        compare(a, narrow, 0, false);
        a.m_gl_context = current_context;
    }
}
""")

    def test_daynaport_rejects_station_address_changes_before_data_out(self):
        net = source("src/scsinet.cpp")
        definitions = net[net.index("// DaynaPORT commands"):net.index("struct scsi_data_net")]
        analyze = function(net, "bool scsi_net_analyze(")
        run_cpp(definitions + analyze + r"""
int main() {
    int length, direction;
    uae_u8 opcode[10] = {0x40};
    assert(!scsi_net_analyze(opcode, &length, &direction));
    assert(length == 0 && direction == 0);

    uae_u8 set_mode[6] = {0x0c, 0, 0, 0, 4, 0x40};
    assert(!scsi_net_analyze(set_mode, &length, &direction));
    assert(length == 0 && direction == 0);

    set_mode[5] = 0x80; // Ordinary broadcast mode is still accepted.
    assert(scsi_net_analyze(set_mode, &length, &direction));
    assert(length == 0 && direction == 0);
}
""")

    def test_a4092_starts_ncr_scripts_at_the_full_dsp_address(self):
        access = function(source("src/a4092.cpp"), "uae_u32 a4092_access(")
        run_cpp(r"""
constexpr uaecptr A4092_IO_OFFSET = 0x800000, A4092_IO_END = 0x880000, A4092_DSP = 0x80002c;
struct a4092_state {
    uae_u32 dsp = 0xdeadbeef;
    uae_u32 scripts_started_at = 0;
    int flash_cycles = 0;
};
void a4092_io_write(a4092_state *f, uaecptr addr, uae_u8 byte) {
    assert(addr >= A4092_DSP && addr < A4092_DSP + 4);
    int shift = (3 - (addr - A4092_DSP)) * 8;
    f->dsp = (f->dsp & ~(0xffu << shift)) | (static_cast<uae_u32>(byte) << shift);
    // The highest byte of DSP starts the NCR engine in automatic mode.
    if (addr == A4092_DSP)
        f->scripts_started_at = f->dsp;
}
uae_u8 a4092_io_read(a4092_state *, uaecptr) { return 0; }
uae_u8 a4092_flash_cycle(a4092_state *f, uaecptr, bool, uae_u32) {
    ++f->flash_cycles;
    return 0xff;
}
""" + access + r"""
int main() {
    a4092_state f;
    a4092_access(&f, A4092_DSP, 4, true, 0x12345678);
    assert(f.scripts_started_at == 0x12345678);
    a4092_access(&f, 0x7fffc0, 4, true, 0x12345678);
    assert(f.flash_cycles == 1); // SPI clocks once per aligned bus word.
}
""")

    def test_pcmcia_hotplug_waits_for_guest_time_and_discards_reset_queue(self):
        gayle = source("src/gayle.cpp")
        pending = gayle[gayle.index("static int pcmcia_delayed_insert,"):
                        gayle.index("static int external_card_int;")]
        hotplug = "\n".join(function(gayle, sig) for sig in (
            "static void pcmcia_clear_pending_changes(",
            "static int pcmcia_configured_slot(",
            "static void pcmcia_update_hotplug_availability(",
            "uae_u32 gayle_pcmcia_hotplug(",
            "static void pcmcia_apply_hotplug(",
            "static void gayle_hsync(",
        ))
        run_cpp(r"""
using evt_t = long long;
constexpr int MAX_EXPANSION_BOARDS = 3, EXPANSIONTYPE_PCMCIA = 2;
constexpr int CYCLE_UNIT = 512;
constexpr int CHIPSET_CLOCK_PAL = 3546895, CHIPSET_CLOCK_NTSC = 3579545;
constexpr uae_u32 GAYLE_PCMCIA_REMOVE = 1, GAYLE_PCMCIA_INSERT = 2;
struct uae_prefs {
    int cs_pcmcia = 1;
    bool ntscmode = false;
    struct { int device_type; } expansionboard[MAX_EXPANSION_BOARDS] = {{8}, {1}, {2}};
} currprefs, changed_prefs;
struct expansionromtype { int deviceflags; };
const expansionromtype* get_device_expansion_rom(int type) {
    static const expansionromtype card{EXPANSIONTYPE_PCMCIA}, noncard{0};
    return type == 1 || type == 2 ? &card : &noncard;
}
evt_t cycles;
evt_t get_cycles() { return cycles; }
std::atomic<int> pcmcia_card;
int attached_slot;
bool insert_on_unmap;
uae_u32 gayle_pcmcia_hotplug(uae_u32 op);
int pcmcia_eject2(uae_prefs*) { pcmcia_card = 0; return attached_slot; }
void pcmcia_card_check(int, int slot) { pcmcia_card = 1; attached_slot = slot - 1; }
void gayle_map_pcmcia() {
    if (insert_on_unmap) {
        insert_on_unmap = false;
        // An indirect guest trap can submit while the chipset thread ejects.
        std::thread t([] { assert(gayle_pcmcia_hotplug(2) == 0x50434d00); });
        t.join();
    }
}
void rethink_gayle() {}
void devices_rethink_all(void (*)()) {}
int idedrive[5], archoshd[1];
bool ide_interrupt_hsync(int) { return false; }
bool checkpcmciane2000irq() { return false; }
""" + pending + hotplug + r"""
int main() {
    for (bool ntsc : {false, true}) {
        currprefs.ntscmode = ntsc;
        pcmcia_clear_pending_changes();
        pcmcia_update_hotplug_availability();
        cycles = 512 * 1000;
        pcmcia_card = 1;
        attached_slot = 2;
        assert(gayle_pcmcia_hotplug(1) == 0x50434d01);
        assert(gayle_pcmcia_hotplug(2) == 0x50434d01);
        const auto removed_at = cycles;
        gayle_hsync();
        assert(gayle_pcmcia_hotplug(0) == 0x50434d00);
        const auto clock = ntsc ? 3579545LL : 3546895LL;
        const auto line = (ntsc ? 228LL : 227LL) * 512;
        while ((cycles + line - removed_at) * 2 < clock * 512) {
            cycles += line;
            gayle_hsync();
            assert(gayle_pcmcia_hotplug(0) == 0x50434d00);
        }
        cycles += line;
        gayle_hsync();
        assert(gayle_pcmcia_hotplug(0) == 0x50434d01 && attached_slot == 2);

        gayle_pcmcia_hotplug(1);
        gayle_pcmcia_hotplug(2);
        gayle_hsync();
        pcmcia_clear_pending_changes();
        cycles = 0;
        gayle_hsync();
        assert(gayle_pcmcia_hotplug(0) == 0x50434d00);
        gayle_pcmcia_hotplug(2);
        gayle_hsync();
        assert(gayle_pcmcia_hotplug(0) == 0x50434d01 && attached_slot == 1);

        insert_on_unmap = true;
        gayle_pcmcia_hotplug(1);
        gayle_hsync();
        assert(gayle_pcmcia_hotplug(0) == 0x50434d00);
        cycles += clock * 512 / 2 + 1;
        gayle_hsync();
        assert(gayle_pcmcia_hotplug(0) == 0x50434d01);
    }
    currprefs.cs_pcmcia = 0;
    pcmcia_update_hotplug_availability();
    assert(gayle_pcmcia_hotplug(0) == 0);
    currprefs.cs_pcmcia = 1;
    currprefs.expansionboard[1].device_type = currprefs.expansionboard[2].device_type = 0;
    pcmcia_update_hotplug_availability();
    assert(gayle_pcmcia_hotplug(0) == 0);
}
""")

    @unittest.skipUnless(os.name == "posix", "uses native POSIX FIFO and file descriptors")
    def test_serial_output_append_creation_and_fifo(self):
        serial = source("src/osdep/amiberry_serial.cpp")
        backend = "\n".join(function(serial, sig) for sig in (
            "static bool serial_output_is_pipe(",
            "static bool open_serial_output(",
            "int openser (",
            "void closeser (",
            "int readser(",
            "int readseravail(",
            "static bool serial_has_host_output(",
            "static bool outser(",
            "void writeser_flush(",
            "void writeser(",
            "int checkserwrite(",
        ))
        run_cpp(r"""
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
using TCHAR = char;
using STAT = struct stat;
#define _T(s) s
#define _tcsnicmp strncasecmp
#define O_BINARY 0
#define FALSE false
void write_log(const char*, ...) {}
int host_stat(const char* path, STAT* st) { return stat(path, st); }
int host_open(const char* path, int flags, int mode) { return open(path, flags, mode); }
struct { bool use_serial = true; } currprefs;
int serial_output_fd = -1, serialconn;
int dataininput, dataininputcnt, datainoutput;
uae_u8 inputbuffer[100], outputbuffer[100];
bool tcpserial;
int opentcp(const char*) { return 0; }
void closetcp() {}
bool tcp_is_connected() { return false; }
void tcp_disconnect() {}
constexpr int UAE_SELECT_ERROR = -1;
int uae_socket_select_read(int) { return 0; }
int uae_socket_read(int, char*, int) { return 0; }
int uae_socket_write(int, const char*, int) { return 0; }
void writeser_flush();
""" + backend + r"""
int main() {
    char dir[] = "/tmp/amiberry-serial-XXXXXX";
    assert(mkdtemp(dir));
    const auto path = std::string(dir) + "/uart";
    const auto spec = "FILE:" + path;
    assert(!openser(path.c_str()) && access(path.c_str(), F_OK) == -1 && errno == ENOENT);
    assert(openser(spec.c_str()));
    writeser(0xff);
    writeser(0);
    closeser();

    assert(openser(path.c_str()));
    bool breakcond = true;
    uae_u8 byte;
    assert(!readseravail(&breakcond) && !breakcond && !readser(&byte));
    writeser(10);
    closeser();

    auto* file = fopen(path.c_str(), "rb");
    assert(file && fgetc(file) == 255 && fgetc(file) == 0 && fgetc(file) == 10 && fgetc(file) == EOF);
    fclose(file);
    assert(unlink(path.c_str()) == 0);
    assert(mkfifo(path.c_str(), 0600) == 0);
    assert(!openser(spec.c_str()));

    // Opening and sending with no external reader must not block or SIGPIPE.
    assert(openser(path.c_str()) && checkserwrite(1));
    writeser(0x81);
    assert(!readseravail(nullptr) && !readser(&byte));
    for (int expected : {0x81, 0x82}) {
        const int reader = open(path.c_str(), O_RDONLY | O_NONBLOCK);
        assert(reader >= 0);
        assert(read(reader, &byte, 1) == 1 && byte == expected);
        close(reader);
        if (expected == 0x81)
            writeser(0x82);
    }
    closeser();
    assert(unlink(path.c_str()) == 0 && rmdir(dir) == 0);
}
""")

    def test_aga_fine_scroll_and_sprite_comparisons_keep_hardware_positions(self):
        text = source("src/drawing.cpp")
        state = text[text.index("struct denise_spr\n{"):text.index("static uae_u16 bplcoltable[256];")]
        run_cpp(r"""
#include <algorithm>
#if defined(__aarch64__)
#include <arm_neon.h>
#define HAVE_NEON
#endif
constexpr int MAX_SPRITES = 8, RES_SUPERHIRES = 2;
bool aga_mode = true, ecs_denise, denise_ecsshres;
struct { int collision_level = 3; } currprefs;
int hresolution, denise_res;
int bplcon1_denise, bplcon1_shift[2], bplcon1_shift_full[2];
int bplcon1_shift_full_masked[2], bplcon1_shift_mask, bplcon1_shift_mask_full;
int fetchmode_mask_denise = 15, reswitch_unalign;
bool lts_request;
int denise_xposmask, denise_xposmask_mask_lores;
int denise_hcounter, denise_hcounter_new, denise_spr_nearestcnt;
void select_lts() {}
""" + state + "".join(function(text, signature) + "\n" for signature in (
            "static bool aga_subpixel_collisions(",
            "static inline int spr_nearest_distance(",
            "static void spr_nearest(",
            "static void spr_arm(",
            "static void spr_arms(",
            "static void sprwrite(",
            "static void update_bplcon1(",
            "static void matchsprites2_aga(",
        )) + r"""
static int reference_nearest(const int *x, int count, int current, int next, int alias) {
    int nearest = 0x7fffffff;
    for (int i = 0; i < count; ++i)
        for (int cnt : {current, next}) {
            int diff = x[i] - cnt;
            if (alias) {
                diff = (x[i] & 255) - cnt;
                if (diff < 0)
                    diff = (x[i] | 256) - cnt;
            }
            if (diff >= 0)
                nearest = std::min(nearest, diff);
        }
    return nearest;
}

int main() {
    // All list sizes, both aliases, independent current/new positions,
    // a negative fast-mode strobe position, wrap, and no eligible lane.
    uae_u32 rng = 0x1397bde;
    for (int trial = 0; trial < 64; ++trial) {
        int x[] = {0, 1, 253, 254, 255, 256, 257, 511};
        if (trial)
            for (int &position : x) {
                rng = rng * 1664525u + 1013904223u;
                position = (rng >> 16) & 511;
            }
        for (int count = 0; count <= MAX_SPRITES; ++count) {
            uae_u16 packed[MAX_SPRITES]{};
            for (int i = 0; i < count; ++i)
                packed[i] = SPRITE_XPOS_ARMED | (x[i] << 2) | (i & 3);
            for (int alias : {0, 256})
                for (int current : {-8, -1, 0, 1, 254, 255, 256, 257, 510, 511})
                    for (int next : {-8, -1, 0, 1, 254, 255, 256, 257, 510, 511})
                        assert(spr_nearest_distance(packed, count, current, next, alias)
                            == reference_nearest(x, count, current, next, alias));
        }
    }

    auto &sprite = dspr[0];
    for (hresolution = 0; hresolution <= 2; ++hresolution)
        for (int fine = 0; fine < 4; ++fine) {
            bplcon1_denise = fine << 8;
            update_bplcon1();
            assert(bplcon1_shift_full[0] == fine);
            assert(bplcon1_shift_full_masked[0] == (fine & ~(3 >> hresolution)));
            denise_xposmask = 0x7fc | (3 & ~(3 >> hresolution));
            sprwrite(0, 10);
            sprwrite(2, (fine & 2 ? 0x10 : 0) | (fine & 1 ? 8 : 0));
            sprite.dataas64 = 0;
            sprite.dataa64 = 1;
            spr_arm(&sprite, 1);
            for (denise_hcounter = 16; denise_hcounter <= 21; ++denise_hcounter) {
                denise_hcounter_new = denise_hcounter;
                spr_nearest();
                const int corrected[] = {8, 4, 0, -1, -2, -12};
                assert(denise_spr_nearestcnt == corrected[denise_hcounter - 16]);
            }
            for (int cnt = 80; cnt < 84; ++cnt) {
                matchsprites2_aga(cnt);
                assert(sprite.dataas64 == (cnt >= 80 + fine ? 1u : 0u));
            }
            spr_arms(&sprite, 0);
            spr_arm(&sprite, 0);
        }

    // CTL removes a middle entry, POS moves a compacted entry, and the
    // disarmed entry is appended on rearm. Hits must use that list order.
    hresolution = bplcon1_denise = 0;
    for (int num : {6, 0, 4, 1, 7, 3, 2, 5}) {
        sprwrite(num * 8, num & 1 ? 0 : 0x80);
        sprwrite(num * 8 + 2, num & 2 ? 8 : 0);
        spr_arm(&dspr[num], 1);
    }
    sprwrite(2, 0);
    sprwrite(4 * 8, 0x81);
    spr_arm(&dspr[0], 1);
    for (int collision : {0, 3}) {
        currprefs.collision_level = collision;
        for (int high_mask : {0x3fc, 0x7fc}) {
            denise_xposmask = high_mask;
            for (int cnt : {0, 1, 2, 7, 8, 1024, 1025, 1032, 2047}) {
                for (int num = 0; num < MAX_SPRITES; ++num) {
                    auto &s = dspr[num];
                    spr_arms(&s, 0);
                    s.dataa64 = num == 3 ? 0 : num + 1;
                    s.dataas64 = 0xffff;
                    s.shiftercopydone = num == 7;
                }
                matchsprites2_aga(cnt);
                int matched = 0;
                for (int num : {6, 4, 1, 7, 3, 2, 5, 0}) {
                    const int x = (num & 1 ? 0 : 1024) + (num == 4 ? 8 : 0) + (num & 2 ? 1 : 0);
                    const int mask = high_mask | (collision ? 3 : 0);
                    const bool hit = (cnt & mask) == (x & mask);
                    const auto &s = dspr[num];
                    assert(s.dataas64 == (hit && num != 7 ? s.dataa64 : 0xffff));
                    assert(s.shiftercopydone == (num == 7 && !hit));
                    if (hit && num != 7 && num != 3)
                        assert(dprspts[matched++] == &s);
                }
                assert(!dprspts[matched]);
            }
        }
    }
}
""")

    def test_denise_collision_sampling_and_unaligned_borderblank(self):
        text = source("src/drawing.cpp")
        run_cpp(r"""
#include <algorithm>
#define AMIBERRY
#define RES_LORES 0
#define RES_HIRES 1
#define RES_SUPERHIRES 2
#define RES_MAX 2
#define BLANK_COLOR 0
#define NOINLINE
constexpr int CMODE_HAM = 1, SPRITE_NEAREST_MIN = -3;
uae_u64 bplxdat3_64[8];
int denise_spr_nearestcnt, decoded_samples;
bool aga_mode = true;
struct { int collision_level = 3, gfx_lores_mode = 0; } currprefs;
int hresolution, hresolution_inv, hresolution_add;
int denise_res, denise_res_size, denise_spr_nr_armed = 1, denise_spr_nr_armeds = 1;
int bplcon1_denise;
bool denise_odd_even, denise_bplfmode64;
int bplshiftcnt[2], bplcon1_shift_full[2], bplcon1_shift_mask_full = 63;
bool bpldat_copy[2];
int aga_unalign0, aga_unalign1, denise_hcounter, denise_hcounter_cmp;
int denise_hcounter_next, internal_pixel_cnt, denise_pixtotal;
int denise_hbstrt_lores = -1, denise_hbstop_lores = -1;
int denise_hstrt = -1, denise_hstop = -1, denise_phbstrt = -1, denise_phbstop = -1;
int denise_strlong_hd = -1, denise_brdstop = -1, denise_brdstrt = -1;
bool exthblankon_aga, denise_blank_active, sprites_hidden, sprites_hidden2;
bool denise_hdiw = true, bpl1dat_trigger = true;
uae_u32 bordercolor, fullblack, last_bpl_pix, clxdat, bplcoltable[256];
uae_u8 loaded_pix, loaded_pixs[4];
struct { uae_u32 acolors[256]; } denise_colors;
uae_u32 dtbuf[2][4], output1[8], output2[8];
uae_u8 dtgbuf[2][4];
uae_u32 *buf1 = output1, *buf2 = output2, *denise_pixtotal_max_buf_1x = output1 + 8;
uae_u32 *denise_pixtotal_max_buf_2x = output1 + 7;
uae_u8 *gbuf;
int lol, sprite_samples, collision_mask, shifts;
int crop_start, crop_end;
int bpl1dat_unalign, spr_unalign_reg[2], delayed_fmode, fmode_denise;
int bplcon4_denise_xor_val, bplcon4_denise_xor_val2, sbasecol[2], sbasecol2[2];
int aga_delayed_color_idx = -1, bplmode, bplmode_new;
void do_hbstrt(int) {} void do_hbstop(int) {}
void do_aga_unaligned0() {
    if (aga_delayed_color_idx >= 0)
        denise_colors.acolors[3] = 0xabc;
}
void do_aga_unaligned1(int) {
    if (bplcon4_denise_xor_val != bplcon4_denise_xor_val2)
        denise_colors.acolors[3] = 0xdef;
}
void do_hstrt_aga(int) {} void do_hstop_aga(int) {}
void do_phbstrt_aga(int) {} void do_phbstop_aga(int) {}
int strlongs; void copy_strlong() { strlongs++; }
bool exthblankon_ecs; int denise_strlong_lores = -1;
void matchsprites_aga(int cnt) { assert(cnt == 80 + internal_pixel_cnt); }
bool denise_sprite_burst_aga(uae_u32 (&)[4], uae_u64&) { return false; }
bool denise_sprite_uniform_half_aga(int&, int&, int, int, bool) { return false; }
void denise_sprite_burst_events_aga(uae_u64&, int) { assert(false); }
bool bpldualpf, bpldualpfpri;
int dblpf_ms[256], dblpf_ms1[256], dblpf_ms2[256];
uae_u32 plf_sprite_mask, magic_sprite_mask, debug_sprite_mask;
struct { bool attached; } dspr[8];
uae_u8 sprcolmask;
uae_u16 clxcon_bpl_enable_aa, clxcon_bpl_enable_55, clxcon_bpl_match_aa, clxcon_bpl_match_55;
uae_u8 getbpl_aga() { return 1; }
void shiftbpl8_64() { shifts++; } void shiftbpl8_32() { shifts++; }
void shiftbpl8e_64() {} void shiftbpl8e_32() {}
void shiftbpl8o_64() {} void shiftbpl8o_32() {}
void copybpl8_64() {} void copybpl8e_64() {} void copybpl8o_64() {}
uae_u32 decode_pixel_aga(uae_u8 p) { ++decoded_samples; return p; }
uae_u32 denise_render_sprites_aga(int add) {
    assert(add == 1); sprite_samples++; return 0x20004;
}
void denise_collide_sprites(uae_u8 p, uae_u32 sv) {
    collision_mask |= 1U << p;
    assert(sv == 0x20004);
}
void track_autoscale_picture_span(int start, int end) {
    if (start < crop_start) crop_start = start;
    if (end > crop_end) crop_end = end;
}
bool playfield_has_priority;
uae_u8 denise_sprite_colour(uae_u8 p, uae_u32) { return playfield_has_priority ? 0 : p; }
uae_u32 filter_pixel(uae_u32 p, uae_u32) { return p; }
int denise_hstrt_lores = -1, denise_hstop_lores = -1, bplcon1_shift[2], bplcon1_shift_mask;
bool exthblankon_ecsonly, denise_csync_blanken, denise_csync_blanken2, denise_vblank_active;
bool decode_specials;
uae_u32 sprite_pixdata;
void do_hstrt_ecs(int) {} void do_hstop_ecs(int) {}
void burst_enable() {} void burst_disable() {}
void do_exthblankon_ecs() {} void hstart_new() {} void matchsprites(int) {}
void do_ecs_unaligned1() {} void do_ecs_unaligned() {}
void shiftbpl6() {} void shiftbpl6e() {} void shiftbpl6o() {}
void copybpl6() {} void copybpl6e() {} void copybpl6o() {}
uae_u8 getbpl6() { return 0; }
uae_u8 decode_denise_specials(uae_u8 p) { return p; }
uae_u32 decode_pixel(uae_u8 p) { return p; }
uae_u32 denise_render_sprites() { return 0; }
uae_u8 denise_render_sprites_ecs(uae_u8 p, uae_u8, uae_u32) { return p; }
""" + function(text, "static bool aga_subpixel_collisions(") +
                function(text, "static inline void denise_track_sprites_aga(") +
                function(text, "static uae_u8 denise_render_sprites_aga(") +
                function(text, "static inline void shift_aga_bitplanes(") +
                function(text, "static inline void advance_aga_bitplanes(") +
                function(text, "static inline void advance_aga_bitplane_burst(") +
                function(text, "static inline void emit_aga_subpixel(") +
                function(text, "static inline void finish_aga_subpixel_half(") +
                function(text, "static void lts_unaligned_aga(int cnt,") +
                function(text, "static inline bool aga_sprite_half_without_match(") +
                aga_stable_hires(text) +
                function(text, "static void lts_unaligned_ecs(int cnt,") + r"""
int main() {
    bplcoltable[4] = 1; // A collision on the last hardware sample is not lost to decimation.
    for (auto render : {lts_unaligned_aga, lts_aga_collision_half})
    for (hresolution = 0; hresolution <= 2; ++hresolution)
    for (currprefs.gfx_lores_mode = 0; currprefs.gfx_lores_mode <= 1; ++currprefs.gfx_lores_mode)
        for (denise_res = 0; denise_res <= 2; ++denise_res) {
            if (render == lts_aga_collision_half && hresolution == RES_SUPERHIRES)
                continue;
            hresolution_inv = 2 - hresolution;
            hresolution_add = 1 << hresolution;
            denise_res_size = 1 << denise_res;
            bplshiftcnt[0] = bplshiftcnt[1] = 0;
            sprite_samples = collision_mask = shifts = internal_pixel_cnt = 0;
            crop_start = 100;
            crop_end = 0;
            clxdat = 0;
            for (int i = 0; i < 4; ++i) {
                loaded_pixs[i] = i + 1;
                denise_colors.acolors[i + 1] = 0x101 + i;
            }
            buf1 = output1; buf2 = output2;
            render(20, 21, 0);
            assert(sprite_samples == 4);
            assert(collision_mask == 0x1e);
            assert(crop_start == 0 && crop_end == 3 + (1 << hresolution_inv));
            assert(clxdat == 1);
            assert(shifts == (1 << denise_res));
            assert(internal_pixel_cnt == 4);
            const int output_count = 1 << hresolution;
            assert(buf1 - output1 == output_count);
            const int offset = currprefs.gfx_lores_mode && hresolution == RES_HIRES ? 1 : 0;
            for (int i = 0; i < output_count; ++i)
                assert(output1[i] == 0x101u + offset + (i << hresolution_inv));
        }
    currprefs.gfx_lores_mode = 0;
    hresolution = RES_HIRES;
    hresolution_inv = 1;
    hresolution_add = 2;
    denise_res = 0;
    denise_res_size = 1;
    for (int half = 0; half < 2; ++half) {
        aga_delayed_color_idx = half == 0 ? 3 : -1;
        bplcon4_denise_xor_val2 = half;
        for (int i = 0; i < 4; ++i) {
            loaded_pixs[i] = i + 1;
            denise_colors.acolors[i + 1] = 0x101 + i;
        }
        sprite_samples = collision_mask = internal_pixel_cnt = 0;
        buf1 = output1; buf2 = output2;
        lts_aga_collision_half(20, 21, half);
        assert(output1[0] == 0x101 && output1[1] == (half ? 0xdef : 0xabc));
    }
    // A repeat may reuse its colour/collision result, not its crop coordinate.
    bplcon4_denise_xor_val2 = 0;
    for (int i = 0; i < 4; ++i)
        loaded_pixs[i] = 1 + i / 2;
    sprite_samples = collision_mask = internal_pixel_cnt = 0;
    crop_start = 100;
    crop_end = 0;
    buf1 = output1; buf2 = output2;
    lts_aga_collision_half(20, 21, 0);
    assert(output1[0] == 0x101 && output1[1] == 0x102);
    assert(collision_mask == 0x06 && crop_start == 0 && crop_end == 5);
    // Priority hides the sprite colour, not its collision against either
    // repeated playfield sample. Both output latches take the playfield.
    playfield_has_priority = true;
    for (int i = 0; i < 4; ++i)
        loaded_pixs[i] = 1 + i / 2;
    sprite_samples = collision_mask = internal_pixel_cnt = 0;
    buf1 = output1; buf2 = output2;
    lts_aga_collision_half(20, 21, 0);
    assert(output1[0] == 1 && output1[1] == 2 && collision_mask == 0x06);
    playfield_has_priority = false;
    // Opaque sprites hide the colour but must not stop the four HAM updates.
    bplmode = bplmode_new = CMODE_HAM;
    currprefs.gfx_lores_mode = 1;
    lol = 1;
    decoded_samples = sprite_samples = collision_mask = internal_pixel_cnt = 0;
    for (int i = 0; i < 4; ++i) {
        loaded_pixs[i] = i + 1;
        dtbuf[1][i] = 0x500 + i;
        dtgbuf[1][i] = 0x20 + i;
    }
    uae_u8 genlock[2] = {};
    gbuf = genlock;
    buf1 = output1; buf2 = output2;
    lts_aga_collision_half(20, 21, 0);
    assert(decoded_samples == 4 && collision_mask == 0x1e);
    assert(output1[0] == 0x501 && output1[1] == 0x503);
    assert(genlock[0] == 0x21 && genlock[1] == 0x23);
    gbuf = nullptr;
    lol = 0;
    bplmode = bplmode_new = 0;
    currprefs.gfx_lores_mode = 0;
    currprefs.collision_level = 0;
    hresolution = 0;
    assert(!aga_subpixel_collisions());
    currprefs.collision_level = 3;
    denise_spr_nr_armed = 0;
    denise_spr_nr_armeds = 0;
    denise_res = 0;
    assert(!aga_subpixel_collisions());
    bplcon1_denise = 0x0100;
    assert(aga_subpixel_collisions());
    aga_mode = false;
    assert(!aga_subpixel_collisions());

    // At the last border subpixel, neither chipset previews COLOR00
    // unless the guest or DMA has written BPL1DAT.
    hresolution = RES_SUPERHIRES;
    hresolution_inv = 0;
    hresolution_add = 4;
    denise_res = RES_SUPERHIRES;
    denise_res_size = 4;
    denise_hdiw = false;
    denise_hstrt = 81;
    denise_brdstop = 80;
    bordercolor = 0x00112233;
    denise_colors.acolors[0] = 0x00445566;
    for (auto render : {lts_unaligned_aga, lts_unaligned_ecs}) {
        aga_mode = render == lts_unaligned_aga;
        for (bool fetched : {false, true}) {
            bpl1dat_trigger = fetched;
            internal_pixel_cnt = 0;
            buf1 = output1; buf2 = output2;
            render(20, 21, 0);
            assert(output1[0] == (fetched ? 0x00445566u : 0x00112233u));
        }
    }

    // Unaligned OCS/ECS lines see STRLONG too, unless extended blanking is on.
    denise_strlong_lores = 21;
    for (bool extended : {false, true}) {
        exthblankon_ecs = extended;
        strlongs = 0;
        internal_pixel_cnt = 0;
        buf1 = output1; buf2 = output2;
        lts_unaligned_ecs(20, 21, 0);
        assert(strlongs == (extended ? 0 : 1));
    }
}
""")

    def test_beamcon0_lightpen_disable_selects_live_position_without_mode_change(self):
        custom = source("src/custom.cpp")
        flags = re.findall(r"^#define BEAMCON0_\w+.*$", source("src/include/custom.h"), re.M)
        run_cpp("\n".join(flags) + r"""
#define STATIC_INLINE static inline
#define write_log(...) ((void)0)
uae_u16 beamcon0, new_beamcon0, beamcon0_saved;
bool ecs_agnus = true, need_vdiw_check, lightpen_triggered = true;
int vpos = 120, vpos_lpen = 30, hhpos = 75, hhpos_lpen = 14;
void dumpsync() {} void check_harddis() {} void update_agnus_vb() {}
void init_beamcon0() { assert(false); }
""" + "\n".join(function(custom, signature) for signature in (
            "static void BEAMCON0(",
            "STATIC_INLINE int islightpentriggered(",
            "static int GETVPOS(",
            "static uae_u16 HHPOSR(",
        )) + r"""
int main() {
    assert(GETVPOS() == 30 && HHPOSR() == 14);
    BEAMCON0(BEAMCON0_LPENDIS);
    assert(GETVPOS() == 120 && HHPOSR() == 75);
    BEAMCON0(0);
    assert(GETVPOS() == 30 && HHPOSR() == 14);
}
""")

    def test_bitplane_refresh_conflict_moves_both_pointers_by_one_increment(self):
        custom = source("src/custom.cpp")
        header = source("src/include/custom.h")
        cycles = "\n".join(re.findall(r"^#define CYCLE_(?!PIPE)\w+.*$", header, re.M))
        run_cpp(cycles + "\n" + function(header, "struct rgabuf {") + r""";
struct rgabuf slot;
rgabuf *read_rga_in() { return &slot; }
rgabuf *read_rga_out() { return &slot; }
bool check_rga_out() { return true; }
void clear_rga(rgabuf *) { assert(false); }
struct sprite { uaecptr pt; } spr[8];
struct { uae_u16 chipset_latch_rw; } regs;
uaecptr bplpt[8], refptr, hhbpl, hhspr;
uae_u32 ref_ras_add, refmask;
uae_u16 fmode, diwstrt, bplcon0, bplhstop, sprhstop, prev_strobe;
int vpos, bpl1mod, bpl2mod, bprun, agnus_hpos, sprite_width, fetchmode_bytes;
int fetchmode_fmode_bpl, fetchmode_fmode_spr;
bool ecs_agnus, aga_mode, dmal_next, custom_disabled;
uae_u64 last_rga_cycle;
uae_u64 get_cycles() { return 0; }
void process_dmal(int) {} void INTREQ_INT(int, int) {} void write_drga_strobe(uae_u16) {}
void process_copper(rgabuf *) {} void process_blitter(rgabuf *) {}
uae_u16 fetch16(rgabuf *) { return 0; }
uae_u32 fetch32_spr(rgabuf *) { return 0; }
uae_u32 fetch32_bpl(rgabuf *) { return 0; }
uae_u64 fetch64(rgabuf *) { return 0; }
uae_u64 wordto64convert(int, uae_u16 v) { return v; }
void write_drga_dat_spr(uae_u16, uaecptr, uae_u32) {}
void write_drga_dat_spr_wide(uae_u16, uaecptr, uae_u64) {}
void write_drga_dat_bpl16(uae_u16, uaecptr, uae_u16) {}
void write_drga_dat_bpl64(uae_u16, uaecptr, uae_u64) {}
void SPRxCTL(uae_u16, int) {} void SPRxPOS(uae_u16, int) {}
void dmal_emu_audio(rgabuf *, int) {}
uaecptr audio_getloadpt(int, bool) { return 0; }
bool is_accurate_disk() { return true; }
bool dmal_emu_disk(rgabuf *, int, bool, bool) { return false; }
uae_u16 chipmem_wget_indirect(uaecptr) { return 0; }
void chipmem_wput_indirect(uaecptr, uae_u16) {}
""" + "\n".join(function(custom, signature) for signature in (
            "static void write_rga_update(",
            "static void bitplane_rga_ptmod(void)",
            "static void addmodfm(",
            "static void handle_rga_out(void)",
        )) + r"""
int main() {
    ref_ras_add = 0x200;
    refmask = 0x1fffff;
    fetchmode_bytes = 2;
    bpl1mod = 8;
    // A register in BPL1DAT's range after the address AND, and one outside it.
    const uae_u32 conflicts[][2] = { { CYCLE_REFRESH, 0x1fe }, { CYCLE_STROBE, 0x03c } };
    for (const auto &conflict : conflicts) {
        refptr = 0x1000;
        bplpt[0] = 0x20000;
        slot = {};
        slot.type = conflict[0] | CYCLE_BITPLANE;
        slot.reg = conflict[1] & 0x110;
        slot.bpldat = 8;
        slot.alloc = 1;
        slot.p = &refptr;
        slot.pv = refptr;
        bitplane_rga_ptmod();
        handle_rga_out();
        // Both addresses merge, then advance by refresh OR modulo, not by a fetch.
        assert(refptr == 0x21208);
        assert(bplpt[0] == 0x21208);
    }
}
""")

    def test_aga_bitplane_burst_keeps_shift_then_partial_word_reload(self):
        drawing = source("src/drawing.cpp")
        common = source("src/linetoscr_common.cpp")
        shifters = "".join(
            function(common, f"STATIC_INLINE void shiftbpl8{parity}_{width}(") + "\n"
            for parity in ("", "e", "o") for width in (32, 64)
        )
        reloads = "".join(
            function(common, f"STATIC_INLINE void copybpl8{parity}_64(") + "\n"
            for parity in ("", "e", "o")
        )
        run_cpp(r"""
#define RES_SUPERHIRES 2
#define NOINLINE
#define STATIC_INLINE static inline
#if defined(__aarch64__)
#include <arm_neon.h>
#define HAVE_NEON
#endif
uae_u64 bplxdat3_64[8], bplxdat2_64[8];
int denise_planes, denise_res_size, bplshiftcnt[2];
int bplcon1_shift_mask_full = 63, bplcon1_shift_full[2];
bool denise_odd_even, denise_bplfmode64, bpldat_copy[2];
uae_u8 loaded_pix, loaded_pixs[4];
""" + shifters + reloads +
            function(common, "STATIC_INLINE uae_u8 getbpl8_64(") +
            "static uae_u8 getbpl_aga() { return getbpl8_64(); }\n" +
            function(drawing, "static inline void shift_aga_bitplanes(") +
            function(drawing, "static inline void advance_aga_bitplanes(") +
            function(drawing, "static inline void advance_aga_bitplane_burst(") + r"""
int main() {
    // All eight post-shift pixel bits, including dormant planes, retain
    // their ordering. Bit31 crosses into bit32 only in 64-bit fetch mode.
    for (const bool wide : {false, true})
    for (const int planes : {0, 1, 6, 8})
    for (int phase = 0; phase < 4; ++phase)
    for (const bool pending : {false, true})
    for (unsigned pixel = 0; pixel < 256; ++pixel) {
        denise_res_size = 1;
        denise_odd_even = false;
        denise_bplfmode64 = wide;
        denise_planes = planes;
        bplshiftcnt[0] = phase;
        bplshiftcnt[1] = 3 - phase;
        bpldat_copy[0] = pending;
        bpldat_copy[1] = true;
        bplcon1_shift_full[0] = 0; // Pending copy is just beyond samples60..63.
        bplcon1_shift_full[1] = 1;
        loaded_pix = 0x5a; // Samples before the edge keep the existing latch.
        uae_u64 original[8];
        for (int plane = 0; plane < 8; ++plane) {
            original[plane] = (uae_u64{1} << 63)
                | (uae_u64((pixel >> plane) & 1) << 62)
                | (uae_u64(0x10203040u + plane) << 32)
                | 0x80000001u | (0x11111111u * plane);
            bplxdat3_64[plane] = original[plane];
            bplxdat2_64[plane] = ~original[plane];
        }
        advance_aga_bitplane_burst(60);
        for (int plane = 0; plane < 8; ++plane) {
            const auto mask = wide ? ~uae_u64{0} : ~(uae_u64{1} << 31);
            assert(bplxdat3_64[plane] == ((original[plane] & mask) << 1));
            assert(((bplxdat3_64[plane] >> 32) & 1) == unsigned(wide));
            assert(bplxdat2_64[plane] == ~original[plane]);
        }
        assert(loaded_pix == pixel);
        for (int slot = 0; slot < 4; ++slot)
            assert(loaded_pixs[slot] == (slot >= 3 - phase ? pixel : 0x5a));
        assert(bplshiftcnt[0] == phase && bplshiftcnt[1] == 3 - phase);
        assert(bpldat_copy[0] == pending && bpldat_copy[1]);
    }

    for (const int start : {4, 60, 124})
    for (const int step : {1, 2, 4})
    for (const bool split : {false, true})
    for (const bool wide : {false, true})
    for (const int planes : {0, 3, 8})
    for (int phase = 0; phase < 4; ++phase)
    for (int odd_phase = 0; odd_phase < (split ? 4 : 1); ++odd_phase)
    for (int pending = 0; pending < (split ? 4 : 2); ++pending)
    for (int reload = -1; reload < 5; ++reload) {
        const auto init = [&] {
            denise_res_size = step;
            denise_odd_even = split;
            denise_bplfmode64 = wide;
            denise_planes = planes;
            bplshiftcnt[0] = phase;
            bplshiftcnt[1] = split ? odd_phase : phase;
            bpldat_copy[0] = pending & 1;
            bpldat_copy[1] = split ? (pending & 2) != 0 : bpldat_copy[0];
            bplcon1_shift_full[0] = (start + reload) & bplcon1_shift_mask_full;
            bplcon1_shift_full[1] = (start + reload + 1) & bplcon1_shift_mask_full;
            for (int i = 0; i < 8; ++i) {
                bplxdat3_64[i] = 0xd0000000d0000000ULL >> (i % 3);
                bplxdat2_64[i] = 0xc0000000c0000000ULL >> (7 - i);
            }
            loaded_pix = getbpl_aga() ^ 0xff;
        };
        init();
        uae_u8 expected_pixels[4];
        for (int i = 0; i < 4; ++i) {
            advance_aga_bitplanes(start + i, step);
            expected_pixels[i] = loaded_pix;
        }
        uae_u64 expected_shifters[8];
        std::memcpy(expected_shifters, bplxdat3_64, sizeof expected_shifters);
        const int even = bplshiftcnt[0], odd = bplshiftcnt[1];
        const bool copy_even = bpldat_copy[0], copy_odd = bpldat_copy[1];
        init();
        advance_aga_bitplane_burst(start);
        assert(std::memcmp(expected_pixels, loaded_pixs, sizeof expected_pixels) == 0);
        assert(std::memcmp(expected_shifters, bplxdat3_64, sizeof expected_shifters) == 0);
        assert(loaded_pix == expected_pixels[3]);
        assert(bplshiftcnt[0] == even && bplshiftcnt[1] == odd);
        assert(bpldat_copy[0] == copy_even && bpldat_copy[1] == copy_odd);
    }
}
""")

    def test_sprite_autoscale_containment_matches_original_bounds(self):
        text = source("src/drawing.cpp")
        run_cpp(r"""
#include <algorithm>
#include <limits>
#define AMIBERRY
#define AUTOSCALE_SPRITES 1
constexpr int RES_MAX = 2;
int diwfirstword_total, diwlastword_total, plflastline_total;
void (*after_firstline_read)() = nullptr;
// Deterministically suspend a producer between its bound read and store.
struct SharedFirstLine {
    int value;
    operator int() const {
        const int snapshot = value;
        if (auto callback = after_firstline_read) {
            after_firstline_read = nullptr;
            callback();
        }
        return snapshot;
    }
    SharedFirstLine& operator=(int next) { value = next; return *this; }
} plffirstline_total;
int bplcon0_planes = 1, linear_vpos_start;
int autoscale_picture_firstpixel, autoscale_picture_lastpixel;
int autoscale_sprite_cached_firstpixel, autoscale_sprite_cached_lastpixel;
bool autoscale_sprite_left_edge, autoscale_sprite_right_edge;
struct { int linear_vpos; } line, *this_line = &line;
""" + "\n".join(function(text, signature) for signature in (
            "static void track_autoscale_picture_span(",
            "static void update_diwfirstword_total(",
            "static void update_diwlastword_total(",
            "void reset_autoscale_picture_horizontal_limits(",
            "static void autoscale_sprites(")) +
                function(source("src/custom.cpp"), "static void bpl_autoscale(") + r"""
struct Bounds {
    int first, last, top, bottom, picture_first, picture_last;
    bool left_edge, right_edge;
};
Bounds expected;
std::vector<int> values(const Bounds& b) {
    return {b.first, b.last, b.top, b.bottom, b.picture_first, b.picture_last,
        b.left_edge, b.right_edge};
}
Bounds actual() {
    return {diwfirstword_total, diwlastword_total, plffirstline_total, plflastline_total,
        autoscale_picture_firstpixel, autoscale_picture_lastpixel,
        autoscale_sprite_left_edge, autoscale_sprite_right_edge};
}
void check() {
    assert(values(actual()) == values(expected));
}
// Independent pre-cache body: it executes every update at every original slot.
void original(int position, int vpos) {
    if (expected.first > position && position > (48 << RES_MAX)) {
        expected.first = position;
        expected.left_edge = true;
    }
    if (expected.last < position && position < (448 << RES_MAX)) {
        expected.last = position;
        expected.right_edge = true;
    }
    if (vpos < expected.top) expected.top = vpos;
    if (vpos > expected.bottom) expected.bottom = vpos;
    const int first = position - (1 << RES_MAX);
    const int last = position + (1 << RES_MAX);
    if (first < expected.picture_first) expected.picture_first = first;
    if (last > expected.picture_last) expected.picture_last = last;
}
void step(int position, int vpos) {
    line.linear_vpos = vpos;
    original(position, vpos);
    autoscale_sprites(position);
    check();
}
void seed(const Bounds& b) {
    reset_autoscale_picture_horizontal_limits();
    diwfirstword_total = b.first;
    diwlastword_total = b.last;
    plffirstline_total = b.top;
    plflastline_total = b.bottom;
    autoscale_picture_firstpixel = b.picture_first;
    autoscale_picture_lastpixel = b.picture_last;
    autoscale_sprite_left_edge = b.left_edge;
    autoscale_sprite_right_edge = b.right_edge;
    expected = b;
}
void reset_frame() {
    reset_autoscale_picture_horizontal_limits();
    diwfirstword_total = plffirstline_total = 30000;
    diwlastword_total = plflastline_total = 0;
    autoscale_sprite_left_edge = autoscale_sprite_right_edge = false;
    expected = {30000, 0, 30000, 0, 30000, 0, false, false};
    check();
}
void fetch(int first, int last) {
    track_autoscale_picture_span(first, last);
    expected.picture_first = std::min(expected.picture_first, first);
    expected.picture_last = std::max(expected.picture_last, last);
    check();
}
void diw(int first, int last) {
    update_diwfirstword_total(first);
    update_diwlastword_total(last);
    if (first <= expected.first) expected.left_edge = false;
    if (last >= expected.last) expected.right_edge = false;
    expected.first = std::min(expected.first, first);
    expected.last = std::max(expected.last, last);
    check();
}
int main() {
    const Bounds seeds[] = {
        {30000, 0, 30000, 0, 30000, 0, false, false},
        {200, 1700, 20, 200, 600, 800, false, true},
        {600, 800, 20, 200, 100, 1900, true, false},
        {200, 1700, 20, 200, 196, 1704, true, true},
        {-100, 0, 30000, 0, -1000, 1000, false, false},
    };
    for (const auto& b : seeds) {
        seed(b);
        for (int position : {191, 192, 193, 320, 320, 700, 701, 700,
                1791, 1792, 1793, 0, -32, 500, 30000, 0}) {
            for (int vpos : {42, 42, 43, 19, 201, 0, -1})
                step(position, vpos);
        }
    }

    // Equality can clear sprite ownership flags without changing the bounds.
    seed({200, 1700, 20, 200, 196, 1704, true, true});
    step(700, 42);
    diw(200, 1700);
    step(700, 42);
    step(199, 42);
    step(1701, 42);
    diw(100, 1900);
    step(700, 42);

    // Fetch/plane changes widen picture coverage, independently of DIW.
    seed({200, 1700, 20, 200, 600, 800, false, false});
    step(700, 42);
    fetch(100, 1900);
    step(300, 42);
    step(1500, 42);
    step(300, 42);
    // Producer-owned vertical bounds must remain live, even on a horizontal hit.
    plffirstline_total = expected.top = 100;
    plflastline_total = expected.bottom = 10;
    step(300, 42);

    // Actual producer compare/store can overwrite an intervening sprite's top.
    // A cached vertical row would skip the scalar repair on the next sprite.
    seed({200, 1700, 30000, 200, 196, 1704, false, false});
    linear_vpos_start = 100;
    after_firstline_read = [] { step(300, 42); };
    bpl_autoscale();
    assert(int(plffirstline_total) == 100);
    expected.top = 100;
    check();
    step(300, 42);
    linear_vpos_start = 10;
    bpl_autoscale();
    expected.top = 10;
    check();
    linear_vpos_start = 240;
    bpl_autoscale();
    expected.bottom = 240;
    check();
    step(300, 42);

    // Standalone picture reset and a full frame reset may reuse the same position.
    reset_autoscale_picture_horizontal_limits();
    expected.picture_first = 30000;
    expected.picture_last = 0;
    step(300, 42);
    reset_frame();
    step(300, 42);
    step(300, 42);
    reset_frame();
    step(300, 42);

    // HB's zero-end initialization may narrow DIW to a negative endpoint.
    seed({-100, 0, 20, 200, -1000, 1000, false, false});
    step(-20, 42);
    diwlastword_total = expected.last = -30;
    step(-20, 42);
    step(300, 42);
    step(299, 42);

    // Position +/-4 stays representable; accumulated picture extremes need
    // inward offsets, not outward arithmetic on the INT_MIN/INT_MAX endpoints.
    reset_frame();
    step(std::numeric_limits<int>::min() + 4, 42);
    step(std::numeric_limits<int>::max() - 4, 42);
    step(300, 42);
    step(300, 42);

    // Repeated rows include backwards positions and wrapped beam trajectories.
    for (int frame = 0; frame < 3; ++frame) {
        reset_frame();
        diw(200, 1700);
        fetch(196, 1704);
        for (int vpos = 0; vpos < 16; ++vpos) {
            for (int beam = 0; beam < 512; ++beam)
                step(((beam + 400) & 511) * 4 - 64, vpos);
        }
    }
}
""")

    def test_native_vertical_centering_preserves_beam_line_mapping(self):
        custom = source("src/custom.cpp")
        line_types = function(source("src/include/drawing.h"), "enum nln_how {")
        run_cpp(line_types + ";\n" + r"""
constexpr int HVSYNC_SYNCPOS = 3, LINES_AFTER_VSYNC = 3, MAXVPOS = 312;
constexpr int VBLANK_STOP_PAL = 25, VBLANK_STOP_NTSC = 20;
constexpr int VRES_NONDOUBLE = 0, VRES_DOUBLE = 1;
struct {
    int cs_hvcsync, gfx_vresolution, gfx_pscanlines, gfx_iscanlines;
} currprefs;
int linear_vb_offset = 25, minfirstline_linear = 22;
int vpos, doublescan, interlace_seen, display_vsync_counter, linedbl;
bool ntscpixelspal, lof_display;
nln_how nextline_how;
int plffirstline_total, plflastline_total;
int vertical_display_offset, vertical_centering_rows;
uae_u32 displayresetcnt;
""" + custom[custom.index("struct vline_range {"):custom.index("VCENTER_HOLD_FRAMES = 50;")]
            + "VCENTER_HOLD_FRAMES = 50;\n" + "\n".join(function(custom, signature) for signature in (
            "static bool doflickerfix_possible(void)",
            "static bool doflickerfix_active(void)",
            "static bool line_is_doubled(void)",
            "static int display_vpos_origin()",
            "static void reset_vertical_centering_hold()",
            "static bool same_vlines(vline_range a, vline_range b)",
            "static vline_range cover_vlines(vline_range a, vline_range b)",
            "static vline_range hold_vertical_picture_range(vline_range picture)",
            "int set_vertical_display_centering(int mode, int height, bool reset, bool apply)",
            "static int calculate_linetype(int vp)",
        )) + function(source("src/drawing.cpp"), "int coord_native_to_amiga_y(int y)") + r"""
int main() {
    constexpr int none = 0, simple = 1, smart = 2;
    constexpr int first = 60, last = 138, visible_lines = 200;
    // 79 lines leave 121 spare: Smart places 60 above and 61 below.
    constexpr int smart_top = 60;
    const struct Scan {
        int vres, hw_doublescan, interlace;
        bool long_field;
        int scale, field_row;
        nln_how how;
    } scans[] = {
        {VRES_NONDOUBLE, 0, 0, true, 1, 0, nln_normal},
        {VRES_DOUBLE,    1, 0, true, 1, 0, nln_normal},
        {VRES_DOUBLE,    0, 0, true, 2, 0, nln_doubled},
        {VRES_DOUBLE,    0, 1, true, 2, 0, nln_upper},
        {VRES_DOUBLE,    0, 1, false, 2, 1, nln_lower},
    };
    for (const auto& scan : scans) {
        currprefs.gfx_vresolution = linedbl = scan.vres;
        doublescan = scan.hw_doublescan;
        interlace_seen = scan.interlace;
        lof_display = scan.long_field;
        const int height = visible_lines * scan.scale;
        const auto center = [height](int mode, int top, int bottom, bool reset = false) {
            plffirstline_total = top;
            plflastline_total = bottom;
            vertical_centering_rows = set_vertical_display_centering(mode, height, reset, true);
        };
        center(none, first, last);
        const int uncentered_row = calculate_linetype(first);
        assert(uncentered_row == 35 * scan.scale + scan.field_row);
        const int pointer_y = coord_native_to_amiga_y(uncentered_row);

        for (int mode : {simple, smart}) {
            center(mode, first, last);
            const int top = mode == simple ? 0 : smart_top;
            const int centered_row = calculate_linetype(first);
            assert(centered_row == top * scan.scale + scan.field_row);
            assert(nextline_how == scan.how);
            assert(calculate_linetype(last) == (top + last - first) * scan.scale + scan.field_row);
            assert(coord_native_to_amiga_y(centered_row) == pointer_y);
        }

        // Computed but not applied (the WHDLoad splash): the picture stays put.
        center(smart, first, last);
        assert(set_vertical_display_centering(smart, height, false, false) == 0);
        assert(calculate_linetype(first) == uncentered_row);

        center(none, first, last);
        assert(calculate_linetype(first) == uncentered_row);

        const int unusable_spans[][2] = {{30000, 0}, {last, first}, {-1, last},
                                         {first, first + visible_lines}};
        for (const auto& span : unusable_spans) {
            center(none, first, last);
            center(smart, span[0], span[1]);
            assert(calculate_linetype(first) == uncentered_row);
            assert(coord_native_to_amiga_y(uncentered_row) == pointer_y);
        }
        center(smart, first, last);
        center(smart, first, first + visible_lines);
        assert(calculate_linetype(first) == uncentered_row);

        // Pictures by their lines below `first`, and the row that line lands on when
        // each is centred. Shorter and lower do not contain each other and together
        // span the tall one.
        struct Picture { int top, bottom, row; };
        const auto picture = [&](int top, int bottom, int rows) {
            return Picture{first + top, first + bottom, rows * scan.scale + scan.field_row};
        };
        const Picture title = picture(0, 159, 20), tall = picture(0, 99, 50);
        const Picture shorter = picture(0, 49, 75), lower = picture(40, 99, 30);
        const Picture inner = picture(40, 69, 45), transition = picture(100, 159, -30);
        const Picture blank{30000, 0, uncentered_row};
        const auto row = [&](const Picture& shown) {
            center(smart, shown.top, shown.bottom);
            return calculate_linetype(first);
        };
        const auto keep = [&](const Picture& shown, int frames) {
            for (int frame = 0; frame < frames; frame++) {
                row(shown);
            }
        };
        const auto restart = [&](const Picture& shown) {
            center(none, first, last);
            keep(shown, 60);
        };

        // A steady display follows a change at once, in either direction.
        restart(tall);
        assert(row(shorter) == shorter.row);
        keep(shorter, 60);
        assert(row(tall) == tall.row);
        restart(shorter);
        keep(lower, 60);
        assert(row(shorter) == shorter.row);

        // So do a single blank frame and a screen transition.
        restart(tall);
        assert(row(blank) == blank.row);
        assert(row(tall) == tall.row);
        restart(title);
        for (int frame = 0; frame < 4; frame++) {
            assert(row(transition) == transition.row);
        }
        assert(row(tall) == tall.row);

        // Alternating heights: the taller one is held, until it has been steady.
        restart(tall);
        assert(row(shorter) == shorter.row);
        assert(row(tall) == tall.row);
        for (int frame = 0; frame < 100; frame++) {
            assert(row(shorter) == tall.row);
            assert(row(tall) == tall.row);
        }
        keep(tall, 60);
        assert(row(shorter) == shorter.row);

        // Ranges that do not nest are held as their union, and a picture that then
        // stays smaller is followed after about a second.
        restart(shorter);
        assert(row(lower) == lower.row);
        assert(row(shorter) == tall.row);
        for (int frame = 0; frame < 100; frame++) {
            assert(row(lower) == tall.row);
            assert(row(shorter) == tall.row);
        }
        for (int frame = 0; frame < 49; frame++) {
            assert(row(lower) == tall.row);
        }
        assert(row(lower) == lower.row);
        assert(row(inner) == inner.row);

        // Blank frames taking turns with a picture do not move it.
        restart(tall);
        row(blank);
        row(tall);
        for (int frame = 0; frame < 100; frame++) {
            assert(row(blank) == tall.row);
            assert(row(tall) == tall.row);
        }

        // Pictures taking turns inside a held larger one settle on their union.
        restart(title);
        row(shorter);
        row(title);
        for (int frame = 0; frame < 24; frame++) {
            assert(row(shorter) == title.row);
            assert(row(lower) == title.row);
        }
        assert(row(shorter) == title.row);
        assert(row(lower) == tall.row);
        for (int frame = 0; frame < 100; frame++) {
            assert(row(shorter) == tall.row);
            assert(row(lower) == tall.row);
        }

        // Pictures taking turns slowly stay covered, even when half a wait sees only one.
        restart(shorter);
        for (int frame = 0; frame < 40; frame++) {
            assert(row(lower) == lower.row);
        }
        for (int dwell = 0; dwell < 10; dwell++) {
            for (int frame = 0; frame < 40; frame++) {
                assert(row(dwell & 1 ? lower : shorter) == tall.row);
            }
        }

        // A picture that stays longer than the wait is followed, as are the changes after it.
        restart(shorter);
        row(lower);
        // The frame that starts the union, then 49 of the wait.
        for (int frame = 0; frame < 50; frame++) {
            assert(row(shorter) == tall.row);
        }
        for (int frame = 50; frame < 60; frame++) {
            assert(row(shorter) == shorter.row);
        }
        for (int frame = 0; frame < 60; frame++) {
            assert(row(lower) == lower.row);
        }
        for (int frame = 0; frame < 60; frame++) {
            assert(row(shorter) == shorter.row);
        }

        // A smaller picture that ends the alternation has been steady for the whole
        // wait, so going back to the larger one afterwards is not alternation.
        restart(tall);
        row(shorter);
        row(tall);
        keep(shorter, 60);
        assert(row(tall) == tall.row);
        assert(row(inner) == inner.row);

        // While alternating, a screen transition can make the shrink take two steps.
        restart(title);
        row(shorter);
        row(title);
        for (int frame = 0; frame < 4; frame++) {
            assert(row(lower) == title.row);
        }
        for (int frame = 0; frame < 45; frame++) {
            assert(row(shorter) == title.row);
        }
        assert(row(shorter) == tall.row);
        for (int frame = 0; frame < 49; frame++) {
            assert(row(shorter) == tall.row);
        }
        assert(row(shorter) == shorter.row);

        // A reset or another centering mode drops the held picture.
        restart(tall);
        row(shorter);
        row(tall);
        center(smart, tall.top, tall.bottom, true);
        assert(row(shorter) == shorter.row);
        for (int mode : {none, simple}) {
            restart(tall);
            row(shorter);
            row(tall);
            center(mode, tall.top, tall.bottom);
            row(tall);
            assert(row(shorter) == shorter.row);
        }
        // Nothing was held before the first picture, so losing it is not alternation.
        center(none, first, last);
        row(tall);
        assert(row(blank) == blank.row);
    }
}
""")

    def test_aga_lores_sprite_burst_matches_scalar_slots(self):
        text = source("src/drawing.cpp")
        nearest = re.search(r"^#define SPRITE_NEAREST_MIN\b.*$", text, re.M)[0]
        run_cpp(r"""
#include <algorithm>
#define AMIBERRY
#define AUTOSCALE_SPRITES 1
constexpr int MAX_SPRITES = 8, RES_SUPERHIRES = 2, RES_MAX = 2;
struct denise_spr {
    int num, pix, shift, armeds;
    uae_u64 dataas64, databs64;
} dspr[MAX_SPRITES];
denise_spr *dprspts[MAX_SPRITES + 1];
int denise_spr_nr_armed, denise_spr_nr_armeds, sprite_lts_selected;
int denise_spr_shiftsize = 4, denise_spr_nearestcnt, internal_pixel_cnt;
bool denise_ecsshres, denise_sprfmode64, denise_spr_may_have_zero_phase;
bool denise_blank_active, sprites_hidden;
uae_u32 magic_sprite_mask, debug_sprite_mask;
int diwfirstword_total, diwlastword_total, plffirstline_total, plflastline_total;
int autoscale_sprite_zero_firstword, autoscale_sprite_zero_lastword, reselect_at;
int autoscale_picture_firstpixel, autoscale_picture_lastpixel;
int autoscale_sprite_cached_firstpixel, autoscale_sprite_cached_lastpixel;
bool autoscale_sprite_left_edge, autoscale_sprite_right_edge;
struct { int linear_vpos = 42; } line, *this_line = &line;
void select_lts() { reselect_at = internal_pixel_cnt; }
void matchsprites2_aga(int) { assert(false); }
void spr_nearest() { assert(false); }
""" + nearest + "\n" +
                function(text, "static void spr_arms(") +
                function(text, "static void spr_disarms(") +
                function(text, "static void track_autoscale_picture_span(") +
                function(text, "void reset_autoscale_picture_horizontal_limits(") +
                function(text, "static void autoscale_sprites(") +
                function(text, "static void track_autoscale_sprite_zero(") +
                function(text, "static inline bool sprite_zero_has_crop_data(") +
                function(text, "static uae_u32 denise_render_sprites_aga(int add)") +
                function(text, "static void matchsprites_aga(") +
                aga_sprite_burst(text) + r"""
void reset(int nearest) {
    for (auto& s : dspr)
        s = {};
    std::fill_n(dprspts, MAX_SPRITES + 1, nullptr);
    denise_spr_nr_armed = denise_spr_nr_armeds = 0;
    sprite_lts_selected = 1;
    denise_ecsshres = denise_spr_may_have_zero_phase = false;
    denise_spr_nearestcnt = nearest;
    diwfirstword_total = plffirstline_total = autoscale_sprite_zero_firstword = 30000;
    diwlastword_total = plflastline_total = autoscale_sprite_zero_lastword = 0;
    autoscale_sprite_left_edge = autoscale_sprite_right_edge = false;
    reselect_at = -1;
    reset_autoscale_picture_horizontal_limits();
}

std::vector<uae_u64> run(bool burst, bool expire_all, int start, int nearest) {
    reset(nearest);
    const denise_spr initial[] = {
        {5, 1, 1, 0, 0, (uae_u64{1} << 63) | (uae_u64{1} << 31)},
        {0, 2, 2, 0, uae_u64{1} << 62, 0},
        {2, 0, 4, 0, uae_u64{1} << 63, uae_u64{1} << 31},
        {7, 3, 3, 0, 0, 0},
    };
    for (auto s : initial) {
        if (expire_all && s.shift == 4)
            continue; // Last expiry/reselection occurs before the fourth sample.
        if (expire_all)
            s.dataas64 = s.databs64 = 0;
        dspr[s.num] = s;
        spr_arms(&dspr[s.num], 1);
        dspr[s.num].shift = s.shift;
    }

    internal_pixel_cnt = start;
    uae_u32 raw[4];
    uae_u64 events;
    if (burst)
        assert(denise_sprite_burst_aga(raw, events));
    std::vector<uae_u64> observed;
    for (int i = 0; i < 4; ++i, ++internal_pixel_cnt) {
        if (burst) {
            denise_sprite_burst_events_aga(events, internal_pixel_cnt);
        } else {
            matchsprites_aga(80 + i);
            raw[i] = denise_render_sprites_aga(1);
        }
        observed.push_back(raw[i]);
        observed.push_back(denise_spr_nr_armeds);
        for (auto* sp : dprspts)
            observed.push_back(sp ? sp->num + 1 : 0);
        observed.push_back(reselect_at + 1);
        observed.push_back(diwfirstword_total);
        observed.push_back(diwlastword_total);
        observed.push_back(autoscale_sprite_zero_firstword);
        observed.push_back(autoscale_sprite_zero_lastword);
        observed.push_back(autoscale_picture_firstpixel);
        observed.push_back(autoscale_picture_lastpixel);
    }
    for (auto& s : dspr) {
        observed.insert(observed.end(), {uae_u64(s.shift), uae_u64(s.pix),
            uae_u64(s.armeds), s.dataas64, s.databs64});
    }
    observed.insert(observed.end(), {uae_u64(plffirstline_total), uae_u64(plflastline_total),
        autoscale_sprite_left_edge, autoscale_sprite_right_edge});
    assert(denise_spr_nearestcnt == nearest - 4);
    return observed;
}

int main() {
    for (bool wide : {false, true})
        for (int hide = 0; hide < 3; ++hide)
            for (auto magic : {1u, 3u})
                for (auto debug : {2u, 3u})
                    for (int start : {191, 320, 1790}) {
                        denise_sprfmode64 = wide;
                        denise_blank_active = hide == 1;
                        sprites_hidden = hide == 2;
                        magic_sprite_mask = magic;
                        debug_sprite_mask = debug;
                        for (bool expire_all : {false, true}) {
                            const int nearest = expire_all ? -3 : 4;
                            auto scalar = run(false, expire_all, start, nearest);
                            assert(run(true, expire_all, start, nearest) == scalar);
                        }
                    }

    // Reject a possible X match, any non-LORES sprite clock, or an ECS zero
    // phase before consuming either the shifters or the match countdown.
    auto rejected = [](int nearest, int size, bool ecs) {
        reset(nearest);
        denise_ecsshres = ecs;
        denise_spr_shiftsize = size;
        auto& s = dspr[4];
        s = {4, 2, 0, 0, 0, 1};
        spr_arms(&s, 1);
        const int phase = s.shift;
        uae_u32 raw[4];
        uae_u64 events;
        assert(!denise_sprite_burst_aga(raw, events));
        assert(s.shift == phase && s.pix == 2 && s.databs64 == 1);
        assert(denise_spr_nearestcnt == nearest);
    };
    for (int nearest = -2; nearest < 4; ++nearest)
        rejected(nearest, 4, false);
    rejected(4, 2, false);
    rejected(4, 1, false);
    rejected(4, 4, true);
}
""")

    def test_aga_collision_span_preserves_generated_half_continuations(self):
        drawing = source("src/drawing.cpp")
        generator = source("src/genlinetoscr.cpp")
        generator_body = generator[
            generator.index("static bool FMODE64_HACK"):
            generator.index("int main (")
        ]
        # Keep the reference's colour arithmetic independent of the folded
        # lookup, as well as retaining its pre-span CCK/half schedule.
        generator_body = generator_body.replace(
            "static void gen_bplpixmode_aga(int num)\n{",
            r"""static bool reference_dpf;
static void gen_bplpixmode_aga(int num)
{
    if (reference_dpf && modes == CMODE_DUALPF) {
        outf("uae_u8 val%d = reference_aga_dpf_index(pix%d, (bplcon2_denise & 0x40) != 0, (bplcon3_denise >> 10) & 7);", num, num);
        outf("val%d ^= bplcon4_denise_xor_val;", num);
        outf("dpix_val%d = denise_colors.acolors[val%d];", num, num);
        return;
    }""",
            1,
        )
        renderers = run_cpp(r"""
#include <cstdlib>
#include <cstdarg>
#include <cstdio>
""" + generator_body + r"""
int main() {
    outfile = stdout;
    aga = 1; outres = 1; res = 0; planes = maxplanes = 8;
    bplfmode = oddeven = genlock = filtered = 0;
    sprres = 0; ntsc = -1; modetype = 1;
    for (bool span : {false, true}) {
        reference_dpf = !span;
        for (modes = 0; modes < 2; ++modes) {
            outf("static void %s_%s(void) {", span ? "candidate" : "reference",
                modes ? "dual" : "normal");
            if (span) {
                gen_start();
            } else {
                outf("while (denise_cck < denise_endcycle) {");
                outf("do_denise_cck(denise_linecnt, denise_startpos, denise_cck);");
                outf("if (lts_changed) return;");
                outf("for (int h = 0; h < 2; ++h) {");
                outf("if (h) denise_hcounter_next = denise_hcounter_new;");
            }
            gen_init();
            gen_pix_aga();
            gen_end();
            gen_tail();
        }
    }
}
""")
        fixture = self._aga_stable_half_fixture()
        setup = fixture.split("struct Case {", 1)[0]
        table_init = fixture.split("int main() {", 1)[1].split("    auto compare =", 1)[0]
        setup = setup.replace("#define AMIBERRY", r"""
#define AMIBERRY
#define DENISE_RGA_SLOT_MASK 15
#define DENISE_HEVENT_POSITIONS 512
bool lts_changed, denise_accurate_mode, diw_disable, denise_sprite_blank_active;
int denise_cck, denise_endcycle, denise_linecnt = 7, denise_startpos = 3;
int denise_cycle_half, internal_pixel_start_cnt, denise_spr_add = 2;
int bplcon1_shift_full_masked[2], aga_unalign0, aga_unalign1;
bool denise_hevent_valid = true;
bool denise_hevent_cnt[DENISE_HEVENT_POSITIONS], denise_hevent_next[DENISE_HEVENT_POSITIONS];
bool borderblank, denise_hstrt_unalign, denise_hstop_unalign;
bool denise_phbstrt_unalign, denise_phbstop_unalign, denise_strlong_unalign;
int denise_hstrt_lores = -1, denise_hstop_lores = -1;
int denise_brdstrt_lores = -1, denise_brdstop_lores = -1;
int denise_phbstrt_lores = -1, denise_phbstop_lores = -1, denise_strlong_lores = -1;
void (*lts)(), (*replacement_lts)();
bool change_on_event;
int pipeline_hash, event_calls;
static void span_event(int kind, int cnt);
""", 1)
        setup = setup.replace(
            "void do_hstrt_aga(int) {} void do_hstop_aga(int) {}",
            "void do_hstrt_aga(int cnt) { span_event(0, cnt); }\n"
            "void do_hstop_aga(int cnt) { span_event(1, cnt); }",
        )
        old_select = function(setup, "void select_lts()")
        setup = setup.replace(old_select, r"""
void select_lts() {
    reselect_at = internal_pixel_cnt;
    if (lts != replacement_lts) {
        lts = replacement_lts;
        lts_changed = true;
    }
    bplmode = bplmode_new = CMODE_DUALPF;
    bpldualpf = true;
}
""")
        # Strip the alternate preprocessor declaration from these functions.
        cck = denise_cck(drawing)
        horizontal = function(drawing, "static inline __attribute__((always_inline)) bool checkhorizontal1_aga(")
        horizontal = "static bool checkhorizontal1_aga(int cnt, int cnt_next, int h)\n" + horizontal[horizontal.index("{"):]
        events = function(drawing, "static bool checkhorizontal1_aga_events(")
        events = "static bool checkhorizontal1_aga_events(int cnt, int cnt_next, int h)\n" + events[events.index("{"):]
        run_cpp(setup + r"""
struct denise_rga { uae_u32 line; int rga; uae_u32 flags = 0; uae_u64 v64 = 0; } rga_denise[16];
uae_u64 bplxdat_64[8];
int drop_cck, restore_cck, change_cck;
static void span_event(int kind, int cnt) {
    ++event_calls;
    // A subpixel beam event changes the eligibility of the next half.
    bplcon1_denise = kind ? 0x100 : 0;
    denise_colors.acolors[0x13] ^= 0x10203u + cnt;
    if (change_on_event)
        select_lts();
}
static void expand_drga(denise_rga *rd) {
    pipeline_hash = (pipeline_hash * 31 + rd->rga) & 0x7fffff;
    denise_colors.acolors[0x13] += rd->rga + 1;
    if (denise_cck == drop_cck)
        bplcon1_denise = 0;
    if (denise_cck == restore_cck)
        bplcon1_denise = 0x100;
    if (denise_cck == change_cck)
        select_lts();
}
static void expand_drga_early(denise_rga *rd) {
    pipeline_hash = (pipeline_hash * 17 + rd->rga) & 0x7fffff;
}
static void expand_drga_early2x(denise_rga *rd) {
    pipeline_hash = (pipeline_hash * 7 + rd->rga) & 0x7fffff;
}
static void expand_drga_blanken(denise_rga *) { assert(false); }
""" + cck + "\n" +
            function(drawing, "enum AgaCollisionSpanResult") + ";\n" +
            function(drawing, "static inline void render_aga_collision_half(") + "\n" +
            events + "\n" + horizontal + "\n" +
            function(drawing, "static NOINLINE int lts_aga_collision_hires_span(") + "\n" +
            renderers + r"""
struct SpanCase {
    int beam = 20, first = 0, end = 3, drop = -1, restore = -1, change = -1;
    int event_half = -1, phase = 1;
    bool expire = false, change_event = false, restore_event = false;
    bool accurate = true, split_slice = false, filter = false, strlong = false;
};

std::vector<uae_u64> run_span(const SpanCase& c, bool candidate) {
    std::fill_n(dspr, MAX_SPRITES, denise_spr{});
    std::fill_n(dprspt, MAX_SPRITES + 1, nullptr);
    std::fill_n(dprspts, MAX_SPRITES + 1, nullptr);
    std::fill_n(dprspt_xpos, MAX_SPRITES, 0);
    denise_spr_nr_armed = denise_spr_nr_armeds = 0;
    lts = candidate ? candidate_normal : reference_normal;
    replacement_lts = candidate ? candidate_dual : reference_dual;
    lts_changed = false;
    sprite_lts_selected = 1;
    denise_hcounter = denise_hcounter_cmp = c.beam;
    denise_hcounter_next = (c.beam + 1) & 511;
    denise_hcounter_new = (c.beam + 2) & 511;
    denise_cck = c.first;
    denise_endcycle = c.end;
    denise_accurate_mode = c.accurate;
    denise_cycle_half = -1;
    denise_xposmask = 0x7fe;
    denise_xposmask_mask_lores = 0;
    bplcon1_denise = c.expire ? 0 : 0x100;
    denise_spr_shiftsize = 4;
    denise_sprfmode64 = denise_spr_may_have_zero_phase = false;
    denise_spr_nearestcnt = 100;
    if (c.expire) {
        dspr[5] = {5, 0, 0, 0, 0, 0, false, false, 0, 0, 0, 0};
        spr_arms(&dspr[5], 1);
        dspr[5].shift = c.phase;
    }
    denise_blank_active = sprites_hidden = sprites_hidden2 = false;
    denise_hdiw = bpl1dat_trigger = true;
    denise_res = 0; denise_res_size = 1;
    denise_odd_even = denise_bplfmode64 = false;
    bplshiftcnt[0] = bplshiftcnt[1] = 0;
    bpldat_copy[0] = bpldat_copy[1] = false;
    bplmode = bplmode_new = CMODE_NORMAL;
    bpldualpf = false;
    denise_planes = 8;
    expand_bplcon2(0x24);
    expand_bplcon3(0x0800);
    sbasecol[0] = sbasecol2[0] = 0x20;
    sbasecol[1] = sbasecol2[1] = 0x30;
    magic_sprite_mask = debug_sprite_mask = ~0u;
    currprefs.collision_level = 3;
    currprefs.gfx_lores_mode = c.filter;
    clxcon = 0xf041;
    clxcon2 = 0;
    clxcon_bpl_enable_o = clxcon_bpl_match_o = -1;
    expand_colmask();
    loaded_pix = 0x13;
    std::fill_n(loaded_pixs, 4, loaded_pix);
    for (int i = 0; i < 8; ++i) {
        bplxdat3_64[i] = (0x13 & (1u << i)) ? 0xf0f0f0f080000000ULL : 0;
        bplxdat2_64[i] = 0;
    }
    for (int i = 0; i < 256; ++i)
        denise_colors.acolors[i] = denise_colors.color_regs_aga[i] = i * 0x010503u;
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i < 4; ++i) {
            dtbuf[row][i] = 0x102030u + row * 0x10203u + i * 0x20301u;
            dtgbuf[row][i] = 0x80 + row * 4 + i;
        }
    clxdat = 0;
    ham_lastcolor = 0x112233;
    last_bpl_pix = 0xff;
    internal_pixel_cnt = 320;
    internal_pixel_start_cnt = -1;
    denise_pixtotal = -2; // The first complete CCK must latch its start.
    reselect_at = -1;
    lol = c.strlong;
    pipeline_hash = event_calls = 0;
    drop_cck = c.drop; restore_cck = c.restore; change_cck = c.change;
    change_on_event = c.change_event;
    std::fill_n(denise_hevent_cnt, DENISE_HEVENT_POSITIONS, false);
    std::fill_n(denise_hevent_next, DENISE_HEVENT_POSITIONS, false);
    denise_hstrt = denise_hstop = denise_hstrt_lores = denise_hstop_lores = -1;
    if (c.event_half >= 0) {
        const int beam = (c.beam + c.event_half) & 511;
        denise_hstrt = (beam << 2) + 1;
        denise_hstrt_lores = beam;
        denise_hstrt_unalign = true;
        denise_hevent_cnt[beam] = true;
    }
    if (c.restore_event) {
        const int beam = (c.beam + 1) & 511;
        denise_hstop = beam << 2;
        denise_hstop_lores = beam;
        denise_hevent_cnt[beam] = true;
    }
    for (int i = 0; i < 16; ++i)
        rga_denise[i] = {7, i};
    diwfirstword_total = plffirstline_total = autoscale_sprite_zero_firstword = 30000;
    diwlastword_total = plflastline_total = autoscale_sprite_zero_lastword = 0;
    autoscale_sprite_left_edge = autoscale_sprite_right_edge = false;
    reset_autoscale_picture_horizontal_limits();

    uae_u32 output1[32], output2[32];
    uae_u8 keys[32];
    std::fill_n(output1, 32, 0xfeedu);
    std::fill_n(output2, 32, 0xcafeu);
    std::fill_n(keys, 32, 0x70);
    output_base = buf1 = output1;
    buf2 = output2;
    gbuf = keys;
    denise_pixtotal_max_buf_1x = output1 + 31;
    denise_pixtotal_max_buf_2x = output1 + 30;
    auto drive = [&] {
        int calls = 0;
        while (denise_cck < denise_endcycle) {
            assert(++calls < 16);
            lts();
            lts_changed = false;
        }
    };
    if (c.split_slice && c.first < c.end) {
        denise_endcycle = c.first + 1;
        drive();
        denise_endcycle = c.end;
    }
    drive();
    assert(denise_cck == c.end);
    assert(event_calls == (c.event_half >= 0 ? 1 : 0) + (c.restore_event ? 1 : 0));

    std::vector<uae_u64> observed = {
        clxdat, ham_lastcolor, last_bpl_pix, uae_u64(buf1 - output1),
        uae_u64(buf2 - output2), uae_u64(gbuf - keys),
        uae_u64(lts == replacement_lts), uae_u64(pipeline_hash)};
    for (int i = 0; i < 32; ++i)
        observed.insert(observed.end(), {output1[i], output2[i], keys[i]});
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i < 4; ++i)
            observed.insert(observed.end(), {dtbuf[row][i], dtgbuf[row][i]});
    for (auto v : loaded_pixs) observed.push_back(v);
    for (auto v : bplxdat3_64) observed.push_back(v);
    for (const auto& s : dspr)
        observed.insert(observed.end(), {uae_u64(s.shift), uae_u64(s.pix),
            uae_u64(s.armeds), s.dataas64, s.databs64});
    for (int v : {event_calls, denise_cck, denise_cycle_half,
        denise_hcounter, denise_hcounter_cmp, denise_hcounter_next, denise_hcounter_new,
        denise_pixtotal, internal_pixel_cnt, internal_pixel_start_cnt, denise_spr_nearestcnt,
        bplshiftcnt[0], bplshiftcnt[1], int(loaded_pix), denise_spr_nr_armeds, reselect_at,
        bplmode, bplcon1_denise, autoscale_picture_firstpixel, autoscale_picture_lastpixel})
        observed.push_back(static_cast<uae_u64>(v));
    return observed;
}

int main() {
""" + table_init + r"""
    auto compare = [](const SpanCase& c) {
        assert(run_span(c, true) == run_span(c, false));
    };
    for (int beam : {20, 510, 511})
    for (bool accurate : {false, true})
    for (bool filter : {false, true})
    for (bool strlong : {false, true}) {
        SpanCase c;
        c.beam = beam; c.accurate = accurate; c.filter = filter; c.strlong = strlong;
        compare(c);
        c.split_slice = true;
        compare(c);
        for (int drop : {0, 1, 2}) {
            c.drop = drop; c.restore = drop + 1;
            compare(c); // A pipeline write invalidates admission before half0.
        }
        c.drop = c.restore = -1;
        for (int change : {0, 1, 2}) {
            c.change = change;
            compare(c); // Same-CCK renderer restart follows the original boundary.
        }
        c.change = -1;
        for (int half : {0, 1})
        for (bool change : {false, true}) {
            c.event_half = half; c.change_event = change;
            compare(c);
        }
        c.event_half = 0; c.change_event = true; c.restore_event = true;
        compare(c); // half0 hands back to the old renderer; half1 enables collisions.
    }
    for (int phase = 1; phase <= 4; ++phase) {
        SpanCase c;
        c.expire = true; c.phase = phase;
        compare(c); // Last-shifter expiry/reselection consumes half0 before handoff.
    }
    for (int first : {0, 2})
    for (int count : {0, 1}) {
        SpanCase c;
        c.first = first; c.end = first + count;
        compare(c); // Empty/nonempty slices, with no CCK or half replay.
    }
}
""")

    def test_aga_dpf_generator_roundtrip(self):
        with tempfile.TemporaryDirectory(prefix="amiberry-linetoscr-") as directory:
            generated = generate_linetoscr(directory)
            self.assertEqual(
                {path.name for path in generated},
                {path.name for path in (ROOT / "src").glob("linetoscr*.cpp")},
            )
            for path in generated:
                self.assertTrue(
                    path.read_text(encoding="utf-8")
                    == (ROOT / "src" / path.name).read_text(encoding="utf-8"),
                    f"{path.name} differs from genlinetoscr output",
                )

    def test_aga_dpf_indices_preserve_decoder_and_generated_colours(self):
        drawing = source("src/drawing.cpp")
        generator = source("src/genlinetoscr.cpp")
        generator_body = generator[
            generator.index("static bool FMODE64_HACK"):
            generator.index("int main (")
        ]
        renderers = run_cpp(r"""
#include <cstdlib>
#include <cstdarg>
#include <cstdio>
""" + generator_body + r"""
int main() {
    outfile = stdout;
    aga = genlock = 1;
    modes = CMODE_DUALPF;
    outf("struct Pixel { uae_u32 colour; bool opaque; };");
    outf("static Pixel generated_cycle(uae_u8 pix0) {");
    outf("uae_u32 dpix_val0; uae_u8 gpix0;");
    gen_bplpixmode_aga(0);
    outf("return {dpix_val0, gpix0 != 0};");
    outf("}");
    aga = 0;
    outf("static Pixel generated_ecs(uae_u8 pix0) {");
    outf("uae_u32 dpix_val0; uae_u8 gpix0;");
    gen_bplpixmode_ecs(0);
    outf("return {dpix_val0, gpix0 != 0};");
    outf("}");
}
""")
        setup = self._aga_stable_half_fixture().split("struct Case {", 1)[0]
        setup = setup.replace(
            "uae_u32 acolors[256], color_regs_aga[256];",
            "uae_u32 acolors[256], color_regs_aga[256]; bool color_regs_genlock[256];",
        ).replace(
            "int m68k_speed; } currprefs;",
            "int m68k_speed; bool genlock_effects; uae_u64 ecs_genlock_features_colorkey_mask[4]; "
            "uae_u8 ecs_genlock_features_plane_mask; } currprefs;",
        )
        # Exercise the actual post-selection callbacks, so a pointer update
        # placed after them fails at the first observable register boundary.
        setup = setup.replace(
            "void setbplmode() {} void update_specials() {} void check_lts_request() {}",
            "static void observe_dpf();\n"
            "void setbplmode() {} void update_specials() { observe_dpf(); } "
            "void check_lts_request() { observe_dpf(); }",
        ).replace(
            "void update_ecs_features() {} void update_sprres() {} void update_genlock() {}",
            "void update_ecs_features() { observe_dpf(); } "
            "void update_sprres() { observe_dpf(); } void update_genlock() { observe_dpf(); }",
        ).replace(
            "void expand_fmode(int) { assert(false); }", "void expand_fmode(int) {}"
        )
        reset = function(drawing, "void denise_reset(bool hard)")
        reset_tail = reset[reset.index("\texpand_bplcon0(bplcon0_denise);"):]
        reset_bplcon3 = re.search(r"^\s*bplcon3_denise = .*;$", reset, re.M)[0]
        genlock = "\n".join(function(drawing, signature) for signature in (
            "static bool get_genlock_very_rare_and_complex_case(",
            "static bool get_genlock_transparency(",
        ))
        run_cpp(setup + r"""
bool ecs_genlock_features_active, ecs_genlock_features_colorkey;
uae_u8 ecs_genlock_features_mask;
struct linestate { const uae_u8 *linecolorstate; uae_u16 bplcon4; };
bool observe_enabled;
static void observe_dpf() {
    if (!observe_enabled || !aga_mode)
        return;
    for (int pix = 0; pix < 256; ++pix)
        assert(decode_pixel_aga(pix) == reference_decode_pixel_aga(pix));
}

int denise_hcounter_s, denise_hcounter_cmp_s, denise_hcounter_next_s;
uae_u16 s_bplcon0, s_bplcon1, s_bplcon2, s_bplcon3, s_bplcon4, s_fmode;
uae_u16 bplcon0_denise, bplcon4_denise;
void expand_bplcon0(uae_u16) {} void expand_bplcon1(uae_u16) {}
void expand_bplcon4_spr(uae_u16) {} void expand_bplcon4_bm(uae_u16) {}
void sethresolution() {}
""" + genlock + "\n" + renderers + "\n" +
            function(source("src/linetoscr_aga_fast.cpp"),
                     "static void lts_aga_dpf_ilores_dlores_b1(") + r"""
static uae_u32 generated_fast(uae_u8 pix, linestate& ls) {
    uae_u8 input[] = {pix, 0x7f}, *cp = input, *cp2 = nullptr;
    uae_u32 output[] = {0xfeed, 0, 0xcafe};
    int steps[] = {1};
    buf1 = output + 1;
    clxdat = 0x4000;
    lts_aga_dpf_ilores_dlores_b1(0, 1, 1, 0, 0, 1, 0, 8, 0,
        &cp, &cp2, 1, steps, 1, &ls);
    assert(cp == input + 1 && cp2 == nullptr && buf1 == output + 2);
    assert(output[0] == 0xfeed && output[2] == 0xcafe);
    assert(clxdat == uae_u16(0x4000 | bplcoltable[pix]));
    return output[1];
}
""" + function(drawing, "void denise_restore_registers(void)") +
            "\nstatic void reset_dpf_registers() {\n" + reset_bplcon3 + "\n" + reset_tail + r"""

int main() {
    bpldualpfpri = true;
    bplcon2_denise = 0x40;
    bplcon3_denise = 0x1c00;
    gen_pfield_tables();
    for (unsigned i = 0; i < 256; ++i) {
        denise_colors.acolors[i] = 0x90000000u | (i * 0x010503u);
        bplcoltable[i] = uae_u16(i * 257 + 1);
    }
    uae_u32 snapshot[256];
    for (unsigned i = 0; i < 256; ++i)
        snapshot[i] = 0x20000000u | (i * 0x030107u);
    linestate ls{reinterpret_cast<const uae_u8*>(snapshot), 0x9300};
    bplmode = bplmode_new = CMODE_DUALPF;
    observe_enabled = true;
    observe_dpf(); // Table initialization must select the existing latched state.

    for (unsigned priority = 0; priority < 2; ++priority) {
        expand_bplcon2(0x24 | (priority << 6));
        for (unsigned offset = 0; offset < 8; ++offset) {
            expand_bplcon3(offset << 10);
            for (unsigned pix = 0; pix < 256; ++pix) {
                const auto index = reference_aga_dpf_index(pix, priority, offset);
                const auto unoffset = reference_aga_dpf_index(pix, priority, 0);
                assert(dpf_lookup_aga[pix] == index);
                assert(dpf_lookup[pix] == unoffset);
                for (unsigned bxor = 0; bxor < 256; ++bxor) {
                    bplcon4_denise_xor_val = bxor;
                    assert(decode_pixel_aga(pix) == denise_colors.acolors[uae_u8(index ^ bxor)]);
                }
                bplcon4_denise_xor_val = 0x5a;
                const auto pixel = generated_cycle(pix);
                assert(pixel.colour == denise_colors.acolors[uae_u8(index ^ 0x5a)]);
                assert(pixel.opaque == (unoffset != 0));
                assert(generated_fast(pix, ls) == snapshot[uae_u8(index ^ 0x93)]);
                // Both paths must observe live palette changes without any
                // selector or table rebuild; the fast palette stays separate.
                denise_colors.acolors[index ^ 0x5a] ^= 0x010203u;
                snapshot[index ^ 0x93] ^= 0x080402u;
                assert(generated_cycle(pix).colour == decode_pixel_aga(pix));
                assert(generated_fast(pix, ls) == snapshot[uae_u8(index ^ 0x93)]);
            }
        }
    }

    // Only priority and PF2 offset select a different mapping. Other bits,
    // including palette bank and LOCT, must leave every decoded pixel exact.
    for (unsigned offset = 0; offset < 8; ++offset) {
        expand_bplcon3(offset << 10);
        for (uae_u16 value : {uae_u16(0), uae_u16(0x7f), uae_u16(0x24), uae_u16(0x64)}) {
            expand_bplcon2(value);
            observe_dpf();
            expand_bplcon3((offset << 10) | 0xe3ff);
            observe_dpf();
        }
    }

    // Real genlock colour-key data distinguishes the un-offset nibble from
    // both the folded colour index and the late-XOR palette index.
    ecs_genlock_features_active = ecs_genlock_features_colorkey = true;
    for (unsigned priority = 0; priority < 2; ++priority)
    for (unsigned offset = 0; offset < 8; ++offset) {
        expand_bplcon2(priority << 6);
        expand_bplcon3(offset << 10);
        for (unsigned key = 0; key < 16; ++key) {
            std::fill_n(denise_colors.color_regs_genlock, 256, false);
            denise_colors.color_regs_genlock[key] = true;
            for (unsigned pix = 0; pix < 256; ++pix) {
                const auto unoffset = reference_aga_dpf_index(pix, priority, 0);
                assert(generated_cycle(pix).opaque == (unoffset != key));
            }
        }
    }
    ecs_genlock_features_active = false;

    // ECS used offset sentinel8. Keep its invalid-plane semantics, then
    // decode between BPLCON2 and BPLCON3 during each AGA handover.
    for (unsigned priority = 0; priority < 2; ++priority) {
        aga_mode = false;
        expand_bplcon3(0x0c00);
        expand_bplcon2(priority << 6);
        for (unsigned pix = 0; pix < 256; ++pix) {
            unsigned p1 = 0, p2 = 0;
            for (unsigned plane = 0; plane < 6; plane += 2) {
                p1 |= ((pix >> plane) & 1) << (plane / 2);
                p2 |= ((pix >> (plane + 1)) & 1) << (plane / 2);
            }
            // The original ECS selector tests full four-bit playfields,
            // then applies the bit6/7 invalid-priority masks to the result.
            const unsigned full1 = p1 | ((pix & 0x40) ? 8 : 0);
            const unsigned full2 = p2 | ((pix & 0x80) ? 8 : 0);
            const unsigned masked1 = (pix & 0x40) ? 0 : full1;
            const unsigned masked2 = (pix & 0x80) ? 0 : (full2 ? full2 + 8 : 0);
            const unsigned index = priority ? (full2 ? masked2 : masked1) : (full1 ? masked1 : masked2);
            assert(generated_ecs(pix).colour == denise_colors.acolors[index]);
        }
        aga_mode = true;
        observe_dpf(); // Mapping stayed current while ECS used its own lookup.
        expand_bplcon2((priority ^ 1) << 6);
        observe_dpf(); // Old latched BPLCON3, not a future restored value.
        expand_bplcon3(0x1c00);
        observe_dpf();
        s_bplcon2 = priority << 6;
        s_bplcon3 = 0x0400;
        denise_restore_registers();
        observe_dpf();
        reset_dpf_registers();
        observe_dpf(); // Hard-reset default offset encoding3.
    }
}
""")

    def test_aga_stable_half_matches_scalar_raw_clocks_and_latches(self):
        run_cpp(self._aga_stable_half_fixture())

    def _aga_stable_half_fixture(self):
        drawing = source("src/drawing.cpp")
        common = source("src/linetoscr_common.cpp")
        custom = source("src/custom.cpp")
        signatures = (
            "static inline void select_dpf_lookup_aga(",
            "static void gen_pfield_tables(",
            "static void expand_bplcon2(",
            "static void expand_bplcon3(",
            "static void expand_colmask(",
            "static bool aga_subpixel_collisions(",
            "static inline int spr_nearest_distance(",
            "static void spr_nearest(",
            "static void spr_arm(",
            "static void spr_arms(",
            "static void matchsprites2_aga(",
            "static void matchsprites_aga(",
            "static void track_autoscale_picture_span(",
            "void reset_autoscale_picture_horizontal_limits(",
            "static void track_autoscale_sprite_zero(",
            "static inline bool sprite_zero_has_crop_data(",
            "static void autoscale_sprites(",
            "static void spr_disarms(",
            "static uae_u32 denise_render_sprites_aga(int add)",
            "static uae_u32 decode_ham_pixel_aga(uint8_t pw)",
            "static uae_u32 decode_pixel_aga(uint8_t pix)",
            "static void denise_collide_sprites(",
            "static uae_u8 denise_sprite_colour(",
            "static inline void denise_track_sprites_aga(",
            "static uae_u8 denise_render_sprites_aga(uae_u8",
            "static uae_u32 filter_pixel(",
            "STATIC_INLINE uae_u8 getbpl_aga(",
            "static inline void shift_aga_bitplanes(",
            "static inline void advance_aga_bitplanes(",
            "static inline void advance_aga_bitplane_burst(",
            "static void do_aga_unaligned1(",
            "static inline void emit_aga_subpixel(",
            "static inline void finish_aga_subpixel_half(",
            "static void lts_unaligned_aga(int cnt,",
        )
        shifters = "".join(
            function(common, f"STATIC_INLINE void shiftbpl8{parity}_{width}(") + "\n"
            for parity in ("", "e", "o") for width in (32, 64)
        )
        reloads = "".join(
            function(common, f"STATIC_INLINE void copybpl8{parity}_64(") + "\n"
            for parity in ("", "e", "o")
        )
        nearest = re.search(r"^#define SPRITE_NEAREST_MIN\b.*$", drawing, re.M)[0]
        sprcol_init = drawing.index("\n\t\tsprcoltable[i] = v;")
        sprcol_tables = drawing[
            drawing.rindex("\n\tfor (", 0, sprcol_init):
            drawing.index("\n\tclxcon_bpl_enable_o = -1;", sprcol_init)
        ]
        return (r"""
#include <algorithm>
#define AMIBERRY
#define AGA
#define AUTOSCALE_SPRITES 1
#define STATIC_INLINE static inline
#define NOINLINE
#if defined(__aarch64__)
#include <arm_neon.h>
#define HAVE_NEON
#endif
constexpr int MAX_SPRITES = 8, RES_LORES = 0, RES_HIRES = 1, RES_SUPERHIRES = 2, RES_MAX = 2, BLANK_COLOR = 0;
constexpr uae_u16 SPRITE_XPOS_ARMED = 0x8000;
enum { CMODE_NORMAL, CMODE_HAM, CMODE_DUALPF, CMODE_EXTRAHB, CMODE_EXTRAHB_ECS_KILLEHB };
struct denise_spr {
    int num, pix, shift, armed, armeds, xpos;
    bool attached, shiftercopydone;
    uae_u64 dataas64, databs64, dataa64, datab64;
} dspr[MAX_SPRITES];
denise_spr *dprspt[MAX_SPRITES + 1], *dprspts[MAX_SPRITES + 1];
uae_u16 dprspt_xpos[MAX_SPRITES];
int denise_spr_nr_armed, denise_spr_nr_armeds, sprite_lts_selected;
int denise_spr_shiftsize, denise_spr_nearestcnt, denise_xposmask, denise_xposmask_mask_lores;
bool denise_ecsshres, denise_sprfmode64, denise_spr_may_have_zero_phase;
bool aga_mode = true, denise_blank_active, sprites_hidden, sprites_hidden2;
struct { int collision_level = 3, gfx_lores_mode; bool cpu_memory_cycle_exact = true; int m68k_speed; } currprefs;
int diwfirstword_total, diwlastword_total, plffirstline_total, plflastline_total;
int autoscale_sprite_zero_firstword, autoscale_sprite_zero_lastword;
int autoscale_picture_firstpixel, autoscale_picture_lastpixel;
int autoscale_sprite_cached_firstpixel, autoscale_sprite_cached_lastpixel;
bool autoscale_sprite_left_edge, autoscale_sprite_right_edge;
struct { int linear_vpos = 42; } line, *this_line = &line;
uae_u64 bplxdat3_64[8], bplxdat2_64[8];
int denise_res_size = 1, denise_res, bplshiftcnt[2], bplcon1_denise;
int bplcon1_shift_mask_full = 63, bplcon1_shift_full[2];
bool denise_odd_even, denise_bplfmode64, bpldat_copy[2];
int hresolution = 1, hresolution_add = 2, hresolution_inv = 1;
int denise_planes = 6, bplmode, bplmode_new;
uae_u32 ham_lastcolor, bordercolor = 0x123456, fullblack, last_bpl_pix;
struct { uae_u32 acolors[256], color_regs_aga[256]; } denise_colors;
int *dpf_lookup;
int dblpf_ind1[256], dblpf_ind2[256], dblpf_ind1_aga[256], dblpf_ind2_aga[256];
uae_u8 dblpf_index_aga[2][8][256];
const uae_u8 *dpf_lookup_aga;
""" + re.search(r"^static const int dblpfofs\[\].*$", drawing, re.M)[0] + r"""
int sprite_offs[256], dblpf_ms[256], dblpf_ms1[256], dblpf_ms2[256];
int sbasecol[2], sbasecol2[2];
bool bpldualpf, bpldualpfpri, ecs_denise, bplehb_eke, denisea1000_noehb;
uae_u16 bplcon2_denise, bplcon3_denise;
int plf1pri, plf2pri;
uae_u8 bplehb_mask;
uae_u32 plf_sprite_mask, magic_sprite_mask, debug_sprite_mask;
void setbplmode() {} void update_specials() {} void check_lts_request() {}
void update_ecs_features() {} void update_sprres() {} void update_genlock() {}
uae_u16 clxdat, bplcoltable[256], sprcoltable[256], sprbplcoltable[256], clxcon, clxcon2;
uae_u8 sprcolmask;
int clxcon_bpl_enable, clxcon_bpl_match, clxcon_bpl_enable_o, clxcon_bpl_match_o;
uae_u16 clxcon_bpl_enable_aa, clxcon_bpl_enable_55, clxcon_bpl_match_aa, clxcon_bpl_match_55;
int ham_updates;
uae_u32 convert_rgb(uae_u32 v) { ++ham_updates; return v; }
#define CONVERT_RGB(v) convert_rgb(v)
int bpl1dat_unalign, spr_unalign_reg[2], delayed_fmode, fmode_denise;
int bplcon4_denise_xor_val = 0x02, bplcon4_denise_xor_val2 = 0x02, aga_delayed_color_idx = -1;
bool denise_hdiw, bpl1dat_trigger, exthblankon_aga;
int denise_hbstrt_lores = -1, denise_hbstop_lores = -1, denise_hstrt = -1, denise_hstop = -1;
int denise_phbstrt = -1, denise_phbstop = -1, denise_brdstop = -1, denise_brdstrt = -1, denise_strlong_hd = -1;
int denise_hcounter, denise_hcounter_cmp, denise_hcounter_next, denise_hcounter_new;
int lol, internal_pixel_cnt, denise_pixtotal, reselect_at;
bool clip_on_reselect;
uae_u8 loaded_pix, loaded_pixs[4], dtgbuf[2][4], *gbuf;
uae_u32 dtbuf[2][4], *buf1, *buf2, *denise_pixtotal_max_buf_1x, *denise_pixtotal_max_buf_2x, *output_base;
void select_lts() {
    reselect_at = internal_pixel_cnt;
    if (clip_on_reselect) {
        denise_pixtotal_max_buf_1x = output_base + 1;
        denise_pixtotal_max_buf_2x = output_base;
    }
}
void do_hbstrt(int) {} void do_hbstop(int) {} void do_hstrt_aga(int) {} void do_hstop_aga(int) {}
void do_phbstrt_aga(int) {} void do_phbstop_aga(int) {} void copy_strlong() {}
void do_aga_unaligned0() {}
uae_u16 spr_unalign_val[2];
uae_u64 spr_unalign_val64[2];
void bpl1dat_enable_bpls() { assert(false); }
void sprwrite_64(int, uae_u64) { assert(false); }
void sprwrite(int, uae_u16) { assert(false); }
void expand_fmode(int) { assert(false); }
int draw_line_next_line, linear_vpos_start;
// The fixture renders up to each guest read explicitly.
void draw_line(int, bool, uae_s8) {} bool doflickerfix_active() { return false; }
void draw_denise_line_queue_flush() {}
""" + nearest + "\n" + shifters + reloads +
                function(common, "STATIC_INLINE uae_u8 getbpl8_64(") +
                "\n".join(function(drawing, sig) for sig in signatures) +
                aga_dpf_reference() +
                function(drawing, "static void lts_unaligned_aga(int cnt,").replace(
                    "lts_unaligned_aga(", "reference_lts_unaligned_aga("
                ).replace("decode_pixel_aga(", "reference_decode_pixel_aga(") +
                aga_sprite_burst(drawing) +
                function(drawing, "static NOINLINE bool aga_sprite_half_replay_no_match(") + "\n" +
                function(drawing, "static inline bool denise_sprite_uniform_half_aga(") + "\n" +
                aga_stable_hires(drawing) +
                function(custom, "static uae_u16 CLXDAT(void)") + r"""

struct Case {
    int channel = 5, phase = 4, old = 1, next = 1, nearest = 4, clock = 4;
    int second = -1, halves = 1, clip = 2, bpl_res = 0, out_res = RES_HIRES;
    int beam = 20, next_beam = 21, new_beam = 21, position = -1, extra_armed = 0;
    int admission = -1;
    int banks = 0x23, pending_banks = -1, debug = 3, magic = 3, bplcon2 = 0x24, bplcon3 = 0x0800;
    int collision_level = 3, sprite_clx_enable = 0xf000, clx_enable = 1, clx_match = 1;
    uae_u8 bpl_pixel = 0x13;
    bool expired = false, wide = false, hidden = false, dual = false, attached = false;
    bool blank = false, fetch = true, distinct = false, ham = false, filter = false, strlong = false;
    bool clip_reselect = false, alias = false, copydone = false, disarm = false, subpixel_scroll = true;
    uae_u16 sticky_clx = 0, expect_clx = 0;
};

std::vector<uae_u64> run(const Case& c, bool stable, bool probe = false) {
    hresolution = c.out_res;
    hresolution_add = 1 << hresolution;
    hresolution_inv = RES_MAX - hresolution;
    std::fill_n(dspr, MAX_SPRITES, denise_spr{});
    std::fill_n(dprspt, MAX_SPRITES + 1, nullptr);
    std::fill_n(dprspts, MAX_SPRITES + 1, nullptr);
    std::fill_n(dprspt_xpos, MAX_SPRITES, 0);
    denise_spr_nr_armed = denise_spr_nr_armeds = 0;
    sprite_lts_selected = 1;
    denise_hcounter = denise_hcounter_cmp = c.beam;
    denise_hcounter_next = c.next_beam;
    denise_hcounter_new = c.new_beam;
    denise_xposmask = c.alias ? 0x3fe : 0x7fe;
    denise_xposmask_mask_lores = c.alias ? 0x100 : 0;
    bplcon1_denise = c.subpixel_scroll ? 0x100 : 0;
    internal_pixel_cnt = 320;
    denise_pixtotal = 0;
    reselect_at = -1;
    clip_on_reselect = c.clip_reselect;
    denise_spr_shiftsize = c.clock;
    denise_sprfmode64 = c.wide;
    denise_spr_may_have_zero_phase = c.phase == 0;
    auto activate = [&](int num, int old, int next, int phase) {
        auto& s = dspr[num];
        s.num = num;
        s.pix = old;
        s.dataas64 = c.expired ? 0 : (uae_u64(next & 1) << 63) | 0x80000000u;
        s.databs64 = c.expired ? 0 : uae_u64(next >> 1) << 63;
        spr_arms(&s, 1);
        s.shift = phase;
    };
    if (c.channel >= 0) {
        activate(c.channel, c.old, c.next, c.phase);
        dspr[c.channel & ~1].attached = c.attached;
    }
    if (c.second >= 0)
        activate(c.second, 2, 1, 2);
    for (int num = 0; num < c.extra_armed; ++num) {
        auto& s = dspr[num];
        s.num = num;
        s.xpos = (((c.beam + 16 + num) & 511) << 2) | (num & 3);
        s.shiftercopydone = true;
        spr_arm(&s, 1);
    }
    if (c.position >= 0) {
        auto& s = dspr[7];
        s.num = 7;
        s.xpos = c.position;
        s.dataa64 = 0xf000000000000000ULL;
        s.shiftercopydone = c.copydone;
        spr_arm(&s, 1);
        if (c.disarm)
            spr_arm(&s, 0);
    }
    denise_spr_nearestcnt = c.nearest;

    denise_blank_active = c.blank;
    sprites_hidden = sprites_hidden2 = c.hidden;
    bpl1dat_trigger = c.fetch;
    denise_hdiw = true;
    denise_res = c.bpl_res;
    denise_res_size = 1 << denise_res;
    denise_odd_even = false;
    denise_bplfmode64 = c.wide;
    bplshiftcnt[0] = bplshiftcnt[1] = 0;
    bpldualpf = c.dual;
    bplmode = bplmode_new = c.ham ? CMODE_HAM : c.dual ? CMODE_DUALPF : CMODE_NORMAL;
    expand_bplcon2(c.bplcon2);
    expand_bplcon3(c.bplcon3);
    const int shift = std::max(c.channel, 0) * 2;
    magic_sprite_mask = ~(3u << shift) | (uae_u32(c.magic) << shift);
    debug_sprite_mask = ~(3u << shift) | (uae_u32(c.debug) << shift);
    const int pending = c.pending_banks < 0 ? c.banks : c.pending_banks;
    sbasecol[0] = c.banks & 0xf0;
    sbasecol[1] = (c.banks & 0x0f) << 4;
    sbasecol2[0] = pending & 0xf0;
    sbasecol2[1] = (pending & 0x0f) << 4;
    currprefs.gfx_lores_mode = c.filter;
    currprefs.collision_level = c.collision_level;
    clxcon = c.sprite_clx_enable | ((c.clx_enable & 63) << 6) | (c.clx_match & 63);
    clxcon2 = (c.clx_enable & 0xc0) | (c.clx_match >> 6);
    clxcon_bpl_enable_o = clxcon_bpl_match_o = -1;
    expand_colmask();
    lol = c.strlong;
    if (probe) {
        int num, raw;
        assert(denise_sprite_uniform_half_aga(num, raw, c.beam << 2, internal_pixel_cnt,
            !c.blank && !c.hidden) == (c.admission != 0));
        return {};
    }

    const uae_u8 pix = c.bpl_pixel;
    std::fill_n(loaded_pixs, 4, pix);
    if (c.distinct) {
        loaded_pixs[1] = 0x24;
        loaded_pixs[3] = 0x37;
    }
    loaded_pix = pix;
    for (int i = 0; i < 8; ++i)
        bplxdat3_64[i] = pix & (1u << i) ? 0xe000000080000000ULL : 0;
    ham_lastcolor = 0x1122aa;
    ham_updates = 0;
    clxdat = c.sticky_clx;
    last_bpl_pix = 0xff;
    diwfirstword_total = plffirstline_total = autoscale_sprite_zero_firstword = 30000;
    diwlastword_total = plflastline_total = autoscale_sprite_zero_lastword = 0;
    autoscale_sprite_left_edge = autoscale_sprite_right_edge = false;
    reset_autoscale_picture_horizontal_limits();

    // Keep distinct saved STRLONG samples to catch reading the wrong row,
    // a wrong filter tap, or writing through the host clipping limit.
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i < 4; ++i) {
            dtbuf[row][i] = 0x102010u + (row * 4 + i) * 0x040209u;
            dtgbuf[row][i] = 0x80 + row * 4 + i;
        }
    std::vector<uae_u64> observed;
    for (int h = 0; h < c.halves; ++h) {
        uae_u32 output1[2] = {0xfeed, 0xfade}, output2[2] = {0xcafe, 0xbabe};
        uae_u8 keys[2] = {0x70, 0x71};
        output_base = buf1 = output1;
        buf2 = output2;
        gbuf = keys;
        denise_pixtotal_max_buf_1x = output1 + c.clip;
        denise_pixtotal_max_buf_2x = output1 + std::max(0, c.clip - 1);
        (stable ? lts_aga_collision_half : reference_lts_unaligned_aga)((c.beam + h) & 511, (c.next_beam + h) & 511, h);
        const auto guest = CLXDAT();
        assert(CLXDAT() == 0x8000);
        if (c.expect_clx)
            assert(guest == c.expect_clx);
        observed.insert(observed.end(), {guest, ham_lastcolor, last_bpl_pix,
            uae_u64(buf1 - output1), uae_u64(buf2 - output2), uae_u64(gbuf - keys)});
        for (int i = 0; i < 2; ++i)
            observed.insert(observed.end(), {output1[i], output2[i], keys[i]});
        for (int i = 0; i < 4; ++i)
            observed.insert(observed.end(), {dtbuf[0][i], dtbuf[1][i], dtgbuf[0][i], dtgbuf[1][i], loaded_pixs[i]});
        for (const auto& s : dspr)
            observed.insert(observed.end(), {uae_u64(s.shift), uae_u64(s.pix), uae_u64(s.armeds),
                uae_u64(s.armed), s.dataas64, s.databs64, s.shiftercopydone});
        for (const auto* s : dprspts)
            observed.push_back(s ? s->num + 1 : 0);
        for (auto v : bplxdat3_64)
            observed.push_back(v);
        for (int v : {denise_spr_nearestcnt, reselect_at, diwfirstword_total, diwlastword_total,
            plffirstline_total, plflastline_total, autoscale_sprite_zero_firstword, autoscale_sprite_zero_lastword,
            autoscale_picture_firstpixel, autoscale_picture_lastpixel, autoscale_sprite_left_edge ? 1 : 0,
            autoscale_sprite_right_edge ? 1 : 0, denise_spr_nr_armeds, denise_spr_may_have_zero_phase ? 1 : 0,
            int(loaded_pix), bplshiftcnt[0], bplshiftcnt[1], denise_pixtotal, internal_pixel_cnt,
            denise_hcounter, denise_hcounter_cmp, denise_hcounter_next})
            observed.push_back(static_cast<uae_u64>(v));
    }
    assert(ham_updates == (c.ham && c.fetch && !c.blank ? 4 * c.halves : 0));
    return observed;
}

int main() {
""" + sprcol_tables + r"""
    gen_pfield_tables();
    for (int i = 0; i < 256; ++i)
        denise_colors.acolors[i] = denise_colors.color_regs_aga[i] = i * 0x010503u;
    auto compare = [](Case c) {
        for (int out_res : {RES_HIRES, RES_LORES}) {
            // Without collisions the scalar renderer steps by output pixel.
            if (out_res == RES_LORES && !c.collision_level)
                continue;
            c.out_res = out_res;
            if (c.admission >= 0)
                run(c, true, true);
            assert(run(c, true) == run(c, false));
        }
    };
    for (int priority : {0, 0x40})
    for (int offset = 0; offset < 8; ++offset)
    for (uae_u8 pix : {uae_u8(0), uae_u8(0x02), uae_u8(0x03), uae_u8(0xaa), uae_u8(0xff)}) {
        Case c;
        c.dual = true; c.bplcon2 = 0x24 | priority; c.bplcon3 = offset << 10;
        c.channel = -1; c.bpl_pixel = pix;
        compare(c);
        c.channel = 5; c.distinct = true;
        compare(c);
    }
    for (bool wide : {false, true})
    for (int channel : {-1, 0, 5})
    for (int phase = 1; phase <= 4; ++phase)
    for (bool expired : {false, true})
    for (int old : {0, 1})
    for (int next : {0, 1}) {
        Case c;
        c.wide = wide; c.phase = phase; c.channel = channel; c.expired = expired;
        c.old = old; c.next = next;
        compare(c);
    }

    // No X hit: zero/one/eight armed positions and reset distances of
    // zero, one, two, three, or no future comparator match.
    for (int nearest = -4; nearest <= 6; ++nearest)
    for (int channel : {-1, 0, 5})
    for (int phase : {1, 2, 3, 4})
    for (int position : {-1, 64, 84, 88, 92, 96})
    for (int extra : {0, 7}) {
        Case c;
        c.nearest = nearest; c.channel = channel; c.phase = phase;
        c.position = position; c.extra_armed = extra; c.copydone = true;
        c.admission = 1;
        compare(c);
    }

    // Make each quarter slot the first live comparison. A true hit can
    // either load a shifter or clear a preceding delayed shifter copy.
    for (int slot = 0; slot < 4; ++slot)
    for (int extra : {0, 7})
    for (bool alias : {false, true})
    for (bool copydone : {false, true}) {
        Case c;
        c.channel = -1;
        c.nearest = slot; c.position = 80 + slot + (alias ? 1024 : 0);
        c.extra_armed = extra; c.copydone = copydone; c.alias = alias;
        c.admission = 0;
        compare(c);
        c.disarm = true;
        c.admission = 1;
        compare(c); // The cleared packed lane must not prevent admission.
    }

    Case c;
    c.beam = 511; c.next_beam = c.new_beam = 0; c.position = 0;
    c.halves = 2; c.nearest = 3; c.admission = 1;
    compare(c); // Countdown reset from the next beam position, then a hit after wrap.
    c = {};
    c.beam = 0; c.next_beam = c.new_beam = 1; c.position = 4;
    c.extra_armed = 2; c.nearest = 0; c.admission = 1;
    compare(c); // Zero-filled unused packed lanes are not armed at X zero.
    c = {};
    c.new_beam = -2; c.position = 4;
    c.nearest = 0; c.admission = 1;
    compare(c); // After a quick strobe only the negative new comparator sees this X ahead.
    c = {};
    c.beam += 256; c.next_beam += 256; c.new_beam += 256;
    c.position = 85; c.nearest = 1; c.alias = true; c.admission = 1;
    compare(c); // A future aliased comparator resets the countdown without a current hit.
    c.position = 81; c.admission = 0;
    compare(c); // Low X alias of an upper-half beam position.

    for (int phase : {1, 2, 3, 4}) {
        c = {};
        c.phase = phase; c.old = 0; c.expired = true;
        c.position = 84; c.copydone = true;
        c.nearest = 1; c.admission = 1;
        compare(c); // An armed X position keeps reset inputs fixed through expiry.
        c.position = -1; c.subpixel_scroll = false; c.admission = 0;
        compare(c); // Last shifter expiry can change a later reset and reselect at this slot.
    }

    c = {};
    c.phase = 1; c.next = 2; c.nearest = 1; c.position = 84; c.admission = 0;
    compare(c); // A changing raw sprite still takes the sample path.
    c = {};
    c.nearest = 1; c.position = 84; c.distinct = true;
    compare(c); // A changing raw playfield still takes the sample path.

    c = {};
    c.second = 2;
    compare(c);
    c.second = -1;
    c.distinct = true;
    compare(c);
    c.fetch = false; // Raw fetched bytes differ, but the colour input is border.
    compare(c);
    c.blank = true;
    compare(c);
    c = {};
    c.hidden = true;
    compare(c);
    c = {};
    c.phase = 0; // Guarded phase carried by the ECS sprite clock.
    compare(c);
    for (int fast_clock : {1, 2}) {
        c = {};
        c.clock = fast_clock;
        c.phase = 1;
        compare(c);
    }

    c = {};
    c.channel = 0;
    c.magic = 0;
    c.halves = 2;
    c.nearest = 8;
    c.expect_clx = 0x8023; // Still collides after each real CLXDAT read/clear.
    compare(c);
    c.channel = 5;
    c.magic = 3;
    c.bplcon2 = 0; // Single playfield now hides the sprite, but not its pair bits.
    c.expect_clx = 0x8089;
    compare(c);
    c.fetch = false; // No priority mask applies to a transparent playfield.
    c.expect_clx = 0x8080;
    compare(c);
 
    // Both visual mask bits are independent. Switch the opaque foreground
    // between PF1 and PF2 with opposing priorities on either side of the pair.
    for (int num = 0; num < MAX_SPRITES; ++num)
    for (int raw = 0; raw < 4; ++raw)
    for (int debug = 0; debug < 4; ++debug)
    for (int magic = 0; magic < 4; ++magic)
    for (bool attached : {false, true})
    for (int banks : {0x2d, 0xf0}) {
        Case visual;
        visual.channel = num;
        visual.old = visual.next = raw;
        visual.debug = debug;
        visual.magic = magic;
        visual.attached = attached;
        visual.banks = banks;
        visual.dual = true;
        const int pair = num >> 1;
        for (int swap : {0, 1})
        for (int front : {0, 0x40}) {
            visual.bplcon2 = front | (pair + swap) | ((pair + 1 - swap) << 3);
            compare(visual);
        }
    }
    for (int front : {0, 0x40})
    for (uae_u8 pix : {0x00, 0x11, 0x22, 0x33}) {
        Case visual;
        visual.dual = true;
        visual.bpl_pixel = pix;
        visual.bplcon2 = front | 2 | (3 << 3); // PF1 hides sprite 5; PF2 does not.
        compare(visual);
    }

    // Independently match or miss the two CLX groups, including the AGA-only
    // planes in CLXCON2. A disabled odd sprite must contribute nothing; even
    // sprites remain enabled by the hardware. Colours are deliberately masked.
    // Call the half renderers directly: super-hires bitplanes keep the scalar
    // renderer on four clocks even at level 0, when normal dispatch bypasses
    // the collision fast path.
    for (int num = 0; num < MAX_SPRITES; ++num)
    for (int raw = 0; raw < 4; ++raw)
    for (bool dual : {false, true})
    for (bool enabled : {false, true})
    for (int level = 0; level <= 3; ++level)
    for (int missed : {0, 0x40, 0x80, 0xc0}) {
        Case collision;
        collision.channel = num;
        collision.old = collision.next = raw;
        collision.dual = dual;
        collision.magic = 0;
        collision.bpl_res = RES_SUPERHIRES;
        collision.collision_level = level;
        collision.sprite_clx_enable = 0x1000 << (enabled ? num / 2 : (num / 2 + 1) % 4);
        collision.bpl_pixel = collision.clx_enable = 0xd3;
        collision.clx_match = collision.bpl_pixel ^ missed;
        collision.sticky_clx = 0x4000;
        compare(collision);
    }

    // The first half must use the current banks even when a write is pending;
    // the second half commits them at the scalar sprite-register boundary.
    c = {};
    c.halves = 2;
    c.nearest = 8;
    c.pending_banks = 0xe7;
    compare(c);

    c = {};
    c.ham = true;
    c.halves = 2;
    c.nearest = 8;
    c.filter = true;
    c.strlong = true;
    c.clip = 1;
    compare(c); // Four HAM writes even underneath a sprite.
    c.channel = -1;
    compare(c);
    c.distinct = true;
    compare(c);
    c.clip = 0;
    compare(c);

    c = {};
    c.expired = c.filter = c.clip_reselect = true;
    compare(c); // Expiry in the last slot reselects before the second filtered emission.
}
""")

    def test_ecs_shres_sprites_4_to_7_feed_collisions_but_not_colour(self):
        text = source("src/drawing.cpp")
        run_cpp(r"""
constexpr int MAX_SPRITES = 8, RES_SUPERHIRES = 2;
struct denise_spr {
    int num, pix, shift, armeds;
    uae_u16 dataas, databs;
    bool attached;
} dspr[MAX_SPRITES];
denise_spr *dprspts[MAX_SPRITES + 1];
int denise_spr_nr_armed, denise_spr_nr_armeds, sprite_lts_selected;
int denise_spr_shiftsize = 4;
bool denise_ecsshres = true, bpldualpfpri, denise_spr_may_have_zero_phase;
int dblpf_ms[256], dblpf_ms1[256], dblpf_ms2[256], sprite_offs[256];
uae_u32 plf_sprite_mask, debug_sprite_mask = 0xffff;
void select_lts() {}
""" + function(text, "static void spr_arms(") +
                function(text, "static void spr_disarms(") +
                function(text, "static uae_u32 denise_render_sprites_ecs_shres(") +
                function(text, "static uae_u8 denise_sprite_colour_ecsshres(") + r"""
int main() {
    for (int i = 0; i < 256; ++i)
        sprite_offs[i] = (i & 15) ? 0 : 2;
    for (int channel = 0; channel < MAX_SPRITES; ++channel) {
        dspr[channel] = {channel, 0, 0, 0, 0x8000, 0, false};
        spr_arms(&dspr[channel], 1);
        assert(denise_render_sprites_ecs_shres() == 0); // Load the first pixel.
        const uae_u32 expected = (1u << (channel * 2)) | (1u << (16 + channel));
        const int samples = channel < 4 ? 2 : 4;
        for (int i = 0; i < samples; ++i) {
            const uae_u32 raw = denise_render_sprites_ecs_shres();
            assert(raw == expected);
            bool attached = false;
            assert((denise_sprite_colour_ecsshres(0, raw, &attached) != 0) == (channel < 4));
        }
        assert(denise_spr_nr_armeds == 0);
        assert(denise_render_sprites_ecs_shres() == 0);
    }
}
""")

    def test_restored_long_field_keeps_nominal_line_count(self):
        run_cpp(r"""
constexpr int BEAMCON0_PAL = 0x20, BEAMCON0_LOLDIS = 0x800;
constexpr int MAXVPOS_NTSC = 262, MAXVPOS_PAL = 312;
constexpr int MAXHPOS_NTSC = 227, MAXHPOS_PAL = 227;
constexpr int VBLANK_ENDLINE_NTSC = 20, VBLANK_ENDLINE_PAL = 25;
struct { bool ntscmode; } currprefs;
int lol, new_beamcon0, lof_store, minfirstline, vsync_startline;
int linear_vpos, linear_hpos, linear_vpos_prev[3], linear_hpos_prev[3];
int current_linear_vpos, current_linear_vpos_nom, current_linear_vpos_temp;
int current_linear_hpos, current_linear_hpos_short, current_linear_hpos_temp;
int linear_vpos_vblank_lines, current_linear_vblank_lines;
int linear_vpos_vb_start, current_linear_vpos_vb_start;
int linear_vpos_vb_end, current_linear_vpos_vb_end;
int linear_vpos_vblank_vsync, current_linear_vpos_vb_vsync;
int current_linear_hblen, current_linear_hblen_temp, current_linear_temp_change;
int hsync_ccks, vsync_lines, vsync_linecnt;
bool linetoggle, vb_end_detect;
""" + function(source("src/custom.cpp"), "static void init_hz_reset(") + r"""
int main() {
    for (bool ntsc : {false, true}) {
        currprefs.ntscmode = ntsc;
        const int lines = ntsc ? 262 : 312;
        for (lof_store = 0; lof_store < 2; ++lof_store) {
            init_hz_reset();
            assert(current_linear_vpos_nom == lines);
            assert(current_linear_vpos == lines + lof_store);
        }
    }
}
""")

    def test_sr_lowering_checks_pending_irq_before_next_instruction(self):
        run_cpp(r"""
#define JIT
#define SET_XFLG(x) ((void)(x))
#define SET_NFLG(x) ((void)(x))
#define SET_ZFLG(x) ((void)(x))
#define SET_VFLG(x) ((void)(x))
#define SET_CFLG(x) ((void)(x))
#define m68k_areg(r, n) ((r).areg[n])
constexpr int SPCFLAG_INT = 1, SPCFLAG_DOINT = 2;
constexpr int SPCFLAG_END_COMPILE = 4, SPCFLAG_TRACE = 8;
struct {
    int m, s, t0, t1, intmask, ipl[2], ipl_pin, sr, spcflags;
    uae_u32 msp, isp, usp, areg[8];
    bool stopped;
} regs;
struct { int cachesize, cpu_model, mmu_model; } currprefs;
bool m68k_accurate_ipl;
void set_special(int f) { regs.spcflags |= f; }
void unset_special(int f) { regs.spcflags &= ~f; }
void unset_special_cpu(int f) { regs.spcflags &= ~f; }
void mmu_set_super(bool) {}
void activate_trace() {}
""" + function(source("src/newcpu.cpp"), "static void MakeFromSR_x(") + r"""
int main() {
    for (int cache : {0, 8192}) {
        currprefs = {cache, 68020, 0};
        for (int level = 1; level <= 6; ++level) {
            regs = {};
            regs.s = 1;
            regs.intmask = 7;
            regs.ipl_pin = level;
            regs.sr = 0x2000 | ((level - 1) << 8);
            MakeFromSR_x(0);
            assert(regs.intmask == level - 1);
            assert(regs.spcflags & SPCFLAG_INT);
            assert(!(regs.spcflags & SPCFLAG_DOINT));
            regs.spcflags = 0;
            regs.sr = 0x2700;
            MakeFromSR_x(0);
            assert(!(regs.spcflags & (SPCFLAG_INT | SPCFLAG_DOINT)));
        }
        regs = {};
        regs.s = 1;
        regs.intmask = 7;
        regs.ipl_pin = 3;
        regs.ipl[0] = 3;
        regs.sr = 0x2000;
        m68k_accurate_ipl = true;
        MakeFromSR_x(-1);
        assert(regs.ipl[0] == 0);
        assert(!(regs.spcflags & (SPCFLAG_INT | SPCFLAG_DOINT)));
        m68k_accurate_ipl = false;
    }
}
""")

    def test_custom_pipeline_drain_preserves_reentrant_slot_order(self):
        text = source("src/custom.cpp")
        count = re.search(r"^#define MAX_PIPELINE_REG\b.*$", text, re.M)[0]
        run_cpp(r"""
#define NOINLINE __attribute__((noinline))
using evfunc2 = void (*)(uae_u32);
""" + function(text, "struct pipeline_func") + ";\n" + count + r"""
pipeline_func pfunc[MAX_PIPELINE_REG];
int pfunc_active_count, overflows, callback_mode;
bool nested;
std::vector<uae_u32> observed;
void (*drain)(bool);
bool isrestore() { return false; }
void write_log(const char*, ...) { ++overflows; }
""" + function(text, "static void pipelined_custom_write(") +
            function(text, "static NOINLINE void handle_pipelined_custom_write_active(") +
            function(text, "static void handle_pipelined_custom_write(") + r"""
// Original live-slot scan, independent of the production cold-boundary split.
static void reference_drain(bool now) {
    if (!pfunc_active_count)
        return;
    for (int i = 0; i < MAX_PIPELINE_REG; ++i) {
        pipeline_func* p = &pfunc[i];
        if (p->func) {
            --p->cck;
            if (!p->cck || now) {
                auto f = p->func;
                p->func = nullptr;
                --pfunc_active_count;
                f(p->v);
            }
        }
    }
}

static void callback(uae_u32 value);
static void snapshot() {
    observed.push_back(pfunc_active_count);
    observed.push_back(overflows);
    for (const auto& p : pfunc) {
        observed.push_back(!p.func ? 0 : p.func == callback ? 1 : 2);
        observed.push_back(p.v);
        observed.push_back(p.cck);
    }
}
static void record(uae_u32 value) {
    observed.push_back(value);
    snapshot(); // Includes the slot clear and count decrement before dispatch.
}
static void callback(uae_u32 value) {
    record(value);
    if (callback_mode == 1 || callback_mode == 2) {
        // The freed/earlier slot waits until the next scan. A future empty
        // slot may instead run during this scan; do not snapshot the queue.
        pipelined_custom_write(record, 0x100 + value, 1);
        if (callback_mode == 2)
            pipelined_custom_write(record, 0x200 + value, 1);
    } else if (callback_mode == 3 && !nested) {
        nested = true;
        drain(false);
        nested = false;
    } else if (callback_mode == 4) {
        pipelined_custom_write(record, 0x300 + value, 0);
    }
}

static std::vector<uae_u32> run(bool candidate, int mask, int delays, int mode, bool now) {
    const uae_u16 countdowns[] = {0, 1, 2, 0xffff};
    observed.clear();
    overflows = pfunc_active_count = 0;
    callback_mode = mode;
    nested = false;
    drain = candidate ? handle_pipelined_custom_write : reference_drain;
    for (int i = 0; i < MAX_PIPELINE_REG; ++i) {
        pfunc[i].func = mask & (1 << i) ? callback : nullptr;
        pfunc[i].v = i + 1;
        pfunc[i].cck = countdowns[(delays >> (2 * i)) & 3];
        pfunc_active_count += pfunc[i].func != nullptr;
    }
    for (int tick = 0; tick < 3; ++tick) {
        drain(now && tick == 0);
        snapshot();
    }
    return observed;
}

int main() {
    for (int mask = 0; mask < (1 << MAX_PIPELINE_REG); ++mask)
    for (int delays = 0; delays < (1 << (2 * MAX_PIPELINE_REG)); ++delays)
    for (int mode = 0; mode <= 4; ++mode)
    for (bool now : {false, true}) {
        const auto expected = run(false, mask, delays, mode, now);
        assert(run(true, mask, delays, mode, now) == expected);
    }
}
""")

    def test_custom_aga_write_width_across_batch_boundary(self):
        text = source("src/custom.cpp")
        put = function(text, "static int REGPARAM2 custom_wput_1(")
        start = put.index("\tif (!(noget & 0x8000)")
        end = put.index("\n\treturn ret;", start)
        run_cpp("#include <algorithm>\n" + denise_write_batch() + r"""
struct { uae_u16 chipset_latch_rw = 0xabcd; } regs;
struct { bool cpu_memory_cycle_exact; } currprefs;
bool aga_mode = true;
int custom_fastmode, fetchmode_fmode_bpl, fetchmode_fmode_spr;
int rga_denise_cycle, rga_denise_cycle_start;
int rga_denise_cycle_count_start, rga_denise_cycle_count_end;
uae_u32 rga_denise_cycle_line = 42;
std::vector<denise_reg_write> writes, timed;
void denise_update_regs_queue(const denise_reg_write *batch, int count) {
    assert(count > 0 && count <= 32);
    writes.insert(writes.end(), batch, batch + count);
}
void write_drga(int reg, uaecptr, uae_u32 v) { timed.push_back({v, uae_u16(reg), false}); }
void write_drga_dat_bpl64(int reg, uaecptr, uae_u64 v) { timed.push_back({v, uae_u16(reg), true}); }
void write_drga_dat_spr_wide(int reg, uaecptr, uae_u64 v) { timed.push_back({v, uae_u16(reg), true}); }

constexpr int ev_sync = 0, CYCLE_UNIT = 512;
struct { int active = 1, oldcycles; } eventtab[1];
bool custom_disabled;
int currcycle_cck;
uae_u16 prev_strobe = 0x3c;
uae_u16 get_strobe_reg(int) { return 0x3c; }
int get_cycles() { return CYCLE_UNIT; }
void INTREQ_INT(int, int) {}
void custom_trigger_start() {}
void do_imm_dmal() {}
void start_sync_imm_handler() {}
void write_log(const char *) {}
""" + staged_denise_writes(text) + "\n".join(function(text, sig) for sig in (
            "static int get_reg_chip(", "static uae_u64 wordto64convert(",
            "static void custom_wput_dma64(", "static void sync_imm_evhandler(")) + r"""
void submit(uaecptr addr, uae_u32 value, int noget = 0) {
    int c = get_reg_chip(addr);
""" + put[start:end] + r"""
}
void expect(const denise_reg_write &write, uae_u16 reg, uae_u64 value, bool wide) {
    assert(write.reg == reg && write.value == value && write.wide == wide);
}
int main() {
    const uae_u64 converted[] = {0x1234000012340000ULL, 0x1234123412341234ULL,
        0xabcd123412341234ULL, 0xabcd123412341234ULL};
    for (int mode = 0; mode < 4; ++mode) for (bool wide_tail : {false, true}) {
        fetchmode_fmode_bpl = mode;
        fetchmode_fmode_spr = (mode + 1) % 4;
        writes.clear();
        submit(0x110, 0x1234);
        for (int i = 1; i < 31; ++i) submit(0x180, i);
        submit(0x144, 0x1234);
        assert(writes.empty());
        submit(wide_tail ? 0x144 : 0x140, 0x1234);
        assert(writes.empty());
        next_denise_rga();
        assert(writes.size() == 33);
        expect(writes[0], 0x110, converted[mode], true);
        for (int i = 1; i < 31; ++i) expect(writes[i], 0x180, i, false);
        expect(writes[31], 0x144, converted[(mode + 1) % 4], true);
        expect(writes[32], wide_tail ? 0x144 : 0x140,
            wide_tail ? converted[(mode + 1) % 4] : 0x1234, wide_tail);
        submit(0x180, 0xabc);
        next_denise_rga();
        assert(writes.size() == 34);
        expect(writes[33], 0x180, 0xabc, false);
    }

    writes.clear();
    currprefs.cpu_memory_cycle_exact = true;
    fetchmode_fmode_bpl = 0;
    submit(0x110, 0x1234);
    aga_mode = false;
    submit(0x144, 0x1234);
    assert(timed.size() == 2);
    expect(timed[0], 0x110, converted[0], true);
    expect(timed[1], 0x144, 0x1234, false);
    custom_fastmode = 1;
    submit(0x144, 0x5678, 0x8000); // Copper already uses timed RGA.
    submit(0x144, 0x1234);
    next_denise_rga();
    assert(writes.size() == 1);
    expect(writes[0], 0x144, 0x1234, false);

    // RTG has no native line packet. Every recurring tick must apply its writes
    // even if native drawing stays disabled for many lines.
    currprefs.cpu_memory_cycle_exact = false;
    custom_fastmode = 0;
    for (int line = 0; line < 5; ++line) {
        custom_disabled = line < 4;
        writes.clear();
        for (int i = 0; i < 40; ++i) submit(0x180, line * 40 + i);
        assert(writes.empty());
        sync_imm_evhandler();
        assert(writes.size() == 40);
        for (int i = 0; i < 40; ++i) expect(writes[i], 0x180, line * 40 + i, false);
    }
}
""")

    def test_denise_read_spin_preserves_semaphore_credits_and_timeout(self):
        text = source("src/drawing.cpp")
        budget = re.search(
            r"^static constexpr uae_u64 DENISE_READ_SPIN_NS\b.*$", text, re.M)[0]
        run_cpp(budget + r"""
constexpr uae_u64 MOCK_STEP_NS = DENISE_READ_SPIN_NS / 7 + 1;
struct uae_sem_t { unsigned credits; } read_sem;
uae_u64 host_ns, start_ns, arrival_ns;
unsigned posted, consumed, pauses, clock_reads, delayed_waits;
unsigned arrival_credits, fallback_credits;

int uae_sem_trywait(uae_sem_t *sem) {
    assert(sem == &read_sem);
    if (!sem->credits) return -1;
    --sem->credits;
    ++consumed;
    return 0;
}
uae_u64 SDL_GetTicksNS() {
    ++clock_reads;
    return host_ns;
}
void SDL_CPUPauseInstruction() {
    assert(host_ns - start_ns < DENISE_READ_SPIN_NS);
    ++pauses;
    host_ns += MOCK_STEP_NS;
    if (arrival_credits && host_ns - start_ns >= arrival_ns) {
        read_sem.credits += arrival_credits;
        posted += arrival_credits;
        arrival_credits = 0;
    }
}
int uae_sem_trywait_delay(uae_sem_t *sem, int milliseconds) {
    assert(sem == &read_sem && milliseconds == 500);
    assert(++delayed_waits == 1);
    const uae_u64 elapsed = host_ns - start_ns;
    assert(elapsed >= DENISE_READ_SPIN_NS && elapsed - DENISE_READ_SPIN_NS < MOCK_STEP_NS);
    // A credit may arrive after the last poll but before the blocking wait.
    sem->credits += fallback_credits;
    posted += fallback_credits;
    fallback_credits = 0;
    if (!sem->credits) return -1;
    --sem->credits;
    ++consumed;
    return 0;
}
void reset(uae_u64 start, unsigned credits) {
    host_ns = start_ns = start;
    read_sem.credits = posted = credits;
    consumed = pauses = clock_reads = delayed_waits = 0;
    arrival_ns = 0;
    arrival_credits = fallback_credits = 0;
}
""" + function(text, "static void wait_denise_read_sem(") + r"""
int main() {
    reset(123, 2);
    wait_denise_read_sem();
    assert(consumed == 1 && read_sem.credits == 1);
    assert(clock_reads == 0 && pauses == 0 && delayed_waits == 0);
    wait_denise_read_sem();
    assert(consumed == 2 && read_sem.credits == 0 && posted == consumed);
    assert(clock_reads == 0 && pauses == 0 && delayed_waits == 0);

    for (uae_u64 start : {uae_u64(0), UINT64_MAX - DENISE_READ_SPIN_NS / 4}) {
        // The second case crosses the unsigned clock boundary during the spin.
        reset(start, 0);
        arrival_ns = DENISE_READ_SPIN_NS / 2;
        arrival_credits = 2;
        wait_denise_read_sem();
        const uae_u64 elapsed = host_ns - start;
        assert(elapsed >= arrival_ns && elapsed - arrival_ns < MOCK_STEP_NS);
        assert(elapsed < DENISE_READ_SPIN_NS && delayed_waits == 0);
        assert(consumed == 1 && read_sem.credits == 1);
        assert(posted == consumed + read_sem.credits);
        const unsigned clocks_before = clock_reads, pauses_before = pauses;
        wait_denise_read_sem();
        assert(clock_reads == clocks_before && pauses == pauses_before && delayed_waits == 0);
        assert(consumed == 2 && read_sem.credits == 0 && posted == consumed);

        reset(start, 0);
        fallback_credits = 2;
        wait_denise_read_sem();
        assert(host_ns - start >= DENISE_READ_SPIN_NS && delayed_waits == 1);
        assert(host_ns - start - DENISE_READ_SPIN_NS < MOCK_STEP_NS);
        assert(consumed == 1 && read_sem.credits == 1);
        assert(posted == consumed + read_sem.credits);
        wait_denise_read_sem();
        assert(delayed_waits == 1 && consumed == 2 && read_sem.credits == 0);
        assert(posted == consumed);

        reset(start, 0);
        wait_denise_read_sem();
        assert(host_ns - start >= DENISE_READ_SPIN_NS && delayed_waits == 1);
        assert(host_ns - start - DENISE_READ_SPIN_NS < MOCK_STEP_NS);
        assert(posted == 0 && consumed == 0 && read_sem.credits == 0);
    }
}
""")

    def _denise_register_fixture(self, drawing):
        registers = source("src/include/custom.h")
        packet = function(registers, "struct denise_rga\n") + ";\n"
        flags = "\n".join(re.findall(r"^#define DENISE_RGA_FLAG_.*$", registers, re.M))
        return r"""
#include <algorithm>
#define DEBUGGER
#define DENISE_RGA_SLOT_MASK 15
#define RES_SUPERHIRES 2
#define OVERSCANMODE_ULTRA 2
constexpr uae_u32 DENISE_EVENT_COPIED = 0x10000, DENISE_EVENT_UNKNOWN = 0x20000;
struct dma_rec {
    uae_u32 denise_evt[2], denise_evt_changed[2];
    int dhpos[2];
} records[2], *debug_dma_ptr;
int *debug_dma_dhpos_odd;
""" + flags + "\n" + packet + r"""
denise_rga rga_denise[16];
bool aga_mode, ecs_denise, denise_hsync, denise_csync, denise_vsync;
bool no_denise_lol, denise_strlong_seen, agnus_lol, denise_lol_shift_enable;
bool denise_hdiw, bpl1dat_trigger, denise_vsync_bpl_detect, denise_vblank_active;
bool denise_csync_blanken, diwhigh_written;
int hresolution = 1, internal_pixel_cnt, denise_hcounter, denise_hcounter_new;
int denise_hsync_offset, denise_lol_shift_prev, buf_d;
uae_u32 pixels[64], *buf1, *buf2;
uae_u8 keys[64], *gbuf;
void *xlinebuffer_start, *xlinebuffer_end;
uae_u32 dtbuf[2][4], bplxdat[8];
uae_u64 guarded_bplxdat[10], *bplxdat_64 = guarded_bplxdat + 1;
int aga_delayed_color_idx, aga_delayed_color_val, aga_delayed_color_con2, aga_delayed_color_con3;
int bplcon2_denise, bplcon3_denise, aga_unalign0, aga_unalign1, bpl1dat_unalign;
int spr_unalign_reg[2];
uae_u16 spr_unalign_val[2];
uae_u64 spr_unalign_val64[2];
struct denise_spr { uae_u64 datab64_delayed, dataa64_delayed; int num, armeds; } dspr[8];
struct { int gfx_overscanmode; bool display_calibration; } currprefs;
int delayed_fmode, bpldat_fmode, denise_bplfmode, denise_diwstrt, denise_diwstop;
int denise_diwhigh2, denise_diwhigh, reswitch_unalign, hbstrt_denise_reg, hbstop_denise_reg;
std::vector<uae_u64> effects;
uae_u16 colors[32];
void effect(int kind, uae_u64 value = 0) { effects.insert(effects.end(), {uae_u64(kind), value}); }
void update_color(int i, int v, int c2, int c3) {
    colors[i] = v;
    effect(1, i); effect(2, uae_u32(v)); effect(3, c2); effect(4, c3);
}
void sprwrite(int r, uae_u32 v) { effect(5, r); effect(6, v); }
void sprwrite_64_cck_aligned(int r, uae_u64 v) { effect(7, r); effect(8, v); }
void expand_bplcon0_early(uae_u32 v) { effect(9, v); }
void expand_bplcon4_bm(uae_u32 v) { effect(10, v); }
void bpl1dat_enable_sprites() { effect(11); }
void bpl1dat_enable_bpls() { effect(12); bpl1dat_trigger = true; }
void spr_nearest() { effect(13); }
void handle_strobes(denise_rga *r) { effect(14, r->rga); }
void set_strlong() { effect(15); }
void bpldat_docopy() { effect(16); }
void update_fmode() { effect(17); }
void select_lts() { effect(18); }
void sprwrite_data_arm(int r, uae_u32 v) { effect(19, r); effect(20, v); }
void expand_bplcon0(uae_u32 v) { effect(21, v); }
void expand_bplcon1(uae_u32 v) { effect(22, v); }
void expand_bplcon2(uae_u32 v) { effect(23, v); }
void expand_bplcon3(uae_u32 v) { effect(24, v); }
void calchdiw() { effect(25); }
void expand_clxcon(uae_u32 v) { effect(26, v); }
void expand_clxcon2(uae_u32 v) { effect(27, v); }
void update_hblank() { effect(28); }
void expand_bplcon4_spr(uae_u32 v) { effect(29, v); }
""" + "\n".join(function(drawing, sig) for sig in (
            "static void expand_drga_early2x(", "static void expand_drga_early(",
            "static void expand_drga_blanken(", "static void expand_drga(")) + "\n"

    def test_denise_cck_data_registers_preserve_phases_and_debugger(self):
        drawing = source("src/drawing.cpp")
        run_cpp(self._denise_register_fixture(drawing) + denise_cck(drawing) + r"""
// Frozen CCK order: no data-register predicate or optimized helper is shared.
void reference_cck(int linecnt, int startpos, int i) {
    const int idx1 = (i + startpos - 1) & DENISE_RGA_SLOT_MASK;
    const int idx0 = (i + startpos) & DENISE_RGA_SLOT_MASK;
    const int idxp = (i + startpos + 1) & DENISE_RGA_SLOT_MASK;
    denise_hcounter_new = (denise_hcounter + 2) & 511;
    auto *rd = &rga_denise[idx1];
    if (rd->line == linecnt) expand_drga(rd);
    rd = &rga_denise[idx0];
    if (rd->line == linecnt) expand_drga_early(rd);
    if (rd->dr) {
        uae_u32 f0;
        if (debug_dma_ptr->denise_evt[1] & DENISE_EVENT_COPIED) {
            f0 = debug_dma_ptr->denise_evt[1];
        } else {
            f0 = debug_dma_ptr->denise_evt[0];
            debug_dma_ptr->denise_evt[1] = f0;
            debug_dma_ptr->denise_evt_changed[1] = 0;
        }
        f0 &= ~(DENISE_EVENT_COPIED | DENISE_EVENT_UNKNOWN);
        debug_dma_ptr = rd->dr;
        debug_dma_ptr->dhpos[0] = denise_hcounter;
        debug_dma_ptr->denise_evt[0] = f0;
        debug_dma_ptr->denise_evt_changed[0] = 0;
        debug_dma_ptr->denise_evt[1] = 0;
        debug_dma_ptr->denise_evt_changed[1] = 0;
        debug_dma_dhpos_odd = &debug_dma_ptr->dhpos[1];
    }
    rd = &rga_denise[idxp];
    if (rd->line == linecnt) expand_drga_early2x(rd);
    if (!aga_mode && ecs_denise) {
        rd = &rga_denise[(i + startpos - 3) & DENISE_RGA_SLOT_MASK];
        if (rd->line == linecnt) expand_drga_blanken(rd);
    }
}
std::vector<uae_u64> run(int mode, int reg, int phase, bool aga, bool ecs,
    uae_u32 flags, int line, int start, bool no_lol, bool debug_record) {
    effects.clear();
    aga_mode = aga; ecs_denise = ecs;
    denise_hcounter = start ? 511 : 20; internal_pixel_cnt = 320;
    denise_hcounter_new = -1; denise_hsync_offset = -1;
    denise_hsync = denise_csync = denise_vsync = false;
    no_denise_lol = no_lol; denise_strlong_seen = (flags & 1) != 0;
    denise_lol_shift_enable = false; denise_lol_shift_prev = 2; agnus_lol = true;
    denise_hdiw = (flags & 1) != 0; bpl1dat_trigger = false;
    denise_vsync_bpl_detect = true; denise_vblank_active = false;
    denise_csync_blanken = false; diwhigh_written = false;
    buf1 = pixels + 8; buf2 = pixels + 40; gbuf = keys + 8; buf_d = 8;
    xlinebuffer_start = pixels; xlinebuffer_end = pixels + 32;
    for (auto& row : dtbuf) std::fill_n(row, 4, 0x123456u);
    for (auto& s : dspr) s = {};
    std::fill_n(spr_unalign_reg, 2, 0);
    std::fill_n(spr_unalign_val, 2, 0);
    std::fill_n(spr_unalign_val64, 2, 0);
    aga_delayed_color_idx = 3; aga_delayed_color_val = 0x4321;
    aga_delayed_color_con2 = 2; aga_delayed_color_con3 = 3;
    bplcon2_denise = 5; bplcon3_denise = 6;
    aga_unalign0 = aga_unalign1 = bpl1dat_unalign = 0;
    currprefs.gfx_overscanmode = 0;
    delayed_fmode = bpldat_fmode = 0; denise_bplfmode = 3;
    denise_diwstrt = denise_diwstop = denise_diwhigh = denise_diwhigh2 = 0;
    reswitch_unalign = hbstrt_denise_reg = hbstop_denise_reg = 0;
    guarded_bplxdat[0] = 0x76543210fedcba98ULL;
    guarded_bplxdat[9] = 0x89abcdef01234567ULL;
    for (int p = 0; p < 8; ++p) {
        bplxdat[p] = 0x12340000u + p;
        bplxdat_64[p] = 0xfedcba9800000000ULL + p;
    }
    for (auto& r : rga_denise) { r = {}; r.rga = 0xffff; r.line = 6; }
    for (auto& r : records) {
        r.denise_evt[0] = 0x123;
        r.denise_evt[1] = flags & 1 ? DENISE_EVENT_COPIED | DENISE_EVENT_UNKNOWN | 0x10 : 0;
        r.denise_evt_changed[0] = r.denise_evt_changed[1] = 0x55;
        r.dhpos[0] = r.dhpos[1] = -1;
    }
    debug_dma_ptr = &records[0]; debug_dma_dhpos_odd = &records[0].dhpos[1];
    const int offsets[] = {0, -1, 1, -3};
    auto& packet = rga_denise[(start + offsets[phase]) & 15];
    packet.rga = reg; packet.line = line; packet.flags = flags;
    packet.v64 = 0x1122334455667788ULL;
    rga_denise[start & 15].dr = debug_record ? &records[1] : nullptr;
    if (mode == 2) do_denise_cck<true>(7, start, 0);
    else if (mode == 1) do_denise_cck(7, start, 0);
    else reference_cck(7, start, 0);

    assert(guarded_bplxdat[0] == 0x76543210fedcba98ULL);
    assert(guarded_bplxdat[9] == 0x89abcdef01234567ULL);
    // Independent address/width oracle includes BPL1's separate triggering path.
    for (int p = 0; p < 8; ++p) {
        const bool wrote = phase == 1 && line == 7 && reg == 0x110 + p * 2;
        assert(bplxdat_64[p] == (wrote && aga ? packet.v64 : 0xfedcba9800000000ULL + p));
        assert(bplxdat[p] == (wrote && !aga ? packet.v : 0x12340000u + p));
        effects.insert(effects.end(), {bplxdat_64[p], bplxdat[p],
            dspr[p].dataa64_delayed, dspr[p].datab64_delayed});
    }
    for (int p = 0; p < 2; ++p) {
        effects.insert(effects.end(), {uae_u64(spr_unalign_reg[p]),
            spr_unalign_val[p], spr_unalign_val64[p]});
        const auto& r = records[p];
        effects.insert(effects.end(), {r.denise_evt[0], r.denise_evt[1],
            r.denise_evt_changed[0], r.denise_evt_changed[1], uae_u64(r.dhpos[0]), uae_u64(r.dhpos[1])});
        for (auto v : dtbuf[p]) effects.push_back(v);
    }
    effects.insert(effects.end(), {uae_u64(buf1 - pixels), uae_u64(buf2 - pixels),
        uae_u64(gbuf - keys), uae_u64(debug_dma_ptr - records),
        uae_u64(debug_dma_dhpos_odd == &records[1].dhpos[1])});
    for (int v : {int(denise_hsync), int(denise_csync), int(denise_vsync),
        denise_hsync_offset, denise_hcounter_new, int(agnus_lol), int(denise_lol_shift_enable),
        denise_lol_shift_prev, buf_d, int(bpl1dat_trigger), int(denise_vsync_bpl_detect),
        int(denise_csync_blanken), int(diwhigh_written), aga_delayed_color_idx, aga_delayed_color_val,
        aga_delayed_color_con2, aga_delayed_color_con3, aga_unalign0, aga_unalign1, bpl1dat_unalign,
        delayed_fmode, bpldat_fmode, denise_diwstrt, denise_diwstop, denise_diwhigh,
        denise_diwhigh2, reswitch_unalign, hbstrt_denise_reg, hbstop_denise_reg})
        effects.push_back(uae_u64(v));
    return effects;
}
int main() {
    std::vector<int> regs = {0, 0xffff, 0x02c, 0x038, 0x03a, 0x03c, 0x03e,
        0x08e, 0x090, 0x098, 0x100, 0x102, 0x104, 0x106, 0x10c,
        0x140, 0x144, 0x146, 0x180, 0x1be, 0x1c4, 0x1c6, 0x1e4, 0x1fc};
    for (int reg = 0x10e; reg <= 0x120; ++reg) regs.push_back(reg);
    for (int reg : regs)
    for (int phase = 0; phase < 4; ++phase)
    for (bool aga : {false, true})
    for (bool ecs : {false, true})
    for (uae_u32 flags : {0u, 15u, 0x40u, 0xc0u, 0x30u})
    for (int line : {6, 7, 8})
    for (int start : {0, 15})
    for (bool no_lol : {false, true})
    for (bool debug_record : {false, true}) {
        const auto expected = run(0, reg, phase, aga, ecs, flags, line, start, no_lol, debug_record);
        assert(run(1, reg, phase, aga, ecs, flags, line, start, no_lol, debug_record) == expected);
        assert(run(2, reg, phase, aga, ecs, flags, line, start, no_lol, debug_record) == expected);
    }
}
""")

    def test_denise_fast_queue_order_width_and_publication(self):
        drawing = source("src/drawing.cpp")
        custom = source("src/custom.cpp")
        run_cpp(self._denise_register_fixture(drawing) + denise_write_batch() + r"""
using nln_how = int;
struct linestate;
""" + function(drawing, "struct denise_rga_queue\n") + ";\n" + r"""
constexpr int DENISE_RGA_SLOT_CHUNKS_MASK = 7, MAX_RGA_OVERLAPPING_CYCLES = 5, MAX_SPRITES = 8;
int vpos, linear_vpos_start, linear_vpos_vb_start, linear_vpos_vb_end;
int rga_queue_read, rga_queue_write, denise_thread_state;
denise_rga_queue rga_queue[8], temp_line, *this_line;
bool threaded, thread_debug_lock = true;
int read_sem, write_sem;
int rga_denise_cycle, rga_denise_cycle_start;
int rga_denise_cycle_count_start, rga_denise_cycle_count_end;
uae_u32 rga_denise_cycle_line;
int rga_slot_first_offset, rga_slot_in_offset, rga_slot_out_offset;
struct { int state; } cop_state;

int bplmode, bplmode_new, fmode_denise, bplcon4_denise_xor_val, bplcon4_denise_xor_val2;
uae_u64 sprite_data;
void sprwrite_64(int, uae_u64 v) { sprite_data = v; }
void matchsprites2_aga(int) {}
void expand_fmode(int mode) { fmode_denise = mode; }
void update_bplcon1() {}
void check_lts_request() {}

int chunky_out[1], dpf_chunky_out[1], denise_cycle_half;
int denise_res, denise_planes, bplcon0_denise, bplcon1_denise, bplcon4_denise;
int clxcon_bpl_enable, clxcon_bpl_match, clxcon_bpl_enable_o, clxcon_bpl_match_o;
int denise_xposmask, sbasecol[2], sbasecol2[2], dprspt_xpos[8];
int denise_spr_nr_armed, denise_spr_nr_armeds, bplcon4_denise_sbase;
int last_bpl_pix, decode_specials, decode_specials_debug, debug_dma, sprite_pixdata;
uae_u16 bplcoltable[256], sprcoltable[256], sprbplcoltable[256];
denise_spr *dprspt[8], *dprspts[8];
bool denise_strlong, denise_strlong_fast, strlong_emulation, denise_ecsshres;
bool denise_spr_may_have_zero_phase, denise_bplfmode64, denise_sprfmode64;
bool denise_blank_active, denise_hblank, denise_phblank, denise_vblank;
bool denise_vblank_ocs_prev, denise_hblank_active, denise_blank_active2;
bool denise_blank_enabled, extblank, debug_special_hvsync, debug_special_csync;
void update_sprres_set() {}
void expand_colmask() {}
void sethresolution() {}

void draw_denise_line(int, int, uae_u32, int, int, int, int, int, int, int, int,
    bool, int, bool, uae_s8, bool, linestate *) { assert(false); }
void draw_denise_bitplane_line_fast(int, int, linestate *) { assert(false); }
void draw_denise_border_line_fast(int, bool, int, linestate *) { assert(false); }
void denise_handle_quick_strobe(uae_u16, int, int) { assert(false); }
void draw_denise_vsync(int) { assert(false); }
void denise_store_registers() { assert(false); }
void denise_restore_registers() { assert(false); }
void uae_sem_wait(int *) { assert(false); }
void uae_sem_post(int *) {}
void atomic_inc(int *value) { ++*value; }
void write_log(const char *) { assert(false); }
bool multithread_denise_active() { return threaded; }
bool waitqueue_nolock() {
    assert(((rga_queue_write + 1) & DENISE_RGA_SLOT_CHUNKS_MASK) !=
        (rga_queue_read & DENISE_RGA_SLOT_CHUNKS_MASK));
    return true;
}
bool waitqueue(int) { return waitqueue_nolock(); }
""" + "\n".join(function(drawing, sig) for sig in (
            "static void flush_sprite_writes(", "static void do_aga_unaligned0(",
            "static void do_aga_unaligned1(", "static void do_ecs_unaligned(",
            "static void do_ecs_unaligned1(", "static void denise_update_reg(",
            "static void denise_update_regs(", "static void quick_denise_rga(",
            "static void update_overlapped_cycles(", "static void read_denise_line_queue(",
            "static void updatelinedata(", "static void addtowritequeue(",
            "void quick_denise_rga_queue(", "void denise_update_regs_queue(",
            "void denise_update_reg_queue(")) + "\n" +
                staged_denise_writes(custom) + r"""
void drain() {
    while (rga_queue_read != rga_queue_write) read_denise_line_queue();
}
void custom_end_drawing() { drain(); }
""" + function(drawing, "void denise_reset(") + "\n" +
                function(custom, "void restore_custom_start(") + r"""
std::vector<uae_u64> color_writes() {
    std::vector<uae_u64> out;
    for (size_t i = 0; i < effects.size(); i += 2)
        if (effects[i] == 2) out.push_back(effects[i + 1]);
    return out;
}
constexpr int color_count = 34;  // 68 writes span two full packets and a partial one.
void stage_line(uae_u16 color, uae_u64 sprite, uae_u64 plane) {
    for (int i = 0; i < color_count; ++i) {
        stage_denise_reg_write(0x180, color + i, false);
        if (i & 1) stage_denise_reg_write(0x112, plane + i, true);
        else stage_denise_reg_write(0x144, sprite + i, true);
    }
}
int main() {
    constexpr uae_u64 sprite = 0x1122334455667788ULL, plane = 0x8899aabbccddeeffULL;
    for (bool worker : {false, true}) {
        threaded = worker;
        aga_mode = true;
        aga_delayed_color_idx = -1;
        rga_denise_cycle_line = 42;
        rga_queue_read = rga_queue_write = 0;
        effects.clear();

        // The older Copper COLOR00 is still in the timed ring, not Denise's work queue.
        rga_denise[0].line = 42;
        rga_denise[0].rga = 0x180;
        rga_denise[0].v = 0x123;
        rga_denise[1].line = 42;
        rga_denise[1].rga = 0x114;
        rga_denise[1].v64 = plane + 2;
        stage_line(0x400, sprite, plane);
        drain();
        assert(color_writes().empty()); // Even overflow must wait for the timed packet.
        quick_denise_rga_queue(42, 0, 1);
        next_denise_rga();

        rga_denise[2].line = 43;
        rga_denise[2].rga = 0x180;
        rga_denise[2].v = 0x789;
        quick_denise_rga_queue(43, 2, 2);
        // Reuse both producer buffers before a worker consumes the first line.
        stage_line(0xa00, sprite + 100, plane + 100);
        drain();
        std::vector<uae_u64> expected = {0x123};
        for (int i = 0; i < color_count; ++i) expected.push_back(0x400 + i);
        expected.push_back(0x789);
        assert(color_writes() == expected);
        assert(colors[0] == 0x789 && sprite_data == sprite + 32);
        assert(bplxdat_64[1] == plane + 33 && bplxdat_64[2] == plane + 2);

        effects.clear();
        next_denise_rga();
        drain();
        expected.clear();
        for (int i = 0; i < color_count; ++i) expected.push_back(0xa00 + i);
        assert(color_writes() == expected);
        assert(colors[0] == 0xa21 && sprite_data == sprite + 132 && bplxdat_64[1] == plane + 133);

        // The next two writes wrap to the slot with the first 32-write packet.
        // An immediate write in that slot must not replay the other 31 entries.
        denise_update_reg_queue(0x182, 0x123);
        drain();
        effects.clear();
        denise_update_reg_queue(0x180, 0xdef);
        drain();
        assert((color_writes() == std::vector<uae_u64>{0xdef}));
        assert(colors[0] == 0xdef && sprite_data == sprite + 132 && bplxdat_64[1] == plane + 133);

        for (bool restore : {false, true}) {
            effects.clear();
            stage_line(0xb00, sprite, plane);
            if (restore) restore_custom_start(); else denise_reset(false);
            denise_update_reg_queue(0x180, 0x321);
            next_denise_rga();
            drain();
            assert((color_writes() == std::vector<uae_u64>{0x321}));
            assert(colors[0] == 0x321);
        }
    }
}
""")

    def test_mmu030_exception_instruction_address(self):
        run_cpp(r"""
struct {
    uae_u32 instruction_pc = 0x1000, trace_pc = 0x9000, mmu_ssw;
    uae_u32 usp, msp, isp, vbr, mmu_fault_addr, fp_ea, pcr, a[8];
    bool s = true, m = false, fpu_exp_pre, fp_unimp_ins;
    int fp_unimp_pend, intmask, ir;
} regs;
struct { int cpu_model = 68030, fpu_model = 68882; } currprefs;
constexpr int MMU030_STATEFLAG1_LASTWRITE = 1, MMU030_SSW_RW = 2;
constexpr int MMU030_SSW_SIZE_W = 4, CPU_HALT_DOUBLE_FAULT = 1;
uae_u32 pc = 0x1002, mmu030_state[2], mmu030_data_buffer_out;
uae_u32 last_fault_for_exception_3 = 0x1234, frame_address, frame_pc;
int frame_format, mmu030_opcode_stageb = 42;
#define m68k_areg(r, n) ((r).a[n])
uae_u32 m68k_getpc() { return pc; }
void m68k_setpci(uae_u32 value) { pc = value; }
int iack_cycle(int nr) { return nr; }
void exception_debug(int) {}
void MakeSR() {}
void mmu_set_super(bool) {}
uae_u32 x_get_long(uae_u32) { return 0x2000; }
void cpu_halt(int) { assert(false); }
void exception3_read_special(int, uaecptr, int, int) { assert(false); }
void fill_prefetch() {}
void exception_check_trace(int) {}
void Exception_build_stack_frame(uae_u32 addr, uae_u32 resume, uae_u32, int, int format) {
    frame_address = addr; frame_pc = resume; frame_format = format;
}
""" + function(source("src/newcpu_common.cpp"),
               "void Exception_build_stack_frame_common(") + "\n" +
                function(source("src/newcpu.cpp"), "static void Exception_mmu030 (") + r"""
int main() {
    for (int nr : {5, 6, 7}) {
        pc = 0x1002;
        Exception_mmu030(nr);
        assert(frame_address == 0x1000 && frame_pc == 0x1002 && frame_format == 2);
        assert(pc == 0x2000 && mmu030_opcode_stageb == -1);
    }
    pc = 0x1002;
    Exception_mmu030(9);
    assert(frame_address == regs.trace_pc && frame_pc == 0x1002 && frame_format == 2);
    pc = 0x1002;
    Exception_mmu030(4);
    assert(frame_format == 0 && frame_pc == 0x1002);
}
""")

    def test_68060_rte_rejects_throwaway_frame(self):
        run_cpp(r"""
#define REGPARAM2
constexpr int CYCLE_UNIT = 2;
struct { bool s = true; uae_u16 sr; uae_u32 a[8]; } regs;
#define m68k_areg(r, n) ((r).a[n])
int frame, exception, reads;
uae_u32 pc = 0x1000;
uae_u32 m68k_getpc() { return pc; }
void m68k_setpc_j(uae_u32 value) { pc = value; }
void Exception(int n) { exception = n; }
void Exception_cpu(int n) { exception = n; }
void MakeFromSR_T0() {}
void MakeFromSR() {}
void exception3_read_prefetch(uae_u32, uaecptr) { assert(false); }
#define SET_ZFLG(v) ((void)0)
#define SET_NFLG(v) ((void)0)
uae_u16 get_word(uaecptr addr) {
    assert(++reads < 10);
    return addr % 8 == 6 ? frame << 12 : 0x2000;
}
uae_u32 get_long(uaecptr) { return 0x4000; }
""" + function(source("src/cpuemu_0.cpp"),
               "uae_u32 REGPARAM2 op_4e73_0_ff(") + r"""
int main() {
    for (int format : {0, 1, 2, 3, 4, 7, 8, 15}) {
        frame = format;
        exception = reads = 0;
        regs.a[7] = 0x8000;
        pc = 0x1000;
        op_4e73_0_ff(0x4e73);
        if (format == 0 || format == 2 || format == 3 || format == 4) {
            assert(exception == 0 && pc == 0x4000);
            assert(regs.a[7] == 0x8000u + (format == 0 ? 8 : format == 4 ? 16 : 12));
        } else {
            assert(exception == 14 && pc == 0x1000 && regs.a[7] == 0x8000);
        }
    }
}
""")

    def test_68060_cache_pacing_preserves_fractional_and_explicit_charges(self):
        run_cpp(r"""
using evt_t = long long;
constexpr int CYCLE_UNIT = 512, PAL_CLOCK = 3546895;
struct { int cpu_model = 68060, cpu_clock_multiplier, cpu_frequency = 66000000; } currprefs;
int cpucycleunit, baseclock = PAL_CLOCK * 8, ce020_cycle_remainder;
bool cpu_threaded_run;
struct { bool enable_diagnostics; } cpu_thread_diag;
bool is_mainthread() { return true; }
void cpu_thread_diag_log_stall(int) {}
evt_t cycles;
void do_cck() { cycles += CYCLE_UNIT; }
evt_t get_cycles() { return cycles; }
""" + function(source("src/custom.cpp"), "void do_cycles_ce020(") + r"""
#define TRY(x) try
#define CATCH(x) catch (int x)
#define ENDTRY
#define TRY_VOLATILE volatile
struct regstruct { uaecptr instruction_pc; uae_u32 cacr; uae_u16 opcode; int spcflags, instruction_cnt; } regs;
uaecptr m68k_getpc() { return 0x1000; }
uaecptr m68k_getpci() { return m68k_getpc(); }
bool fetch_and_prefetch040(regstruct *, uae_u32) { return false; }
uae_u32 fill_icache040_inline(uae_u32) { return 0x4e710000; }
void check_debugger() {}
void bus_error() { assert(false); }
bool do_specialties(int) { return true; }

int left, charge_every;
void x_do_cycles(int units) { do_cycles_ce020(units); }
void execute(uae_u32) {
    if (charge_every && left % charge_every == 0)
        x_do_cycles(5 * cpucycleunit);
    regs.spcflags = --left == 0;
}
void (*cpufunctbl_noret[65536])(uae_u32);
""" + function(source("src/newcpu.cpp"), "static void m68k_run_3ce (") + r"""
evt_t run(int count, int charge_every_n) {
    regs = {};
    left = count;
    charge_every = charge_every_n;
    evt_t before = cycles + ce020_cycle_remainder;
    m68k_run_3ce();
    return cycles + ce020_cycle_remainder - before;
}

int main() {
    cpufunctbl_noret[0x4e71] = execute;
    cpucycleunit = CYCLE_UNIT * PAL_CLOCK / currprefs.cpu_frequency;
    assert(run(8000, 0) == 8000LL * CYCLE_UNIT * PAL_CLOCK / 66000000);

    // Switch to a multiplier with fractional charges; DIVU-like charges
    // are below one chipset tick and must not also receive the cache estimate.
    currprefs.cpu_frequency = 0;
    currprefs.cpu_clock_multiplier = 19 << 8;
    cpucycleunit = 13;
    assert(run(1600, 4) == 400 * 65 + 1200 * CYCLE_UNIT / 19);

    currprefs.cpu_model = 68040;
    assert(run(16, 0) == 4 * CYCLE_UNIT);
}
""")

    def test_040_060_cache_range_preserves_physical_instruction_and_data(self):
        cpu = source("src/newcpu.cpp")
        header = source("src/include/newcpu.h")
        memory = source("src/include/memory.h")
        types = header[header.index("#define CACHELINES020"):header.index("struct mmufixup")]
        bits = memory[memory.index("#define CACHE_ENABLE_DATA"):memory.index("extern uae_u8 ce_banktype")]
        caches = cpu[cpu.index("static struct cache020 caches020"):cpu.index("static int fallback_cpu_model,")]
        mask = cpu[cpu.index("static constexpr uae_u32 dcache040_write_mask"):].splitlines()[0]
        paths = "\n".join(function(cpu, signature) for signature in (
            "void flush_cpu_caches(bool force)",
            "static void dcache040_push_line(",
            "static void flush_cpu_caches_040_2(",
            "void flush_cpu_caches_040(uae_u16 opcode)",
            "void set_cpu_caches (bool flush)",
            "STATIC_INLINE void count_icache040_halfline(",
            "static NOINLINE uae_u32 fill_icache040_uncached(",
            "static NOINLINE uae_u32 fill_icache040_miss(",
            "static NOINLINE uae_u32 fill_icache040_slow(",
            "static inline __attribute__((always_inline)) uae_u32 fill_icache040_inline(",
            "uae_u32 get_word_icache040(uaecptr addr)",
            "STATIC_INLINE uae_u32 dcache040_get_data(",
            "STATIC_INLINE void dcache040_update(",
            "static int dcache040_fill_line(",
            "static NOINLINE uae_u32 read_dcache040_slow(",
            "static NOINLINE void write_dcache040_slow(",
            "STATIC_INLINE uae_u32 read_dcache040(",
            "STATIC_INLINE void write_dcache040(",
        ))
        run_cpp(r"""
#include <algorithm>
#define STATIC_INLINE static inline
#define NOINLINE __attribute__((noinline))
#define VALIDATE_68040_DATACACHE 0
#define DISABLE_68040_COPYBACK 0
#define m68k_areg(r, n) ((r).a[n])
struct { int cpu_model; bool cpu_compatible = true, cpu_memory_cycle_exact, cpu_data_cache = true; } currprefs;
struct { uae_u32 cacr = 0x80008000, caar, prefetch020addr, prefetch040[4], cacheholdingaddr020, a[8]; } regs;
int cacheisets04060, cacheisets04060mask, cacheitag04060mask;
int cachedsets04060, cachedsets04060mask, cachedtag04060mask;
bool mmu_pagesize_8k, hardware_bus_error;
uae_u8 ce_cachable[65536], mmu_cache_state, cache_default_data;
constexpr int FC_DATA = 1, sz_long = 2, MMU_FSLW_WE = 1;
void mmu_set_cache_default_data(uae_u8 v) { cache_default_data = v; }
void mmu_flush_cache() {}
[[noreturn]] void mmu_bus_error(uaecptr, uae_u32, int, bool, int, int, bool) { throw 2; }

uae_u32 ram[0x10000 / 4];
uaecptr failed_at = ~0u;
uae_u32 read_ram(uaecptr addr) {
    assert(!(addr & 3) && addr < sizeof(ram));
    if (addr == failed_at) {
        hardware_bus_error = true;
        return 0;
    }
    return ram[addr / 4];
}
void write_ram(uaecptr addr, uae_u32 value) {
    assert(!(addr & 3) && addr < sizeof(ram));
    ram[addr / 4] = value;
}
auto icache_fetch = read_ram;
auto dcache_lget = read_ram;
auto dcache_lput = write_ram;
""" + "\n".join((types, bits, caches, mask, paths)) + r"""
uae_u32 read_data(uaecptr addr) { return read_dcache040(addr, 2, read_ram); }
void write_data(uaecptr addr, uae_u32 value) { write_dcache040(addr, value, 2, write_ram); }
void cache_op(int scope, uaecptr addr, bool push) {
    regs.a[0] = addr;
    flush_cpu_caches_040(0xc0 | (scope << 3) | (push ? 0x20 : 0));
}

int main() {
    ce_cachable[0] = CACHE_ENABLE_BOTH;
    for (int cpu : {68040, 68060}) {
        currprefs.cpu_model = cpu;
        set_cpu_caches(true);
        for (int page_size : {4096, 8192}) {
            mmu_pagesize_8k = page_size == 8192;
            cache_op(3, 0, false);
            mmu_cache_state = CACHE_ENABLE_ALL | CACHE_ENABLE_COPYBACK;
            constexpr uaecptr a = 0x4100;
            const uaecptr b = 0x4200 + page_size / 2, outside = a + page_size;
            for (auto addr : {a, b, outside}) {
                write_ram(addr, 0x70004e75);
                assert(get_word_icache040(addr) == 0x7000);
                assert(read_data(addr) == 0x70004e75);
                write_data(addr, 0x70014e75);
            }

            cache_op(1, a + 8, true);
            assert(get_word_icache040(a) == 0x7001);
            assert(get_word_icache040(b) == 0x7000);
            write_data(a, 0x70024e75);
            cache_op(2, b + 8, true);
            assert(get_word_icache040(a) == 0x7002);
            assert(get_word_icache040(b) == 0x7001);
            assert(get_word_icache040(outside) == 0x7000);
            assert(read_ram(outside) == 0x70004e75);

            // CINVL must forget both physical copies without pushing the dirty data.
            write_data(a, 0x70034e75);
            write_ram(a, 0x70044e75);
            cache_op(1, a + 4, false);
            assert(get_word_icache040(a) == 0x7004);
            assert(read_data(a) == 0x70044e75);
        }
    }

    // Write-through does not allocate on a miss, but must reach memory on a hit.
    constexpr uaecptr cold = 0x1000;
    mmu_cache_state = CACHE_ENABLE_ALL;
    write_data(cold, 1);
    assert(read_ram(cold) == 1);
    write_ram(cold, 2);
    assert(read_data(cold) == 2);
    write_data(cold, 3);
    assert(read_ram(cold) == 3 && read_data(cold) == 3);

    // A deferred bus error during a fill must not publish the half-filled line.
    constexpr uaecptr fault = 0x1200;
    failed_at = fault + 4;
    read_data(fault);
    assert(hardware_bus_error);
    hardware_bus_error = false;
    get_word_icache040(fault);
    assert(hardware_bus_error);
    hardware_bus_error = false;
    failed_at = ~0u;
    write_ram(fault, 0x70054e75);
    assert(read_data(fault) == 0x70054e75);
    assert(get_word_icache040(fault) == 0x7005);
}
""")

    def test_cycle_exact_audio_drift_does_not_change_frame_clock(self):
        run_cpp(r"""
#include <algorithm>
#include <cmath>
#define ADJUST_LIMIT 6
using frame_time_t = long long;
struct { bool cpu_cycle_exact; } currprefs;
constexpr frame_time_t vsynctimebase_orig = 20000;
frame_time_t vsynctimebase = vsynctimebase_orig;
constexpr float scaled_sample_evtime_orig = 200;
float scaled_sample_evtime = scaled_sample_evtime_orig;
bool isvsync_chipset() { return false; }
""" + function(source("src/sounddep/sound.cpp"), "void sound_setadjust (") + r"""
int main() {
    sound_setadjust(10);
    assert(vsynctimebase == 20120 && scaled_sample_evtime == 200);
    currprefs.cpu_cycle_exact = true;
    sound_setadjust(-10);
    assert(vsynctimebase == 20000);
    assert(std::fabs(scaled_sample_evtime - 198.8f) < 0.0001f);
}
""")

    def test_cia_cnt_underflows_toggle_port_b(self):
        cia = source("src/cia.cpp")
        flags = cia[cia.index("#define CR_START"):cia.index("#define ICR_A ")]
        run_cpp(flags + r"""
constexpr int ICR_A = 1, ICR_B = 2, CIA_PIPE_CLR1 = 1, CIA_PIPE_CLR2 = 2;
struct CIATimer { uae_u32 timer, latch, timerval_prev, inputpipe; uae_u8 cr, toggle; };
struct CIA { CIATimer t[2]; } cia[2];
bool acc_mode() { return false; }
""" + function(cia, "static void timer_reset(") + function(cia, "static uae_u8 cia_inmode_cnt(") +
                function(cia, "static uae_u8 CIA_PBON(") + r"""
int main() {
    auto &c = cia[1];
    const int mode = CR_PBON | CR_OUTMODE | CR_START;
    c.t[0].cr = mode | CR_INMODE;
    c.t[1].cr = mode | CR_INMODE1 | CR_RUNMODE;
    c.t[0].toggle = c.t[1].toggle = 1;
    assert(CIA_PBON(&c, 3) == 0xc3);
    assert(cia_inmode_cnt(1) == (ICR_A | ICR_B));
    assert(CIA_PBON(&c, 3) == 3);
    assert(cia_inmode_cnt(1) == ICR_A);
    assert(CIA_PBON(&c, 3) == 0x43);
}
""")

    def test_cia_tod_reads_keep_independent_alarm_deadlines(self):
        cia = source("src/cia.cpp")
        timing = cia[cia.index("#define TOD_INC_DELAY"):cia.index("void CIAA_tod_handler(")]
        run_cpp(r"""
using evt_t = int64_t;
constexpr int CYCLE_UNIT = 512, E_CLOCK_LENGTH = 10, E_CYCLE_UNIT = CYCLE_UNIT / 2;
constexpr int e_clock_tod = -2, maxhpos = 227, ICR_ALARM = 4;
struct CIA {
    uae_u32 tod = 0, alarm = 1;
    bool todon = true;
    int tod_event_state = 0;
    evt_t tod_cck = -1;
} cia[2];
struct { bool cs_ciatodbug = false; } currprefs;
evt_t now = 0x100000000LL;
evt_t get_cck_cycles() { return now; }
evt_t get_e_cycles() { return now * CYCLE_UNIT; }
bool accurate = true;
bool acc_mode() { return accurate; }
int alarms[2];
void CIA_sync_interrupt(int n, int mask) { assert(mask == ICR_ALARM); ++alarms[n]; }
struct Event { bool active; evt_t at; uae_u32 data; void (*handler)(uae_u32); } eventtab2[4];
void event2_newevent_xx(int, evt_t delay, uae_u32 num, void (*handler)(uae_u32)) {
    for (auto &ev : eventtab2) {
        if (ev.active) continue;
        ev = {true, now + delay / CYCLE_UNIT, num, handler};
        return;
    }
    assert(false);
}
void advance(int clocks) {
    now += clocks;
    for (auto &ev : eventtab2) {
        if (ev.active && ev.at <= now) {
            ev.active = false;
            ev.handler(ev.data);
        }
    }
}
""" + function(cia, "static bool checkalarm(") + function(cia, "static bool cia_checkalarm(")
        + "\n" + timing + function(cia, "static void cia_delayed_tod(") + r"""
int main() {
    CIA_tod_handler(0, 0, true);
    CIA_tod_handler(0, 1, false);
    advance(10);
    CIA_tod_check(1);
    CIA_tod_check(1);
    assert(!cia[0].tod && !cia[1].tod);
    advance(80);
    assert(alarms[0] == 1 && alarms[1] == 1);
    assert(cia[0].tod == 1 && cia[1].tod == 1);

    // CIA-A pulse late in the line: don't subtract the line twice.
    CIA_tod_handler(200, 0, true);
    advance(maxhpos);
    cia_delayed_tod(0);
    CIA_tod_check(0);
    assert(cia[0].tod == 1);
    advance(60);
    assert(cia[0].tod == 2);

    // A read after the deadline must see the tick even before event dispatch.
    CIA_tod_handler(0, 1, false);
    CIA_tod_check(1);
    now += 90;
    CIA_tod_check(1);
    assert(cia[1].tod == 2);
    advance(1);
    assert(cia[1].tod == 2);

    accurate = false;
    cia[1].alarm = 3;
    CIA_tod_handler(0, 1, false);
    CIA_tod_check(1);
    assert(cia[1].tod == 3 && alarms[1] == 2);
    advance(90);
    assert(cia[1].tod == 3 && alarms[1] == 2);
}
""")

    def test_paula_first_dma_fetch_precedes_delayed_loop_pointer(self):
        audio = source("src/audio.cpp")
        pointers = audio[audio.index("uaecptr *audio_getpt("):audio.index("void AUDxLCL(")]
        run_cpp(r"""
#define STATIC_INLINE static inline
#define _T(x) x
constexpr int M68K_GETPC = 0;
struct { int cs_hacks, cpu_model, m68k_speed, cachesize; bool cpu_cycle_exact, cpu_compatible; }
    currprefs{0, 68020, -1, 0, false, false};
struct { uae_u32 instruction_cnt; } regs;
struct audio_channel_data {
    uaecptr lc = 0x1234, pt = 0, ptx = 0, ptx_lc_old = 0;
    bool ptx_written = false, ptx_tofetch = true, ptx_cycle_copper = false;
    uae_u32 ptx_cpu_cnt = 0xfffffff0;
    int state = 1, dsr = 1, ptx_cycle = 0;
} audio_channel[1];
bool copper_access = false;
int get_cck_cycles() { return 100; }
void audio_activate() {}
void update_audio() {}
void write_log(const char *, ...) {}
""" + function(audio, "STATIC_INLINE bool usehacks(") + pointers + r"""
int main() {
    for (int delay : {59, 60}) for (bool jit : {false, true})
    for (bool exact : {false, true}) for (bool high_first : {false, true}) {
        auto &ch = audio_channel[0];
        ch = {};
        currprefs.cachesize = jit ? 8192 : 0;
        currprefs.cpu_cycle_exact = exact;
        regs.instruction_cnt = ch.ptx_cpu_cnt + delay;
        audio_getpt(0);
        AUDxLCx(0, high_first ? 3 : 0x4567, high_first);
        AUDxLCx(0, high_first ? 0x4567 : 3, !high_first);
        bool held = !exact && (jit || delay >= 60);
        assert(audio_getloadpt(0, true) == (held ? 0x1234 : 0x34566));
        assert(audio_getloadpt(0, false) == 0x34566);
        AUDxLCx(0, 0x7890, false);
        assert(audio_getloadpt(0, true) == 0x37890);
    }
}
""")

    def test_cia_reads_do_not_invent_elapsed_time(self):
        text = function(source("src/cia.cpp"), "static uae_u8 ReadCIAReg(")
        start = text.index("\t\tuae_u16 tval")
        timer = text[start:text.index("\n\t}\n\tcase 8:", start)]
        run_cpp(r"""
constexpr int CR_START = 1, CR_RUNMODE = 8, CR_INMODE = 32, CR_INMODE1 = 64;
constexpr int SPCFLAG_CPU_SLOW = 1;
struct { int cachesize, m68k_speed; } currprefs;
struct Timer { uae_u32 timer, passed, latch, timerval_prev; uae_u8 cr; };
int slow_cpu_access = 1, cia_timer_hack_adjust = 1, slow_requests;
void set_special(int flag) { assert(flag == SPCFLAG_CPU_SLOW); ++slow_requests; }
uae_u8 read_timer(Timer *t, int reg) {
""" + timer + r"""
}
int main() {
    for (int jit : {0, 8192}) for (int speed : {0, -1}) {
        currprefs = {jit, speed};
        for (uae_u32 value : {0u, 1u, 2u, 255u, 256u, 0x1234u, 65535u}) {
            for (int mode : {CR_START, CR_START | CR_RUNMODE, CR_START | CR_INMODE1}) {
                Timer t{value, 0, value, 0xffffffff, uae_u8(mode)};
                for (int i = 0; i < 10; ++i) {
                    assert(read_timer(&t, 4) == (value & 255));
                    assert(read_timer(&t, 5) == (value >> 8));
                    assert(t.timer == value);
                }
                if (value) {
                    t.passed = 1;
                    assert(read_timer(&t, 4) == ((value - 1) & 255));
                    assert(read_timer(&t, 5) == ((value - 1) >> 8));
                }
            }
        }
    }
    assert(slow_requests > 0);
}
""")

    def test_divu_overflow_flags_for_all_initial_conditions(self):
        run_cpp(r"""
struct { int cpu_model; } currprefs;
int n, z, v, c, x;
#define SET_NFLG(a) (n = (a))
#define SET_ZFLG(a) (z = (a))
#define SET_VFLG(a) (v = (a))
#define SET_CFLG(a) (c = (a))
""" + function(source("src/newcpu_common.cpp"), "void setdivuflags(") + r"""
int main() {
    for (int cpu : {68000, 68010, 68020, 68030, 68040, 68060}) {
        currprefs.cpu_model = cpu;
        for (uae_u32 dividend : {0x10000u, 0x7fffffffu, 0x80000000u, 0xffffffffu}) {
            for (uae_u16 divisor : {uae_u16(1), uae_u16(0x8000), uae_u16(0xffff)}) {
                for (int flags = 0; flags < 32; ++flags) {
                    n = flags & 1; z = (flags >> 1) & 1;
                    v = (flags >> 2) & 1; c = (flags >> 3) & 1; x = (flags >> 4) & 1;
                    int old_n = n, old_z = z, old_x = x;
                    setdivuflags(dividend, divisor);
                    assert(v == 1 && c == 0 && x == old_x);
                    if (cpu >= 68040) {
                        assert(n == old_n && z == old_z);
                    } else {
                        bool negative = (uae_s32)dividend < 0;
                        int expected_n = cpu == 68000 ? 1 :
                            cpu == 68010 ? !(negative && (uae_s16)divisor < 0) : negative;
                        assert(n == expected_n && z == 0);
                    }
                }
            }
        }
    }
}
""")

    def test_host_interrupt_atomics_return_previous_flags(self):
        text = source("src/threaddep/thread.h")
        run_cpp(r"""
using uae_atomic = uae_u32;
""" + function(text, "static uae_atomic atomic_and(") +
                function(text, "static uae_atomic atomic_or(") + r"""
int main() {
    volatile uae_atomic flags = 0;
    assert(atomic_or(&flags, 5) == 0 && flags == 5);
    assert(atomic_or(&flags, 2) == 5 && flags == 7);
    assert(atomic_and(&flags, 6) == 7 && flags == 6);
    assert(atomic_and(&flags, 0) == 6 && flags == 0);
    assert(atomic_and(&flags, 0) == 0 && flags == 0);
}
""")

    def test_arm_movem_word_special_memory_extends_each_register(self):
        text = source("src/jit/arm/compemu_arm.cpp")
        handlers = "\n".join(function(text, f"uae_u32 REGPARAM2 op_4c90_0_comp_{mode}(")
                             for mode in ("ff", "nf"))
        run_cpp(r"""
#define REGPARAM2
constexpr int SYNC_PC_OFFSET = 100;
bool special_mem = true;
uae_u32 values[32], m68k_pc_offset;
uae_u16 mask, word;
int reads;
uae_u16 comp_get_iword(int) { return mask; }
int alloc_scratch() { return 16; }
void get_n_addr(int, int) { assert(false); }
void jnf_MVMEL_w(int, int, int) { assert(false); }
void mov_l_rr(int d, int s) { values[d] = values[s]; }
void readword(int address, int dest) {
    assert(values[address] == 0x1000u + reads * 2);
    ++reads;
    values[dest] = word;
}
void sign_extend_16_rr(int d, int s) { values[d] = (uae_s32)(uae_s16)values[s]; }
void arm_ADD_l_ri8(int d, int value) { values[d] += value; }
void sync_m68k_pc() { assert(false); }
""" + handlers + r"""
int main() {
    for (auto handler : {op_4c90_0_comp_ff, op_4c90_0_comp_nf}) {
        for (uae_u16 bits : {0, 1, 0x8000, 0xffff}) {
            for (uae_u16 input : {0, 0x7fff, 0x8000, 0xffff}) {
                for (auto &value : values) value = 0xbadf00d;
                values[8] = 0x1000;
                mask = bits; word = input; reads = 0; m68k_pc_offset = 0;
                handler(0x4c90);
                int expected_reads = 0;
                for (int i = 0; i < 16; ++i) {
                    if (bits & (1 << i)) {
                        assert(values[i] == (uae_u32)(uae_s32)(uae_s16)input);
                        ++expected_reads;
                    } else {
                        assert(values[i] == (i == 8 ? 0x1000u : 0xbadf00du));
                    }
                }
                assert(reads == expected_reads);
            }
        }
    }
}
""")

    def test_arm_constant_bitfield_offsets_match_register_offsets(self):
        for path in ("src/jit/arm/compemu_midfunc_arm64.cpp",):
            with self.subTest(path=path):
                run_cpp(r"""
#define MIDFUNC(n, name, args) void generated args
#define RW4 int
#define RR4 int
#define COMPCALL(name) name
constexpr int REG_WORK1 = 31;
struct { struct { uae_u32 val; } state[32]; } live;
uae_u32 values[32];
bool constant;
bool isconst(int) { return constant; }
int readreg(int r) { return r; }
int rmw(int r) { return r; }
void unlock2(int) {}
void arm_ADD_l_ri(int d, uae_u32 value) { values[d] += value; }
void ASR_rri(int d, int s, int shift) { values[d] = (uae_s32)values[s] >> shift; }
void ASR_wwi(int d, int s, int shift) { ASR_rri(d, s, shift); }
void ADD_rrrLSLi(int d, int s, int t, int shift) { values[d] = values[s] + (values[t] << shift); }
void ADD_wwwLSLi(int d, int s, int t, int shift) { ADD_rrrLSLi(d, s, t, shift); }
""" + function(source(path), "MIDFUNC(2,arm_ADD_ldiv8,") + r"""
int main() {
    for (uae_s32 offset : {INT32_MIN, -129, -33, -32, -31, -1, 0, 1, 31, 32, INT32_MAX}) {
        uae_s64 rounded = (uae_s64(offset) - (offset < 0 ? 31 : 0)) / 32 * 4;
        for (bool mode : {false, true}) {
            constant = mode;
            values[0] = 0x1000;
            values[1] = live.state[1].val = offset;
            generated(0, 1);
            assert(values[0] == 0x1000u + (uae_u32)rounded);
        }
    }
}
""")

    def test_arm_bit_operations_keep_other_live_flags(self):
        text = source("src/jit/arm/compemu_arm.cpp")
        for opcode in ("100", "110", "140", "150", "180", "190", "1c0", "1d0"):
            self.assertNotIn("dont_care_flags();",
                             function(text, f"uae_u32 REGPARAM2 op_{opcode}_0_comp_nf("))

    def test_threaded_jit_kicks_end_compiled_code_without_losing_cycles(self):
        text = source("src/newcpu.cpp")
        declarations = text[text.index("#if defined(__GNUC__) || defined(__clang__)\n#define CPU_THREAD_RARE(x)"):
                            text.index("static inline void cpu_thread_spin_pause()")]
        kick_state = text[text.index("// Kicking the threaded JIT."):
                          text.index("// A consistent JIT total;")]
        events = source("src/include/events.h")
        self.assertIn("cpu_thread_kick();", function(events, "STATIC_INLINE void cycles_do_special ("))
        thread = function(text, "static void run_cpu_thread(")
        self.assertRegex(thread, r"paced == 2 && CPU_THREAD_RARE\(regs\.spcflags & CPU_THREAD_KICK_FLAGS\)\)\s*cpu_thread_kick\(\);")
        self.assertIn("cpu_thread_jit_unkick();", thread)
        for path in ("src/osdep/sigsegv_handler.cpp",):
            self.assertNotIn("countdown = 0;", source(path))
        run_cpp(r"""
constexpr int CYCLE_UNIT = 512;
int countdown, pissoff_value = 1000000;
thread_local bool cpu_worker;
using evt_t = uae_u64;
void cpu_thread_spin_pause() {}
uae_s64 cpu_thread_jit_own_total() { return 0; }
void cpu_thread_timed_check(uae_s64) { assert(false); }   // timed pacing only
""" + declarations + kick_state +
                function(text, "static bool cpu_thread_jit_total(") +
                function(text, "static uae_s64 cpu_thread_progress(") +
                function(text, "static void cpu_thread_jit_set_countdown(") +
                function(text, "static void cpu_thread_jit_refill(") +
                function(text, "static void cpu_thread_jit_break(") +
                function(text, "void cpu_thread_kick()") +
                function(text, "static void cpu_thread_jit_unkick()") +
                function(text, "static void cpu_thread_jit_count(") + r"""
int main() {
    // Single-threaded: a kick ends the dispatch and keeps the count exact.
    cpu_thread_paced = 2;
    uae_s64 seen = 0;
    countdown = cpu_thread_jit_base = pissoff_value;
    countdown -= 100;
    cpu_thread_kick();
    assert(countdown == CPU_THREAD_KICK && cpu_thread_progress(&seen) == 100);
    cpu_thread_kick();   // kicked already
    assert(countdown == CPU_THREAD_KICK);
    countdown -= 7;      // the block running ends: still negative
    assert(countdown < 0 && cpu_thread_progress(&seen) == 7);
    cpu_thread_jit_count(5);   // interpreted instructions consume the kick
    assert(countdown == pissoff_value && cpu_thread_progress(&seen) == 5);
    cpu_thread_kick();
    cpu_thread_jit_break();    // a kick is left alone
    assert(countdown == CPU_THREAD_KICK && cpu_thread_progress(&seen) == 0);
    cpu_thread_jit_refill();
    assert(countdown == pissoff_value && cpu_thread_progress(&seen) == 0);
    cpu_worker = true;         // the CPU thread kicks itself without a swap
    countdown -= 3;
    cpu_thread_kick();
    assert(countdown == -1 && cpu_thread_progress(&seen) == 3);
    cpu_worker = false;
    cpu_thread_kick();
    assert(countdown == CPU_THREAD_KICK && cpu_thread_progress(&seen) == 0);
    cpu_thread_jit_unkick();   // nothing left for the next CPU loop
    assert(countdown == 0 && cpu_thread_paced == 0);
    cpu_thread_kick();         // not running the JIT: no kick
    assert(countdown == 0);

    // Concurrent: compiled blocks subtract without a lock while another
    // thread kicks. Kicks end dispatches; not one cycle is lost or made up.
    cpu_thread_paced = 2;
    seen = 0;
    countdown = cpu_thread_jit_base = pissoff_value;
    std::atomic<bool> done{false};
    uae_s64 executed = 0;
    int kicked_exits = 0, natural_exits = 0;
    std::thread worker([&] {
        cpu_worker = true;
        uae_u32 r = 1;
        for (int i = 0; i < 3000000; i++) {
            r = r * 1103515245u + 12345u;
            const int c = (r >> 16) % 64 + 1;
            const int cd = __atomic_load_n(&countdown, __ATOMIC_RELAXED);
            __atomic_store_n(&countdown, cd - c, __ATOMIC_RELAXED);
            executed += c;
            if (cd - c < 0) {
                if (cd - c < CPU_THREAD_KICKED)
                    ++kicked_exits;
                else
                    ++natural_exits;
                cpu_thread_jit_refill();
            }
            if ((i & 1023) == 0) {
                cpu_thread_jit_count(c);
                executed += c;
            }
            if ((i & 8191) == 0)
                cpu_thread_kick();
        }
        done = true;
    });
    uae_s64 total = 0;
    int kicks = 0;
    while (!done) {
        cpu_thread_kick();
        ++kicks;
        total += cpu_thread_progress(&seen);
        for (int k = 0; k < 200; k++)
            __atomic_signal_fence(__ATOMIC_SEQ_CST);
    }
    worker.join();
    total += cpu_thread_progress(&seen);
    assert(total == executed);
    assert(kicks > 0 && kicked_exits > 0);
    return 0;
}
""")

    def test_threaded_cpu_progress_and_bounded_chipset_waits(self):
        text = source("src/newcpu.cpp")
        pacing = "#if defined(__GNUC__) || defined(__clang__)\n#define CPU_THREAD_RARE(x)"
        declarations = text[text.index(pacing):
                            text.index("static inline void cpu_thread_spin_pause()")]
        kick_state = text[text.index("// Kicking the threaded JIT."):
                          text.index("// A consistent JIT total;")]
        thread = function(text, "static void run_cpu_thread(")
        start = thread.index("\t\tfor (int i = 0; i < cycles_to_do; i++)")
        batch = thread[start:thread.index("\n\t\tcheck_debugger();", start)]
        start = thread.index("\tauto poll_intlev = ")
        poll_intlev = thread[start:thread.index("\n\t};\n", start) + 4]
        run_cpp(r"""
constexpr int CYCLE_UNIT = 512;
constexpr int SPCFLAG_CPUINRESET = 1, SPCFLAG_MODE_CHANGE = 2, SPCFLAG_CALLBACK = 4;
constexpr int SPCFLAG_INT = 8, SPCFLAG_CPU_THREAD_SYNC = 16, SPCFLAG_BRK = 32;
using frame_time_t = uae_s64;
using evt_t = uae_u64;
struct { bool stopped, halted; int spcflags; } regs;
int countdown, pissoff_value = 100000, cpu_thread_reset, m68k_reset_delay;
int cpu_thread_ilvl, cpu_wakeup_sema;
uae_u32 cpu_thread_indirect_mode;
int clock_reads, spins, requests;
void cpu_thread_spin_pause() { ++spins; }
bool cpu_worker;
uae_u32 cpu_thread_blit_held;
""" + declarations + kick_state + cpu_request_modes(text) +
                function(text, "static bool cpu_thread_jit_total(") +
                function(text, "static uae_s64 cpu_thread_progress(") +
                function(text, "static bool cpu_thread_unpaced(") +
                function(text, "static void cpu_thread_jit_set_countdown(") +
                function(text, "static void cpu_thread_jit_refill(") +
                function(text, "static void cpu_thread_jit_break(") +
                function(text, "static void cpu_thread_jit_count(") + r"""
evt_t chipset_cycles;
frame_time_t syncbase = 1000000, vsynctimebase = 20000;
bool indirect;
frame_time_t read_processor_time() { return ++clock_reads * 50; }
bool service_cpu_indirect_request(bool = false) { ++requests; return indirect; }
evt_t get_cycles() { return chipset_cycles; }
void do_cycles(int n) { chipset_cycles += n; }
void check_uae_int_request() {}
int intlev() { return 0; }
void atomic_set(int *p, int value) { *p = value; }
void set_special(int flag) { regs.spcflags |= flag; }
void uae_sem_post(int *) {}
bool cpu_thread_interrupt_wakes(int) { return false; }
void cpu_thread_main_wait_wake() {}
void cpu_thread_flush_resume() {}
struct { unsigned armed; } cpu_thread_snap_main;   // no register snapshot armed
void cpu_thread_snap_publish(bool) { assert(false); }
struct { int pending; } cpu_thread_uae_kick;
""" + served_credit(text) + r"""
void run_batch(int cycles_to_do) {
    uae_s64 tokens_seen = 0, credit = 0;
    int cck_cnt = 0, intlev_prev = 0;
""" + poll_intlev + batch + r"""
}
int main() {
    cpu_thread_paced = 1;
    uae_s64 seen = 0;
    cpu_thread_tokens = 3;
    assert(cpu_thread_progress(&seen) == 3);
    assert(seen == 3 && cpu_thread_progress(&seen) == 0);
    cpu_thread_tokens = 5;
    assert(cpu_thread_progress(&seen) == 2);
    // A stale total adds nothing and does not move the mark back.
    cpu_thread_tokens = 4;
    assert(cpu_thread_progress(&seen) == 0 && seen == 5);
    cpu_thread_tokens = 6;
    assert(cpu_thread_progress(&seen) == 1);

    // The JIT: progress is live, read from countdown at any time.
    cpu_thread_paced = 2;
    seen = 0;
    countdown = cpu_thread_jit_base = pissoff_value;
    assert(cpu_thread_progress(&seen) == 0);
    countdown -= 11;   // a compiled block
    assert(cpu_thread_progress(&seen) == 11);
    cpu_thread_jit_count(42);
    assert(cpu_thread_progress(&seen) == 42);
    assert(cpu_thread_progress(&seen) == 0);
    // Work is counted once however many refills happen between chipset
    // samples; a refill itself adds no progress.
    countdown -= 17;
    cpu_thread_jit_refill();
    countdown -= pissoff_value + 3;
    cpu_thread_jit_refill();
    assert(countdown == pissoff_value);
    assert(cpu_thread_progress(&seen) == 17 + pissoff_value + 3);
    cpu_thread_jit_refill();
    assert(cpu_thread_progress(&seen) == 0);
    countdown -= 31;
    cpu_thread_jit_break();
    assert(countdown == -1 && cpu_thread_progress(&seen) == 31);
    cpu_thread_jit_break();   // already leaving: nothing changes
    assert(countdown == -1 && cpu_thread_progress(&seen) == 0);
    cpu_thread_jit_refill();
    assert(cpu_thread_progress(&seen) == 0);
    cpu_thread_jit_set_countdown(1);
    assert(cpu_thread_progress(&seen) == 0);
    cpu_thread_jit_count(2);
    assert(countdown == pissoff_value);
    assert(cpu_thread_progress(&seen) == 2);
    // A sample taken while the CPU thread changes countdown is skipped.
    ++cpu_thread_jit_seq;
    countdown -= 5;
    spins = 0;
    assert(cpu_thread_progress(&seen) == 0 && spins > 0);
    ++cpu_thread_jit_seq;
    assert(cpu_thread_progress(&seen) == 5);
    assert(!(cpu_thread_jit_seq & 1));

    cpu_thread_paced = 1;
    cpu_thread_tokens = 0;
    assert(!cpu_thread_unpaced());
    // A descheduled CPU must end the batch rather than run the chipset ahead.
    run_batch(128);
    assert(chipset_cycles == CYCLE_UNIT && spins > 0);
    assert(clock_reads > 1 && clock_reads < 100);
    for (int state = 0; state < 6; ++state) {
        regs = {};
        cpu_thread_reset = 0;
        if (state == 0) regs.stopped = true;
        if (state == 1) regs.halted = true;
        if (state == 2) regs.spcflags = SPCFLAG_CPUINRESET;
        if (state == 3) regs.spcflags = SPCFLAG_MODE_CHANGE;
        if (state == 4) regs.spcflags = SPCFLAG_CALLBACK;
        if (state == 5) cpu_thread_reset = 1;
        chipset_cycles = 0;
        clock_reads = spins = 0;
        assert(cpu_thread_unpaced());
        run_batch(128);
        assert(chipset_cycles == 128 * CYCLE_UNIT);
        assert(clock_reads == 0 && spins == 0);
    }
    regs = {};
    cpu_thread_reset = 0;
    chipset_cycles = 0;
    clock_reads = spins = requests = 0;
    indirect = true;
    run_batch(128);
    assert(chipset_cycles == 128 * CYCLE_UNIT && requests > 0);
    assert(spins == 0);
}
""")

    def test_threaded_cpu_unbounded_jit_fallback_yields_for_pause(self):
        text = source("src/newcpu.cpp")
        run_cpp(r"""
constexpr int SPCFLAG_MODE_CHANGE = 1, SPCFLAG_CPU_THREAD_SYNC = 2, CYCLE_UNIT = 512;
constexpr int jit_instruction_cycles = 4 * CYCLE_UNIT;
struct regstruct { uaecptr instruction_pc; uae_u32 opcode; int spcflags; } regs;
bool cpu_threaded_run = true;
int cpu_thread_pause_requested, cpu_cycles, uae_int_requested, steps, accounted;
bool changing_mode;
uaecptr m68k_getpc() { return 0x30000; }
uae_u32 get_jit_opcode() { return 0; }
void instruction(uae_u32) {
    if (++steps == 5) {
        if (changing_mode) regs.spcflags = SPCFLAG_MODE_CHANGE;
        else { cpu_thread_pause_requested = 1; regs.spcflags = SPCFLAG_CPU_THREAD_SYNC; }
    }
    assert(steps <= 5);
}
void (*cpufunctbl[])(uae_u32) = {instruction};
bool end_block(uae_u32) { return false; } // e.g. a constant-jump loop
void do_cycles(int) { assert(false); }
void cpu_thread_jit_count(int) { ++accounted; }
""" + function(text, "static inline bool cpu_thread_leave_jit(") +
                function(text, "static bool cpu_thread_exit_dispatch(") +
                function(text, "void exec_nostats (") + r"""
int main() {
    for (bool mode_change : {false, true}) {
        changing_mode = mode_change;
        steps = accounted = cpu_thread_pause_requested = regs.spcflags = 0;
        exec_nostats();
        assert(steps == 5 && accounted == 5);
    }
}
""")

    def test_threaded_cpu_pause_does_not_abandon_expired_jit_recompilation(self):
        text = source("src/newcpu.cpp")
        run_cpp(r"""
constexpr int SPCFLAG_MODE_CHANGE = 1, SPCFLAG_CPU_THREAD_SYNC = 2, CYCLE_UNIT = 512, MAXRUN = 4;
constexpr int jit_instruction_cycles = 4 * CYCLE_UNIT;
bool cpu_threaded_run = true;
struct regstruct {
    uaecptr instruction_pc, pc;
    uae_u32 opcode;
    uae_u16 *pc_oldp, *pc_p;
    int spcflags;
} regs;
struct cpu_history { uae_u16 *location; int specmem; };
int cpu_cycles, uae_int_requested, steps, accounted, compiled, hot_count;
int cpu_thread_pause_requested, special_mem, special_mem_default;
uae_u16 *start_pc_p;
uaecptr start_pc;
uae_u16 words[MAXRUN + 1];
bool check_for_cache_miss() { return false; }
uaecptr m68k_getpc() { return regs.pc; }
uae_u32 get_jit_opcode() { return 0; }
void instruction(uae_u32) {
    ++steps;
    regs.pc += 2;
    regs.pc_p = words + steps;
    if (steps == 2) { cpu_thread_pause_requested = 1; regs.spcflags |= SPCFLAG_CPU_THREAD_SYNC; }
    assert(steps <= MAXRUN);
}
void (*cpufunctbl[])(uae_u32) = {instruction};
bool end_block(uae_u32) { return false; }
void do_cycles(int) { assert(false); }
void cpu_thread_jit_count(int) { ++accounted; }
void compile_block(cpu_history *history, int length, int cycles) {
    assert(history[0].location == words);
    assert(length == steps && cycles == steps * 4 * CYCLE_UNIT);
    assert(hot_count == -1); // The generated handler already decremented it.
    hot_count = 7;
    ++compiled;
}
""" + function(text, "static inline bool cpu_thread_leave_jit(") +
                function(text, "static bool cpu_thread_exit_dispatch(") +
                function(text, "void execute_normal(") + r"""
int main() {
    for (int scenario : {0, 1, 2}) {
        regs = {};
        regs.pc = 0x1000;
        regs.pc_oldp = regs.pc_p = words;
        steps = accounted = compiled = 0;
        hot_count = -1;
        cpu_thread_pause_requested = scenario == 0;
        regs.spcflags = scenario == 2 ? SPCFLAG_MODE_CHANGE
            : scenario == 0 ? SPCFLAG_CPU_THREAD_SYNC : 0;
        execute_normal();
        assert(cpu_thread_exit_dispatch());
        assert(compiled == 1 && hot_count == 7);
        // Any special flag (pause raises SPCFLAG_CPU_THREAD_SYNC) ends the
        // recording, but the expired block must still be compiled.
        assert(steps == (scenario == 1 ? 2 : 1));
        assert(accounted == steps);
    }
}
""")

    def test_threaded_cpu_safepoints_nesting_and_fast_worker_exit(self):
        text = source("src/newcpu.cpp")
        threaded = text[text.index("template <typename Busy>\nstatic bool cpu_thread_poll_while("):]
        run_cpp(r"""
#include <mutex>
#include <condition_variable>
#include <chrono>
#define DEBUGGER
#define _T(x) x
#define TRY(x) try
#define CATCH(x) catch (int x)
#define ENDTRY
constexpr int SPCFLAG_MODE_CHANGE = 1, SPCFLAG_CALLBACK = 2, SPCFLAG_BRK = 4;
constexpr int SPCFLAG_CPU_THREAD_SYNC = 8;
struct { volatile int spcflags; } regs;
int debugging = 1;
struct uae_sem_t {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned count = 0;
};
uae_sem_t cpu_park_sema, cpu_resume_sema, cpu_wakeup_sema, cpu_request_sema;
void uae_sem_post(uae_sem_t *s) {
    std::lock_guard<std::mutex> lock(s->mutex);
    ++s->count;
    s->changed.notify_one();
}
void uae_sem_wait(uae_sem_t *s) {
    std::unique_lock<std::mutex> lock(s->mutex);
    s->changed.wait(lock, [s] { return s->count != 0; });
    --s->count;
}
int uae_sem_trywait(uae_sem_t *s) {
    std::lock_guard<std::mutex> lock(s->mutex);
    if (!s->count) return -1;
    --s->count;
    return 0;
}
void uae_sem_trywait_delay(uae_sem_t *s, int ms) {
    std::unique_lock<std::mutex> lock(s->mutex);
    if (s->changed.wait_for(lock, std::chrono::milliseconds(ms),
                           [s] { return s->count != 0; }))
        --s->count;
}
int cpu_thread_active, cpu_thread_pause_depth;
int cpu_thread_pause_requested, cpu_thread_parked;
int cpu_thread_debugger_waiting;
thread_local bool cpu_worker;
bool is_mainthread() { return !cpu_worker; }
int (*cpu_thread_function)(void *);
void fpu_apply_host_mode() {}
bool service_cpu_indirect_request() { return false; }
void service_cpu_thread_reset() {}
void unset_special(int flag) { __atomic_fetch_and(&regs.spcflags, ~flag, __ATOMIC_SEQ_CST); }
void set_special(int flag) { __atomic_fetch_or(&regs.spcflags, flag, __ATOMIC_SEQ_CST); }
void device_call_main_thread_callbacks() {}
void write_log(const char *, ...) {}
void cpu_thread_main_sleep(int ms) { uae_sem_trywait_delay(&cpu_request_sema, ms); }
void cpu_thread_spin_pause() { std::this_thread::yield(); }
uint64_t SDL_GetTicksNS() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
constexpr uint64_t CPU_THREAD_PARK_SPIN_NS = 50000, CPU_THREAD_IDLE_SPIN_NS = 500000;
enum { CPU_THREAD_RUNNING, CPU_THREAD_PARKED, CPU_THREAD_IDLE, CPU_THREAD_IDLE_HELD };
using uae_atomic = int;
bool cpu_threaded_run = true;
void cpu_thread_timed_resync() {}
#define CPU_THREAD_RARE(x) __builtin_expect(!!(x), 0)
struct { bool loop_running, resume_deferred; } cpu_thread_main;
struct { bool armed; } cpu_thread_snap_main;
void cpu_thread_snap_publish(bool) {}
void debug();
int cpu_thread_main_sleeping;
// INTEN on the CPU thread (no INTENA traffic here)
void cpu_thread_inten_flush() {}
void cpu_thread_inten_resync() {}
""" + wake_main(text) + "template <typename Busy>\n" + function(threaded, "static bool cpu_thread_poll_while(") +
                function(threaded, "static void cpu_thread_safepoint(") +
                function(threaded, "static void cpu_thread_idle_wait(") +
                function(threaded, "static bool cpu_thread_hold_idle(") +
                function(threaded, "static void cpu_thread_release_idle(") +
                function(text, "static bool cpu_thread_debugger_wait(") +
                function(text, "static void cpu_thread_debugger_resume(") +
                function(text, "static bool take_special(") +
                function(text, "static void check_debugger(") +
                function(text, "bool cpu_thread_pause(") +
                function(text, "static void cpu_thread_release_pause(") +
                function(text, "void cpu_thread_resume(") +
                function(text, "static inline void cpu_thread_flush_resume(") +
                function(text, "static int cpu_thread_entry(") + r"""
std::atomic<bool> finish, cpu_stopped;
std::atomic<unsigned> instructions;
std::vector<unsigned> debug_stops;
void debug() {
    assert(!cpu_worker);
    if (!cpu_thread_pause()) {
        // The worker finished after its last single step armed one more stop.
        assert(__atomic_load_n(&cpu_thread_active, __ATOMIC_ACQUIRE) == 2);
        return;
    }
    assert(__atomic_load_n(&cpu_thread_parked, __ATOMIC_ACQUIRE));
    debug_stops.push_back(instructions);
    // Single-step arms the next boundary before the parked worker resumes.
    set_special(SPCFLAG_BRK);
    cpu_thread_resume();
}
int execute(void *) {
    assert(!cpu_thread_pause());
    while (!finish.load()) {
        // As the fast paths do: a park request is seen only through the flag.
        if (regs.spcflags & SPCFLAG_CPU_THREAD_SYNC) {
            unset_special(SPCFLAG_CPU_THREAD_SYNC);
            cpu_thread_safepoint();
        }
        ++instructions;
    }
    return 0;
}
void started() {
    while (!__atomic_load_n(&cpu_thread_active, __ATOMIC_ACQUIRE))
        std::this_thread::yield();
}
int main() {
    assert(!cpu_thread_pause());
    cpu_thread_function = execute;
    std::thread worker([] { cpu_thread_entry(nullptr); });
    started();
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        assert(cpu_thread_pause());
        assert(__atomic_load_n(&cpu_thread_parked, __ATOMIC_ACQUIRE));
        assert(cpu_thread_pause());
        unsigned frozen = instructions.load();
        cpu_thread_resume();
        std::this_thread::sleep_for(std::chrono::microseconds(20));
        assert(instructions == frozen);
        cpu_thread_resume();
        while (instructions == frozen)
            std::this_thread::yield();
    }
    // Inside the chipset loop, back-to-back guards share one park: the worker
    // stays frozen until the loop flushes the deferred resume.
    cpu_thread_main.loop_running = true;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        assert(cpu_thread_pause());
        unsigned frozen = instructions.load();
        cpu_thread_resume();
        assert(cpu_thread_main.resume_deferred);
        assert(cpu_thread_pause());
        assert(!cpu_thread_main.resume_deferred);
        cpu_thread_resume();
        std::this_thread::sleep_for(std::chrono::microseconds(20));
        assert(instructions == frozen);
        assert(__atomic_load_n(&cpu_thread_parked, __ATOMIC_ACQUIRE) == CPU_THREAD_PARKED);
        cpu_thread_flush_resume();
        assert(!cpu_thread_main.resume_deferred);
        while (instructions == frozen)
            std::this_thread::yield();
    }
    cpu_thread_flush_resume();
    cpu_thread_main.loop_running = false;
    finish = true;
    worker.join();
    assert(cpu_thread_active == 2 && !cpu_thread_parked);
    assert(!cpu_thread_pause());

    // A worker sleeping in STOP is held where it is, without being woken up,
    // and stays held when an interrupt wakes it before the resume.
    cpu_thread_active = 0;
    finish = false;
    instructions = 0;
    cpu_thread_function = [](void *) {
        while (!finish.load()) {
            if (regs.spcflags & SPCFLAG_CPU_THREAD_SYNC) {
                unset_special(SPCFLAG_CPU_THREAD_SYNC);
                cpu_thread_safepoint();
            }
            if (cpu_stopped.load()) {
                cpu_thread_idle_wait(true);
                continue;
            }
            ++instructions;
        }
        return 0;
    };
    std::thread idling([] { cpu_thread_entry(nullptr); });
    started();
    unsigned held = 0;
    for (unsigned attempt = 0; attempt < 300; ++attempt) {
        cpu_stopped = attempt % 3 != 0;
        std::this_thread::sleep_for(std::chrono::microseconds(attempt % 7 * 20));
        assert(cpu_thread_pause());
        int state = __atomic_load_n(&cpu_thread_parked, __ATOMIC_ACQUIRE);
        assert(state == CPU_THREAD_PARKED || state == CPU_THREAD_IDLE_HELD);
        held += state == CPU_THREAD_IDLE_HELD;
        assert(cpu_thread_pause());
        cpu_thread_resume();
        unsigned frozen = instructions.load();
        cpu_stopped = false;
        uae_sem_post(&cpu_wakeup_sema);
        std::this_thread::sleep_for(std::chrono::microseconds(20));
        assert(instructions == frozen);
        cpu_thread_resume();
        while (instructions == frozen)
            std::this_thread::yield();
    }
    assert(held > 0);
    finish = true;
    uae_sem_post(&cpu_wakeup_sema);
    idling.join();
    assert(cpu_thread_active == 2 && !cpu_thread_parked);
    // Exiting before the starter samples state must not look like "not started".
    cpu_thread_active = 0;
    cpu_thread_function = [](void *) { return 0; };
    std::thread immediate([] { cpu_thread_entry(nullptr); });
    immediate.join();
    started();
    assert(cpu_thread_active == 2);

    cpu_thread_active = 0;
    instructions = 0;
    set_special(SPCFLAG_BRK);
    cpu_thread_function = [](void *) {
        while (instructions < 3) {
            check_debugger();
            ++instructions;
        }
        return 0;
    };
    std::thread stepping([] { cpu_thread_entry(nullptr); });
    started();
    while (__atomic_load_n(&cpu_thread_active, __ATOMIC_ACQUIRE) == 1) {
        check_debugger();
        std::this_thread::yield();
    }
    stepping.join();
    assert((debug_stops == std::vector<unsigned>{0, 1, 2}));
}
""")

    def test_threaded_cpu_register_snapshot(self):
        text = source("src/newcpu.cpp")
        snapshot = text[text.index("// Register snapshot."):
                        text.index("uae_u32 process_cpu_indirect_memory_read(")]
        run_cpp(r"""
#include <algorithm>
#define NOINLINE __attribute__((noinline))
#define CPU_THREAD_RARE(x) __builtin_expect(!!(x), 0)
uint64_t host_ns;
uint64_t SDL_GetTicksNS() { return host_ns; }
void cpu_thread_spin_pause() {}
struct addrbank { int id; };
addrbank custom_bank{1}, cia_bank{2}, chip_bank{3};
struct { int cs_fatgaryrev = -1; } currprefs;
std::atomic<uae_u32> beam{0x2c00};
uae_u16 chip_regs[4] = {0x0200, 0x4020, 0x0020, 0x1100};
uae_u8 pra = 0xfc;
bool pra_ok = true;
bool pos_ok = true;
unsigned pra_reads;
bool custom_cpu_thread_pos(uae_u16 *vposr, uae_u16 *vhposr) {
    if (!pos_ok)
        return false;
    const uae_u32 b = beam.load(std::memory_order_relaxed);
    *vposr = b >> 16;
    *vhposr = (uae_u16)b;
    return true;
}
void custom_cpu_thread_regs(uae_u16 *v) { memcpy(v, chip_regs, sizeof chip_regs); }
bool cia_cpu_thread_pra(uae_u8 *v) { ++pra_reads; *v = pra; return pra_ok; }
""" + snapshot + r"""
bool rd(const addrbank &ab, uaecptr addr, int size, uae_u32 *v) {
    return cpu_thread_snap_read(&ab, addr, size, v);
}
uae_u32 must(const addrbank &ab, uaecptr addr, int size) {
    uae_u32 v = 0xdeadbeef;
    assert(rd(ab, addr, size, &v));
    return v;
}
int main() {
    uae_u32 v;
    cpu_thread_snap_reset();
    // Nothing is used before a read through the mailbox arms it.
    assert(!rd(custom_bank, 0xdff006, 1, &v));
    cpu_thread_snap_publish(true);
    assert(!rd(custom_bank, 0xdff006, 1, &v));

    beam = 0x00012c40;
    cpu_thread_snap_arm(&custom_bank, 0xdff006, 1);
    // reads from the copy take a budget refilled from the colour clocks
    // published: give the checks below a line's worth
    for (int t = 0; t < CPU_THREAD_SNAP_BUDGET_TICKS; t++)
        cpu_thread_snap_publish(true);
    assert(must(custom_bank, 0xdff006, 1) == 0x2c40);
    assert(must(custom_bank, 0xdff004, 2) == 0x00012c40);   // VPOSR:VHPOSR together
    assert(must(custom_bank, 0xdff006, 0) == 0x2c);
    assert(must(custom_bank, 0xdff007, 0) == 0x40);
    assert(must(custom_bank, 0xc0f006, 1) == 0x2c40);       // register mirrors
    assert(!rd(custom_bank, 0xdff007, 1, &v));              // odd word: two registers
    currprefs.cs_fatgaryrev = 0;                            // Fat Gary: unmapped below 0xdf8000
    assert(!rd(custom_bank, 0xdf7006, 1, &v));
    currprefs.cs_fatgaryrev = -1;
    assert(must(custom_bank, 0xdf7006, 1) == 0x2c40);
    assert(!rd(chip_bank, 0xdff006, 1, &v));
    assert(!rd(custom_bank, 0xdff018, 1, &v));              // SERDATR has side effects
    // The beam position is copied every colour clock.
    beam = 0x00012c41;
    cpu_thread_snap_publish(true);
    assert(must(custom_bank, 0xdff006, 1) == 0x2c41);
    pos_ok = false;
    cpu_thread_snap_publish(true);
    assert(!rd(custom_bank, 0xdff004, 2, &v));             // now requires a side effect
    pos_ok = true;
    beam = 0;
    cpu_thread_snap_arm(&custom_bank, 0xdff004, 2);
    cpu_thread_snap_publish(true);
    assert(must(custom_bank, 0xdff004, 2) == 0);           // zero is a valid pair
    beam = 0x00012c41;
    cpu_thread_snap_publish(true);
    // Only armed groups are used.
    assert(!rd(custom_bank, 0xdff01e, 1, &v));
    cpu_thread_snap_arm(&custom_bank, 0xdff01e, 1);
    cpu_thread_snap_publish(false);
    assert(must(custom_bank, 0xdff002, 1) == 0x0200);
    assert(must(custom_bank, 0xdff01c, 2) == 0x40200020);
    assert(must(custom_bank, 0xdff010, 1) == 0x1100);
    assert(!rd(custom_bank, 0xdff002, 2, &v));              // DMACONR + VPOSR: two copies
    // A change is published at the next colour clock.
    chip_regs[2] = 0x0024;
    cpu_thread_snap_publish(true);
    assert(must(custom_bank, 0xdff01e, 1) == 0x0024);
    // While the chipset time stands still for longer than a line of host
    // time, reads go through the mailbox until it moves on.
    for (int i = 0; i < 2 * CPU_THREAD_SNAP_CLOCK_READS; i++)
        must(custom_bank, 0xdff006, 1);
    host_ns += CPU_THREAD_SNAP_FROZEN_NS - 1;
    for (int i = 0; i < CPU_THREAD_SNAP_CLOCK_READS; i++)
        must(custom_bank, 0xdff006, 1);
    host_ns += 1;
    {
        int i = 0;
        while (rd(custom_bank, 0xdff006, 1, &v))
            assert(++i <= CPU_THREAD_SNAP_CLOCK_READS);
    }
    assert(!rd(custom_bank, 0xdff01e, 1, &v));
    cpu_thread_snap_publish(true);
    assert(must(custom_bank, 0xdff006, 1) == 0x2c41);
    host_ns += 10 * CPU_THREAD_SNAP_FROZEN_NS;
    assert(must(custom_bank, 0xdff01e, 1) == 0x0024);      // checked again only later
    // After an interrupt only a copy published later is used.
    const uae_u32 seq = cpu_thread_snap_regs.seq;
    cpu_thread_snap_interrupt();
    assert(!rd(custom_bank, 0xdff01e, 1, &v));
    assert(must(custom_bank, 0xdff006, 1) == 0x2c41);       // the beam is not affected
    for (int i = 1; i < CPU_THREAD_SNAP_REFRESH && cpu_thread_snap_regs.seq == seq; i++)
        cpu_thread_snap_publish(true);                     // unchanged: republished
    assert(cpu_thread_snap_regs.seq != seq);
    assert(must(custom_bank, 0xdff01e, 1) == 0x0024);
    cpu_thread_snap_interrupt();
    assert(!rd(custom_bank, 0xdff01e, 1, &v));
    cpu_thread_snap_publish(false);                        // a served request republishes
    assert(must(custom_bank, 0xdff01e, 1) == 0x0024);
    // CIA-A PRA, byte reads of 0xbfe001 only
    assert(!rd(cia_bank, 0xbfe001, 0, &v));
    cpu_thread_snap_arm(&cia_bank, 0xbfe001, 0);
    cpu_thread_snap_publish(false);
    assert(must(cia_bank, 0xbfe001, 0) == 0xfc);
    assert(!rd(cia_bank, 0xbfe041, 0, &v));
    assert(!rd(cia_bank, 0xbfe101, 0, &v));
    assert(!rd(cia_bank, 0xbfe000, 1, &v));
    assert(!rd(cia_bank, 0xbfd000, 0, &v));
    pra = 0xbc;
    const unsigned before = pra_reads;
    for (int i = 0; i < CPU_THREAD_SNAP_CIA_REFRESH; i++)
        cpu_thread_snap_publish(true);
    assert(pra_reads == before + 1);
    assert(must(cia_bank, 0xbfe001, 0) == 0xbc);
    // CIA reads take a budget refilled from the colour clocks published, as
    // the CPU on the main thread pays E-clock time for each one.
    while (rd(cia_bank, 0xbfe001, 0, &v)) {}
    assert(must(custom_bank, 0xdff01e, 1) == 0x0024);      // custom registers have none
    cpu_thread_snap_publish(true);
    {
        int i = 0;
        while (rd(cia_bank, 0xbfe001, 0, &v))
            ++i;
        assert(i == cpu_thread_snap_rate.cia);
    }
    for (int t = 0; t < 4 * CPU_THREAD_SNAP_BUDGET_TICKS; t++)
        cpu_thread_snap_publish(true);
    {
        int i = 0;                                          // at most a line's worth kept
        while (rd(cia_bank, 0xbfe001, 0, &v))
            ++i;
        assert(i == CPU_THREAD_SNAP_BUDGET_TICKS * cpu_thread_snap_rate.cia);
    }
    cpu_thread_snap_publish(true);
    // The custom registers have a budget of their own: a polling loop with an
    // iteration bound must not run out of iterations at one chipset time.
    while (rd(custom_bank, 0xdff006, 1, &v)) {}
    assert(!rd(custom_bank, 0xdff01e, 1, &v));             // beam and regs share it
    assert(must(cia_bank, 0xbfe001, 0) == 0xbc);           // the CIA's is separate
    cpu_thread_snap_publish(true);
    {
        int i = 0;
        while (rd(custom_bank, 0xdff006, 1, &v))
            ++i;
        assert(i == cpu_thread_snap_rate.custom);
    }
    for (int t = 0; t < 4 * CPU_THREAD_SNAP_BUDGET_TICKS; t++)
        cpu_thread_snap_publish(true);
    {
        int i = 0;                                          // at most a line's worth kept
        while (rd(custom_bank, 0xdff006, 1, &v))
            ++i;
        assert(i == CPU_THREAD_SNAP_BUDGET_TICKS * cpu_thread_snap_rate.custom);
    }
    // A longword read takes two, like the two bus accesses it is.
    cpu_thread_snap_publish(true);
    {
        int i = 0;
        while (rd(custom_bank, 0xdff004, 2, &v))
            ++i;
        assert(i == cpu_thread_snap_rate.custom / 2);
    }
    // The budgets follow the host's speed, between a floor and a ceiling;
    // only a faster timing changes them.
    assert(cpu_thread_snap_rate.custom == CPU_THREAD_SNAP_CUSTOM_MIN);  // untimed
    assert(cpu_thread_snap_rate.cia == CPU_THREAD_SNAP_CIA_MIN);
    cpu_thread_snap_set_rate(0);
    assert(cpu_thread_snap_rate.custom == CPU_THREAD_SNAP_CUSTOM_MIN);
    cpu_thread_snap_set_rate(CPU_THREAD_SNAP_CIA_NS * 1000 / 3);        // 3 CIA reads
    assert(cpu_thread_snap_rate.cia == 3);
    assert(cpu_thread_snap_rate.custom == CPU_THREAD_SNAP_CUSTOM_MIN);
    cpu_thread_snap_set_rate(1000000);                                  // slower: kept
    assert(cpu_thread_snap_rate.cia == 3);
    cpu_thread_snap_set_rate(CPU_THREAD_SNAP_CUSTOM_NS * 1000 / (CPU_THREAD_SNAP_CUSTOM_MIN + 8));
    assert(cpu_thread_snap_rate.custom == CPU_THREAD_SNAP_CUSTOM_MIN + 8);
    cpu_thread_snap_set_rate(1);
    assert(cpu_thread_snap_rate.custom == CPU_THREAD_SNAP_CUSTOM_MAX);
    assert(cpu_thread_snap_rate.cia == CPU_THREAD_SNAP_CIA_MAX);
    for (int t = 0; t < 4 * CPU_THREAD_SNAP_BUDGET_TICKS; t++)
        cpu_thread_snap_publish(true);
    {
        int i = 0;
        while (rd(custom_bank, 0xdff006, 1, &v))
            ++i;
        assert(i == CPU_THREAD_SNAP_BUDGET_TICKS * CPU_THREAD_SNAP_CUSTOM_MAX);
    }
    cpu_thread_snap_publish(true);
    pra_ok = false;                                        // input recording started
    cpu_thread_snap_publish(false);
    assert(!rd(cia_bank, 0xbfe001, 0, &v));
    assert(must(custom_bank, 0xdff01e, 1) == 0x0024);
    pra_ok = true;
    // Unused copies expire.
    for (int i = 0; i < CPU_THREAD_SNAP_TTL; i++)
        cpu_thread_snap_publish(true);
    assert(!cpu_thread_snap_main.armed);
    assert(!rd(custom_bank, 0xdff006, 1, &v));
    assert(!rd(custom_bank, 0xdff01e, 1, &v));
    assert(!rd(cia_bank, 0xbfe001, 0, &v));
    // A stopped CPU thread finds nothing on its next start.
    cpu_thread_snap_arm(&custom_bank, 0xdff006, 1);
    cpu_thread_snap_publish(false);
    cpu_thread_snap_reset();
    assert(!rd(custom_bank, 0xdff006, 1, &v));

    // Concurrent copies are never torn: VPOSR and VHPOSR always match.
    beam = 0x0000ffff;
    cpu_thread_snap_arm(&custom_bank, 0xdff006, 1);
    cpu_thread_snap_publish(true);                         // seed the worker's clock check
    std::atomic<bool> done{false};
    std::thread chipset([&] {
        for (uae_u32 n = 0; n < 2000000; n++) {
            beam = (n & 0xffff) << 16 | (uae_u16)~n;
            cpu_thread_snap_publish(!(n % 64));           // keep the group armed
        }
        done = true;
    });
    do {
        // Isolate publication contention from the read budget tested above.
        cpu_thread_snap_worker.custom_budget = 2;
        v = must(custom_bank, 0xdff004, 2);
        assert((uae_u16)v == (uae_u16)~(v >> 16));
    } while (!done);
    chipset.join();
}
""")

    def test_threaded_cpu_held_disable_only_until_inten_is_written(self):
        text = source("src/newcpu.cpp")
        start = text.index("static struct {\n\tbool cpu;")
        inten = text[start:text.index("} cpu_thread_inten;", start) + len("} cpu_thread_inten;")]
        run_cpp(r"""
#define INTF_INTEN 0x4000
#define CPU_THREAD_RARE(x) (x)
constexpr unsigned SPCFLAG_INT = 4;
unsigned spcflags;
void set_special(unsigned flag) { spcflags |= flag; }
bool cpu_threaded_run = true;
uae_u16 intena;
struct { volatile uae_u32 inten_gen; } cpu_thread_ctl;
struct { bool intena_req; } cpu_thread_main;
void cpu_thread_intena_written(uae_u16 v);
void setclr(uae_u16 v) { if (v & 0x8000) intena |= v & 0x7fff; else intena &= ~v; }
// main thread: INTENA() as written by the CPU thread's mailbox request
void cpu_write(uae_u16 v) {
    cpu_thread_main.intena_req = true;
    setclr(v);
    cpu_thread_intena_written(v);
    cpu_thread_main.intena_req = false;
}
// main thread: INTENA() as written by the Copper
void copper_write(uae_u16 v) { setclr(v); cpu_thread_intena_written(v); }
""" + inten + "\n" +
                function(text, "void cpu_thread_intena_written(") +
                function(text, "static inline void cpu_thread_inten_publish(") +
                function(text, "static void cpu_thread_inten_resync(") +
                function(text, "bool cpu_thread_inten_held(") + r"""
// the CPU thread defers Disable() while the chipset has INTEN set
void cpu_disable() {
    cpu_thread_inten.cpu = false;
    cpu_thread_inten_publish();
}
int main() {
    // INTEN clear, then the CPU's own longword write sets INTEN and clears
    // RBF in one request: nothing is deferred, so serial_rethink() must
    // see INTEN set before the CPU thread resyncs.
    cpu_thread_inten_resync();
    assert(!cpu_thread_inten_held());
    cpu_write(0xc800);
    assert(!cpu_thread_inten_held());

    // A deferred Disable() holds INTEN off for the chipset...
    cpu_thread_inten_resync();
    cpu_disable();
    assert(cpu_thread_inten_held());
    // ...until the chipset writes INTEN, even before the CPU thread resyncs.
    copper_write(0xc000);
    assert(cpu_thread_inten_held() == false && (spcflags & SPCFLAG_INT));
    cpu_thread_inten_resync();
    assert(!cpu_thread_inten_held());

    // Writes of the source bits only do not supersede it.
    cpu_disable();
    copper_write(0x8800);
    assert(cpu_thread_inten_held());
    cpu_threaded_run = false;
    assert(!cpu_thread_inten_held());
}
""")

    def test_threaded_cpu_mailbox_completes_during_mode_changes(self):
        text = source("src/newcpu.cpp")
        run_cpp(cpu_request_modes(text) + r"""
#include <mutex>
#include <condition_variable>
#include <chrono>
#define TRY(x) try
#define CATCH(x) catch (int x)
#define THROW(x) throw (x)
#define ENDTRY
using uae_atomic = int;
struct uae_sem_t {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned count = 0;
};
uae_sem_t cpu_reply_sema, cpu_request_sema;
void uae_sem_post(uae_sem_t *s) {
    std::lock_guard<std::mutex> lock(s->mutex);
    ++s->count;
    s->changed.notify_one();
}
volatile uae_atomic cpu_thread_indirect_mode = 0xff;
std::atomic<unsigned> worker_sleeps;
bool missed(uae_sem_t *s) {
    uae_u32 mode = __atomic_load_n(&cpu_thread_indirect_mode, __ATOMIC_SEQ_CST);
    return s == &cpu_request_sema ? cpu_thread_request_pending(mode) : mode >= 0xfd;
}
void uae_sem_trywait_delay(uae_sem_t *s, int ms) {
    if (s == &cpu_reply_sema) ++worker_sleeps;
    std::unique_lock<std::mutex> lock(s->mutex);
    if (s->changed.wait_for(lock, std::chrono::milliseconds(ms),
                           [s] { return s->count != 0; }))
        --s->count;
    else if (missed(s))
        // The peer stores its work and then posts, so the timeout can end in
        // between. The post must still come: this thread's sleeping flag is set.
        assert(s->changed.wait_for(lock, std::chrono::seconds(5),
                                   [s] { return s->count != 0; }) && "lost wakeup");
        // The count stays, as for a post after the timeout.
}
volatile uae_u32 cpu_thread_indirect_addr, cpu_thread_indirect_val, cpu_thread_indirect_size;
struct { uaecptr addr; uae_u32 value; bool read, instruction; int size, exception;
         bool hardware; } cpu_thread_fault;
bool cpu_thread_servicing;
uae_u32 cpu_thread_requests_served;
int cpu_thread_main_sleeping, cpu_thread_worker_sleeping, cpu_thread_reset;
constexpr uae_u64 CPU_THREAD_REPLY_SPIN_NS = 100000;
thread_local bool worker;
bool is_cpu_thread() { return worker; }
bool cpu_thread_diag_enabled() { return false; }
uae_u64 SDL_GetTicksNS() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
void cpu_thread_diag_log_wait(uae_u64) {}
// A yield lets the peer run, but on a busy host it can cost a time slice, and
// the CPU thread spins hundreds of times before it sleeps.
std::atomic<bool> reply_held;
void cpu_thread_spin_pause() { if (!reply_held) std::this_thread::yield(); }
int bankindex(uaecptr) { return 0; }
void hardware_exception2(uaecptr, uae_u32, bool, bool, int) { throw 2; }
int device_check_intrevector(int vector) {
    assert(!worker);
    return vector == 25 ? 225 : vector;
}
unsigned reads, writes;
uae_u32 stored;
uae_u32 read(uaecptr addr) {
    assert(!worker && cpu_thread_servicing);
    ++reads;
    if (addr == 1) {
        cpu_thread_fault = {addr, 0, true, false, 1, 2, true};
        throw 2;
    }
    if (addr == 2) throw 3;
    return stored;
}
void write(uaecptr, uae_u32 value) {
    assert(!worker && cpu_thread_servicing);
    ++writes;
    stored = value;
}
struct addrbank {
    uae_u32 (*bget)(uaecptr) = read, (*wget)(uaecptr) = read, (*lget)(uaecptr) = read;
    void (*bput)(uaecptr, uae_u32) = write, (*wput)(uaecptr, uae_u32) = write,
         (*lput)(uaecptr, uae_u32) = write;
} bank;
addrbank *thread_mem_banks[] = {&bank};
// the register snapshot has its own test; nothing here is in it
bool cpu_thread_snap_read(const addrbank *, uaecptr, int, uae_u32 *) { return false; }
struct { unsigned armed; } cpu_thread_snap_main;
void cpu_thread_snap_arm(const addrbank *, uaecptr, int) {}
void cpu_thread_snap_publish(bool) { assert(false); }
uae_u32 cpu_thread_blit_held;   // no nasty blit here
bool cpu_thread_blit_nasty() { return false; }
// A pending mode change cannot cancel an instruction's hardware transaction.
constexpr unsigned SPCFLAG_MODE_CHANGE = 1, SPCFLAG_CALLBACK = 2;
struct { unsigned spcflags = SPCFLAG_MODE_CHANGE; } regs;
#define CPU_THREAD_RARE(x) (x)
#define NOINLINE __attribute__((noinline))
constexpr int CYCLE_UNIT = 512;
constexpr uae_u64 CPU_THREAD_SETTLE_NS = 5000;
// INTEN on the CPU thread: nothing here is a custom register
#define CUSTOM_INTENAR 0x01c
#define CUSTOM_INTENA 0x09a
#define INTF_INTEN 0x4000
constexpr unsigned SPCFLAG_INT = 4;
void set_special(unsigned) { assert(false); }
struct { bool cpu, chipset; } cpu_thread_inten;
bool cpu_thread_custom_touches(uaecptr, int, uae_u32, uae_u32) { return false; }
void cpu_thread_inten_check() {}
void cpu_thread_inten_publish() {}
void cpu_thread_inten_flush() { assert(false); }
void cpu_thread_inten_resync() { assert(false); }
struct { bool inten_flush; uae_u32 inten_gen; } cpu_thread_mailbox;
struct { uae_atomic inten_gen; } cpu_thread_ctl;
struct { bool intena_req; } cpu_thread_main;
struct { uae_atomic pending; } cpu_thread_uae_kick;
""" + function(text, "static inline bool cpu_thread_reply_ready(") +
                "template <typename Ready>\n" +
                function(text, "static bool cpu_thread_settle(") +
                function(text, "static NOINLINE void cpu_thread_wait_reply_slow(") +
                function(text, "static inline void cpu_thread_wait_reply(") +
                wake_main(text) +
                function(text, "static inline void cpu_thread_post_request(") +
                function(text, "static int cpu_thread_iack(") +
                function(text, "static inline void cpu_thread_post_reply(") +
                function(text, "static bool cpu_thread_main_has_work(") +
                function(text, "static bool cpu_thread_limiter_has_work(") +
                function(text, "static void cpu_thread_main_sleep(") +
                function(text, "static void cpu_thread_main_nap(") +
                function(text, "uae_u32 process_cpu_indirect_memory_read(") +
                function(text, "void process_cpu_indirect_memory_write(") +
                served_credit(text) +
                function(text, "static inline bool service_cpu_indirect_request(") + r"""
void transactions(unsigned count, unsigned pause_every = 0) {
    worker = true;
    for (unsigned value = 0; value < count; ++value) {
        process_cpu_indirect_memory_write(0, value, 2);
        assert(process_cpu_indirect_memory_read(0, 2) == value);
        if (pause_every && value % pause_every == 0)
            std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}
int main() {
    std::atomic<bool> done{false};
    std::thread cpu([&] {
        transactions(100);
        worker = true;
        for (unsigned address : {1, 2}) {
            try {
                process_cpu_indirect_memory_read(address, 1);
                assert(false);
            } catch (int exc) {
                assert(exc == (address == 1 ? 2 : 3));
            }
        }
        // Interrupt acknowledge also completes with a pending mode change.
        assert(cpu_thread_iack(25) == 225);
        assert(cpu_thread_iack(26) == 26);
        // Neither the fault nor the interrupt reply poisons the next read.
        assert(process_cpu_indirect_memory_read(0, 2) == 99);
        done = true;
    });
    while (!done) {
        service_cpu_indirect_request();
        std::this_thread::yield();
    }
    cpu.join();
    assert(reads == 103 && writes == 100);
    assert(cpu_thread_requests_served == 203);
    assert(!cpu_thread_servicing);

    // Idle main thread: it sleeps between requests (the CPU thread pauses
    // before some), and holds some replies back until the CPU thread sleeps
    // too. Both wakeups must be delivered (uae_sem_trywait_delay() checks it).
    regs.spcflags = 0;
    done = false;
    std::thread idle([&] { transactions(200, 8); done = true; });
    for (unsigned held = 0; !done;) {
        if (cpu_thread_request_pending(__atomic_load_n(&cpu_thread_indirect_mode, __ATOMIC_ACQUIRE))
            && ++held % 8 == 0) {
            const unsigned sleeps = worker_sleeps;
            reply_held = true;
            while (worker_sleeps == sleeps)
                std::this_thread::yield();
            reply_held = false;
        }
        if (!service_cpu_indirect_request())
            cpu_thread_main_sleep(1);
    }
    idle.join();
    assert(reads == 303 && writes == 300);
    assert(worker_sleeps > 0);
    assert(!cpu_thread_main_sleeping && !cpu_thread_worker_sleeping);

    // The frame limiter's naps: a request ends one, and leaves no count in
    // the semaphore, which would end a later millisecond sleep at once. A nap
    // that sleeps its whole 100 ms with a request pending lost its wakeup.
    cpu_request_sema.count = 0;
    done = false;
    unsigned woken_naps = 0, lost_naps = 0;
    std::thread napping([&] { transactions(200, 8); done = true; });
    while (!done) {
        if (service_cpu_indirect_request())
            continue;
        const auto start = std::chrono::steady_clock::now();
        cpu_thread_main_nap(100000000);
        if (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(100))
            ++woken_naps;
        else if (missed(&cpu_request_sema))
            ++lost_naps;
    }
    napping.join();
    assert(reads == 503 && writes == 500);
    assert(woken_naps > 0 && lost_naps == 0);
    assert(cpu_request_sema.count == 0);
    assert(!cpu_thread_main_sleeping);
}
""")

    def test_restoring_a_state_without_a_cartridge_keeps_the_freezer_off(self):
        text = source("src/ar.cpp")
        run_cpp(r"""
#define ACTION_REPLAY_INACTIVE -2
#define ACTION_REPLAY_IDLE 1
#define ACTION_REPLAY_ACTIVE 3
#define SPCFLAG_ACTION_REPLAY 1
uae_u8 *armemory_rom;
int action_replay_flag = ACTION_REPLAY_INACTIVE, hrtmon_flag = ACTION_REPLAY_INACTIVE;
int ar_state1, ar_state2 = -1, hidden = -1;
uaecptr arrom_start = 0x400000, arrom_size = 0x40000;
uaecptr m68k_getpc() { return 0xf80000; }
void hide_cart(int hide) { hidden = hide; }
void set_special(int) {}
""" + function(text, "bool action_replay_freezer_active(") +
                function(text, "void restore_ar_finish(") + r"""
int main() {
    // every state load runs restore_ar_finish(), with or without a chunk
    restore_ar_finish();
    assert(!action_replay_freezer_active() && hidden == -1);
    uae_u8 rom[1];
    armemory_rom = rom;
    restore_ar_finish();
    assert(action_replay_flag == ACTION_REPLAY_IDLE && hidden == 1);
}
""")

    def test_threaded_cpu_flood_hold_starts_and_ends_with_hysteresis(self):
        text = source("src/newcpu.cpp")
        state = text[text.index("#define CPU_THREAD_FLOOD_FRAMES"):
                     text.index("} cpu_thread_flood;") + len("} cpu_thread_flood;")]
        run_cpp(r"""
#include <algorithm>
#include <cstdio>
using frame_time_t = int64_t;
using TCHAR = char;
#define _T(x) x
void write_log(const char *, ...) {}
enum { CPU_BANKS_PLAIN, CPU_BANKS_THREAD, CPU_BANKS_COUNT };
frame_time_t now_time;
frame_time_t read_processor_time() { return now_time; }
constexpr frame_time_t vsynctimebase = 1000, syncbase = 50000;   // 50 frames a second
struct { bool turbo_emulation; } currprefs;
bool cpu_threaded_run;
uae_u32 cpu_thread_requests_served, cpu_thread_flood_requests;
""" + state + function(text, "static int cpu_thread_bank_mode(") +
                function(text, "static void cpu_thread_flood_forget(") +
                function(text, "static void cpu_thread_check_flood(") + r"""
// One frame: its length in percent of the frame time, and the requests the
// mailbox served (on the thread) or the counting banks counted (main thread).
void frame(int percent, uae_u32 requests) {
    now_time += vsynctimebase * percent / 100;
    if (cpu_threaded_run)
        cpu_thread_requests_served += requests;
    else if (cpu_thread_bank_mode() == CPU_BANKS_COUNT)
        cpu_thread_flood_requests += requests;
    cpu_thread_check_flood();
}
void frames(int n, int percent, uae_u32 requests) {
    for (int i = 0; i < n; i++)
        frame(percent, requests);
}
// A gap (a pause, the GUI) starts a new window.
void gap() { frame(600, 0); }
void flood() {
    cpu_threaded_run = true;
    frames(100, 100, 0);   // settles first
    for (int i = 0; i < 20 && !cpu_thread_flood.held; i++)
        frame(150, 6000);
    cpu_threaded_run = false;
}
int main() {
    auto &f = cpu_thread_flood;
    cpu_threaded_run = true;
    // Nothing is measured while the thread settles (2 s).
    frames(60, 150, 50000);
    assert(!f.held);
    frames(15, 100, 0);
    // A single very long frame (a savestate, a reset) is not a flood.
    gap();
    frames(3, 100, 50000);
    frame(400, 50000);
    frames(20, 100, 50000);
    assert(!f.held);
    // Long frames with few requests are not a flood either.
    gap();
    frames(20, 150, 1000);
    assert(!f.held);
    // A flood: long frames at more than 4000 requests per frame. The hold's
    // safety net starts at 16 s, after the counts.
    gap();
    for (int i = 0; i < 20 && !f.held; i++)
        frame(150, 6000);
    assert(f.held && f.hold_seconds == 16);
    cpu_threaded_run = false;
    // The first count comes a second into the hold, on the plain banks until then.
    frames(49, 100, 6000);
    assert(f.held && cpu_thread_bank_mode() == CPU_BANKS_PLAIN);
    frame(100, 6000);
    assert(cpu_thread_bank_mode() == CPU_BANKS_COUNT);
    // Still a flood: the hold stays, the plain banks come back, and the next
    // count comes in 2 s, then 4 s (doubling up to CPU_THREAD_FLOOD_PROBE).
    frames(26, 100, 6000);
    assert(f.held && cpu_thread_bank_mode() == CPU_BANKS_PLAIN);
    frames(99, 100, 6000);
    assert(cpu_thread_bank_mode() == CPU_BANKS_PLAIN);
    frame(100, 6000);
    assert(cpu_thread_bank_mode() == CPU_BANKS_COUNT);
    // Above half the flood's rate the hold stays, with no move back and forth.
    frames(26, 100, 3000);
    assert(f.held && cpu_thread_bank_mode() == CPU_BANKS_PLAIN);
    // The flood is over: the next count, under half the rate, ends the hold,
    // 8.5 s in, before the safety net.
    frames(199, 100, 1500);
    assert(f.held && cpu_thread_bank_mode() == CPU_BANKS_PLAIN);
    frame(100, 1500);
    assert(cpu_thread_bank_mode() == CPU_BANKS_COUNT);
    frames(26, 100, 1500);
    assert(!f.held && !f.probing && !f.was_threaded && f.hold_seconds == 16);
    // Ten quiet seconds on the thread, then the flood comes back: 32 s. It is
    // over at once, and the first count, a second in, ends the hold.
    cpu_threaded_run = true;
    frames(500, 100, 0);
    flood();
    assert(f.held && f.hold_seconds == 32);
    frames(76, 100, 0);
    assert(!f.held);
    // The quiet probe was wrong: even with zero counted requests on the
    // main thread, consecutive refloods must wait out their full holds.
    const auto check_full_hold = [&](int seconds) {
        flood();
        assert(f.held && f.hold_seconds == seconds);
        frames(seconds * 50 - 1, 100, 0);
        assert(f.held && cpu_thread_bank_mode() == CPU_BANKS_PLAIN);
        frame(100, 0);
        assert(!f.held);
    };
    check_full_hold(64);
    check_full_hold(128);
    // A flood that comes back after a quiet window on the thread is a new
    // flood (flood after flood with quiet work between): the first count
    // comes a second in again.
    cpu_threaded_run = true;
    frames(100, 100, 0);      // the retry's settle
    frames(11, 100, 0);       // one quiet window measured
    for (int i = 0; i < 20 && !f.held; i++)
        frame(150, 6000);
    assert(f.held);
    cpu_threaded_run = false;
    frames(76, 100, 0);
    assert(!f.held);
    // The retry after that early release also floods; backoff stays capped.
    check_full_hold(256);
    // A reset, a state load, warp: the flood is forgotten.
    flood();
    assert(f.held && f.hold_seconds == 256);
    currprefs.turbo_emulation = true;
    frame(100, 0);
    assert(!f.held && !f.hold_seconds && cpu_thread_bank_mode() == CPU_BANKS_PLAIN);
    currprefs.turbo_emulation = false;
}
""")

    def test_native_fgetexp_fallback_preserves_special_values(self):
        run_cpp(r"""
#include <cmath>
#include <limits>
using fptype = double;
struct fpdata { fptype fp; };
const fptype nan_value = std::numeric_limits<fptype>::quiet_NaN();
const fptype *fp_nan = &nan_value;
#define FP_FN(fn) std::fn
bool fp_is_zero(const fpdata *p) { return p->fp == 0; }
bool fp_is_nan(const fpdata *p) { return std::isnan(p->fp); }
bool fp_is_infinity(const fpdata *p) { return std::isinf(p->fp); }
void fp_normal_prec() {}
void fp_reset_normal_prec() {}
""" + function(source("src/fpp_native.cpp"), "static void fp_getexp(") + r"""
int main() {
    const double infinity = std::numeric_limits<double>::infinity();
    for (double value : {0.0, -0.0, 1.0, -1.0, 0.125, -8.0,
                        nan_value, infinity, -infinity}) {
        fpdata operand{value}, result{};
        fp_getexp(&result, &operand);
        if (!std::isfinite(value))
            assert(std::isnan(result.fp));
        else if (value == 0)
            assert(result.fp == 0 && std::signbit(result.fp) == std::signbit(value));
        else
            assert(result.fp == std::floor(std::log2(std::abs(value))));
    }
}
""")

    @unittest.skipUnless(platform.machine().lower() in ("x86_64", "amd64"),
                         "executes x86 SHR and the x86 JIT flag emitter")
    def test_x86_lsr_immediate_flags(self):
        generated = source("src/jit/x86_64/compemu_x86_64.cpp")
        handlers = "\n".join(function(generated, f"uae_u32 REGPARAM2 op_{op}_0_comp_ff(")
                             for op in ("e008", "e048", "e088"))
        emitter = function(source("src/jit/x86_64/compemu_midfunc_x86_64.cpp"),
                           "MIDFUNC(0,clear_overflow,")
        run_cpp(r"""
#include <sys/mman.h>
#define REGPARAM2
#define MIDFUNC(n, name, args) void emit_##name args
std::vector<uae_u8> bytes;
void make_flags_live_internal() {}
void raw_pushfl() { bytes.push_back(0x9c); }
void raw_popfl() { bytes.push_back(0x9d); }
void emit_byte(uae_u8 v) { bytes.push_back(v); }
""" + emitter + r"""
using Code = void (*)();
Code clear_code;
uae_u32 values[32], carry;
unsigned long flags;
uae_u32 m68k_pc_offset, needed_flags = 31;
int failure;
constexpr int S1 = 16, FLAG_V = 2, FLAG_CZNV = 15, SYNC_PC_OFFSET = 1024;
int imm8_table[] = {8, 1, 2, 3, 4, 5, 6, 7};
void dont_care_flags() {}
void start_needflags() {}
void live_flags() {}
void end_needflags() {}
void sync_m68k_pc() {}
void mov_l_ri(int d, uae_u32 v) { values[d] = v; }
void mov_b_rr(int d, int s) { values[d] = (values[d] & ~255u) | (values[s] & 255); }
void mov_w_rr(int d, int s) { values[d] = (values[d] & ~65535u) | (values[s] & 65535); }
void mov_l_rr(int d, int s) { values[d] = values[s]; }
void duplicate_carry() { carry = flags & 1; }
void clear_overflow() {
    unsigned long result;
    asm volatile("pushq %1; popfq; call *%2; pushfq; popq %0"
                 : "=&r"(result) : "r"(flags), "r"(clear_code) : "cc", "memory");
    flags = result;
}
void shrl_b_ri(int d, int count) {
    uae_u8 value = values[d];
    asm volatile("shrb %%cl,%b0; pushfq; popq %1"
                 : "+q"(value), "=r"(flags) : "c"(count) : "cc");
    values[d] = (values[d] & ~255u) | value;
}
void shrl_w_ri(int d, int count) {
    uae_u16 value = values[d];
    asm volatile("shrw %%cl,%w0; pushfq; popq %1"
                 : "+r"(value), "=r"(flags) : "c"(count) : "cc");
    values[d] = (values[d] & ~65535u) | value;
}
void shrl_l_ri(int d, int count) {
    asm volatile("shrl %%cl,%0; pushfq; popq %1"
                 : "+r"(values[d]), "=r"(flags) : "c"(count) : "cc");
}
""" + handlers + r"""
int main() {
    emit_clear_overflow();
    bytes.push_back(0xc3);
    void *page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(page != MAP_FAILED);
    std::memcpy(page, bytes.data(), bytes.size());
    assert(mprotect(page, 4096, PROT_READ | PROT_EXEC) == 0);
    clear_code = reinterpret_cast<Code>(page);
    using Handler = uae_u32 (*)(uae_u32);
    Handler shifts[] = {op_e008_0_comp_ff, op_e048_0_comp_ff, op_e088_0_comp_ff};
    int widths[] = {8, 16, 32};
    for (int w = 0; w < 3; ++w) for (int count = 1; count <= 8; ++count) {
        for (uae_u32 value : {0u, 1u, 0x80000000u, 0xffffffc1u, 0xffffffffu}) {
            uae_u32 mask = w == 2 ? ~0u : (1u << widths[w]) - 1;
            values[0] = value;
            shifts[w]((count & 7) << 9);
            assert(values[0] == ((value & ~mask) | ((value & mask) >> count)));
            assert((flags & 0x800) == 0);
            assert(carry == (((value & mask) >> (count - 1)) & 1));
            assert(bool(flags & 0x40) == (((value & mask) >> count) == 0));
        }
    }
    assert(munmap(page, 4096) == 0);
}
""")

    def test_rtc_active_accesses_preserve_carry_pulses_between_host_frames(self):
        text = source("src/rtc.cpp")
        projection = text[text.index("struct rtc_timebase {"):text.index("static uae_s64 rtc_microseconds(")]
        run_cpp(r"""
constexpr int CYCLE_UNIT = 512;
struct { int cs_rtc_adjust; } currprefs;
""" + projection + r"""
rtc_timebase base{};
uae_s64 host_us;
uae_u64 cycles;
int hz;
bool warp;
uae_s64 rtc_microseconds() {
    return rtc_project_microseconds(&base, host_us, cycles, hz, warp);
}
""" + source("src/include/rtc.h") + "\n" +
                text[text.index("static void clock_advance("):] + r"""
int main() {
    const uae_s64 epoch = 1700000000000000;
    for (int rate : {3546895, 3579545}) {
        hz = rate;
        base = {};
        cycles = 0;
        warp = false;
        rtc_msm_data msm{};
        msm.clock_control_f = 4;
        int pulses = 0, carried = 0;
        bool was_busy = false;
        for (uae_s64 elapsed = 0; elapsed < 3000000; elapsed += 16) {
            host_us = epoch + 305000 + elapsed / 20000 * 20000;
            assert(host_us % 1000000 >= 5000); // raw host polling misses every pulse
            cycles = elapsed * (uae_u64)hz * CYCLE_UNIT / 1000000;
            bool busy = (get_clock_msm(&msm, 13, nullptr) & 2) != 0;
            if (busy && !was_busy) {
                ++pulses;
                assert(msm.clock.value.tm_sec == ((epoch / 1000000 + ++carried) % 60));
            }
            was_busy = busy;
            assert(busy == (msm.clock.phase_us < 244));
            assert(msm.clock.phase_us == (305000 + elapsed - (elapsed ? 1 : 0)) % 1000000 ||
                   msm.clock.phase_us == (305000 + elapsed) % 1000000);
        }
        assert(pulses == 3);
        // No emulated time, no RTC time (a real pause calls rtc_rebase).
        uae_s64 before = rtc_microseconds();
        host_us += 7000000;
        assert(rtc_microseconds() == before);
        // A cycle counter reset rejoins the host calendar.
        cycles = 0;
        host_us += 1;
        assert(rtc_microseconds() == host_us);
        // Warp retains the wall-clock RTC instead of accelerating it.
        warp = true;
        for (int i = 0; i < 100; ++i) {
            cycles += (uae_u64)hz * CYCLE_UNIT * 4;
            host_us += 5000;
            assert(rtc_microseconds() == host_us);
        }
        warp = false;
        // Fractional cycles must accumulate rather than lose microseconds.
        base = {};
        cycles = 0;
        uae_s64 start = rtc_microseconds();
        for (int i = 1; i < 10000; ++i) {
            cycles += 3265;
            assert(rtc_microseconds() == start + cycles * 1000000 / ((uae_u64)hz * CYCLE_UNIT));
        }
        rtc_base = base;
        rtc_rebase();
        assert(!rtc_base.initialized);
        host_us += 500000; // even a subsecond pause rejoins wall time
        assert(rtc_project_microseconds(&rtc_base, host_us, cycles, hz, false) == host_us);
    }
}
""")
    def test_rtc_follows_emulated_time_and_slews_to_the_host(self):
        text = source("src/rtc.cpp")
        projection = text[text.index("struct rtc_timebase {"):text.index("static uae_s64 rtc_microseconds(")]
        run_cpp(r"""
#include <algorithm>
constexpr int CYCLE_UNIT = 512;
""" + projection + r"""
int main() {
    const uae_s64 epoch = 1700000000000000;
    for (int hz : {3546895, 3579545}) {
        const uae_u64 per_s = (uae_u64)hz * CYCLE_UNIT;
        // Quarter, normal, four and sixteen times speed, and stalled: for
        // 10 s of host time the RTC advances by the emulated time, plus at
        // most 1 % slew towards the host.
        for (int speed : {0, 1, 4, 16, 64}) {
            rtc_timebase base{};
            uae_u64 cycles = 0;
            uae_s64 previous = rtc_project_microseconds(&base, epoch, cycles, hz, false);
            assert(previous == epoch);
            for (int i = 1; i <= 2000; ++i) {
                uae_s64 host = epoch + i * 5000;
                cycles = (uae_u64)i * 5000 * per_s * speed / 4000000;
                uae_s64 sample = rtc_project_microseconds(&base, host, cycles, hz, false);
                assert(sample >= previous);
                previous = sample;
            }
            const uae_s64 emulated = 10000000LL * speed / 4;
            const uae_s64 got = previous - epoch;
            assert(got >= emulated - emulated / 100 - 1 && got <= emulated + emulated / 100 + 1);
            if (speed == 0)
                assert(got == 0);
        }
        // 0.5 % slower than real time for 10 minutes: the slew keeps the
        // RTC within about a second of the host clock.
        {
            rtc_timebase base{};
            rtc_project_microseconds(&base, epoch, 0, hz, false);
            uae_s64 sample = 0;
            for (int i = 1; i <= 60000; ++i) {
                uae_s64 host = epoch + (uae_s64)i * 10000;
                uae_u64 cycles = (uae_u64)i * 10000 * per_s * 995 / 1000 / 1000000;
                sample = rtc_project_microseconds(&base, host, cycles, hz, false);
            }
            uae_s64 drift = epoch + 600000000LL - sample;
            assert(drift >= 0 && drift <= 1100000);
        }
        // A host clock jump of over an hour re-anchors; warp keeps the host clock.
        {
            rtc_timebase base{};
            rtc_project_microseconds(&base, epoch, 0, hz, false);
            uae_s64 host = epoch + 2LL * 3600 * 1000000;
            assert(rtc_project_microseconds(&base, host, per_s / 1000000 * 20000, hz, false) == host);
            host += 5000;
            assert(rtc_project_microseconds(&base, host, per_s / 1000000 * 20000 * 50, hz, true) == host);
        }
    }
}
""")

    def test_rtc_file_calendar_restores_guest_time(self):
        text = source("src/rtc.cpp")
        run_cpp(r"""
#include <cstdlib>
struct { int cs_rtc_adjust; } currprefs;
uae_s64 now_us = 1700000000700000;  // 2023-11-14 22:13:20.7 UTC
uae_s64 rtc_microseconds() { return now_us; }
""" + source("src/include/rtc.h") + "\n" +
                text[text.index("static void clock_advance("):] + r"""
// MSM6242B digits 0-12: S1 S10 MI1 MI10 H1 H10 D1 D10 MO1 MO10 Y1 Y10 W
static void msm_digits(uae_u8 *d, const struct tm &t, bool mode24) {
    int h = t.tm_hour, h10;
    if (mode24) { h10 = h / 10; }
    else { int h12 = h % 12 ? h % 12 : 12; h10 = h12 / 10 | (h >= 12 ? 4 : 0); h = h12; }
    int y = t.tm_year % 100;
    uae_u8 v[13] = { uae_u8(t.tm_sec % 10), uae_u8(t.tm_sec / 10), uae_u8(t.tm_min % 10), uae_u8(t.tm_min / 10),
        uae_u8(h % 10), uae_u8(h10), uae_u8(t.tm_mday % 10), uae_u8(t.tm_mday / 10),
        uae_u8((t.tm_mon + 1) % 10), uae_u8((t.tm_mon + 1) / 10), uae_u8(y % 10), uae_u8(y / 10), uae_u8(t.tm_wday) };
    memcpy(d, v, 13);
}
int main() {
    setenv("TZ", "UTC", 1);
    tzset();
    const uae_s64 age = 3600LL * 1000000;
    uae_u8 d[16] = {};
    // The host's calendar when the file was written: keep following the host.
    {
        time_t then = (time_t)((now_us - age) / 1000000);
        struct tm t = *gmtime(&then);
        msm_digits(d, t, true);
        rtc_msm_data data{};
        data.clock_control_f = 4;
        auto &c = data.clock;
        assert(!rtc_restore_calendar(&data, d, age));
        assert(!c.initialized && !c.written);
        d[12] = (t.tm_wday + 1) % 7;
        assert(rtc_restore_calendar(&data, d, age));
        assert(c.written && c.value.tm_wday == d[12]);
        rtc_ricoh_data rf{};
        rf.clock_control_d = 8;
        rf.rtc_alarm[10] = 1;
        rf.rtc_alarm[11] = (t.tm_year + 1) & 3;
        uae_u8 digits[13];
        for (int i = 0; i < 13; ++i)
            digits[i] = get_clock_ricoh(&rf, i, &t);
        assert(rtc_restore_calendar(&rf, digits, age));
        assert(rf.clock.written && rf.rtc_alarm[11] == ((t.tm_year + 1) & 3));
    }
    // A guest-set time comes back moved on by the time the file is old.
    for (bool mode24 : {true, false}) for (int hour : {0, 4, 12, 23}) {
        struct tm t = {};
        t.tm_year = 101; t.tm_mon = 1; t.tm_mday = 3; t.tm_hour = hour; t.tm_min = 5; t.tm_sec = 6; t.tm_wday = 6;
        msm_digits(d, t, mode24);
        rtc_msm_data data{};
        data.clock_control_f = mode24 ? 4 : 0;
        auto &c = data.clock;
        assert(rtc_restore_calendar(&data, d, age));
        assert(c.initialized && c.written);
        assert(c.value.tm_year == 101 && c.value.tm_mon == 1);
        assert(c.value.tm_hour == (hour + 1) % 24);
        assert(c.value.tm_mday == (hour == 23 ? 4 : 3));
        assert(c.value.tm_min == 5 && c.value.tm_sec == 6);
        assert(c.phase_us == now_us % 1000000);
    }
    // RF5C01A layout: the weekday is register 6, then day, month, year.
    {
        struct tm t = {};
        t.tm_year = 99; t.tm_mon = 11; t.tm_mday = 31; t.tm_hour = 23; t.tm_min = 59; t.tm_sec = 30; t.tm_wday = 5;
        uae_u8 m[13];
        msm_digits(m, t, true);
        uae_u8 rf[13] = { m[0], m[1], m[2], m[3], m[4], m[5], m[12], m[6], m[7], m[8], m[9], m[10], m[11] };
        rtc_ricoh_data data{};
        data.clock_control_d = 8;
        data.rtc_alarm[10] = 1;
        data.rtc_alarm[11] = 3;
        auto &c = data.clock;
        assert(rtc_restore_calendar(&data, rf, age));
        assert(c.value.tm_year == 100 && c.value.tm_mon == 0 && c.value.tm_mday == 1);
        assert(c.value.tm_hour == 0 && c.value.tm_min == 59 && c.value.tm_sec == 30);
        assert(data.rtc_alarm[11] == 0);
    }
    // Digits that are no time are ignored.
    {
        uae_u8 bad[13] = { 9, 9, 0, 0, 0, 0, 1, 0, 1, 0, 1, 0, 0 };  // 99 seconds
        rtc_msm_data data{};
        data.clock_control_f = 4;
        assert(!rtc_restore_calendar(&data, bad, age) && !data.clock.initialized);
    }
    // Both hour modes retain an independent weekday, stopped calendars,
    // and the Ricoh's independently programmed leap counter.
    for (bool mode24 : {false, true}) {
        struct tm t = {};
        t.tm_year = 101; t.tm_mon = 1; t.tm_mday = 28;
        t.tm_hour = 23; t.tm_min = 59; t.tm_sec = 59; t.tm_wday = 2;
        msm_digits(d, t, mode24);
        for (uae_s64 offline : {0LL, 1000000LL, 3600000000LL}) {
            for (int stop : {1, 2, 3}) {
                rtc_msm_data data{};
                data.clock_control_f = (mode24 ? 4 : 0) | stop;
                assert(rtc_restore_calendar(&data, d, offline));
                assert(data.clock.value.tm_hour == 23 && data.clock.value.tm_sec == 59);
                assert(data.clock.value.tm_mday == 28 && data.clock.value.tm_wday == 2);
                now_us += 2000000;
                get_clock_msm(&data, 13, nullptr);
                assert(data.clock.value.tm_sec == 59);
                put_clock_msm(&data, 15, mode24 ? 4 : 0);
                now_us += 1000000;
                get_clock_msm(&data, 13, nullptr);
                assert(data.clock.value.tm_sec == 0 && data.clock.value.tm_mon == 2);
                assert(data.clock.value.tm_mday == 1 && data.clock.value.tm_wday == 3);
            }
        }
        {
            rtc_msm_data data{};
            data.clock_control_f = mode24 ? 4 : 0;
            assert(rtc_restore_calendar(&data, d, 0));
            assert(data.clock.value.tm_wday == 2);
        }
        for (bool stopped : {false, true}) {
            rtc_msm_data data{};
            data.clock_control_d = 1;
            data.clock_control_f = (mode24 ? 4 : 0) | (stopped ? 2 : 0);
            assert(rtc_restore_calendar(&data, d, age));
            assert(data.clock.value.tm_sec == 59 && data.clock.held_value.tm_sec == 59);
            assert(data.clock.carry_pending == !stopped);
            put_clock_msm(&data, 13, 0);
            assert(data.clock.value.tm_sec == (stopped ? 59 : 0));
            assert(data.clock.value.tm_mon == (stopped ? 1 : 2));
            assert(data.clock.value.tm_wday == (stopped ? 2 : 3));
        }
        uae_u8 rf[13] = { d[0], d[1], d[2], d[3], d[4],
            uae_u8(mode24 ? d[5] : (d[5] & 1) | ((d[5] & 4) ? 2 : 0)), d[12],
            d[6], d[7], d[8], d[9], d[10], d[11] };
        for (int bank = 0; bank < 4; ++bank) for (bool running : {false, true}) {
            rtc_ricoh_data data{};
            data.clock_control_d = bank | (running ? 8 : 0);
            data.rtc_alarm[10] = mode24 ? 1 : 0;
            data.rtc_alarm[11] = 0;  // 2001 is a leap year on this programmed chip.
            assert(rtc_restore_calendar(&data, rf, 1000000));
            assert(data.clock.value.tm_mday == (running ? 29 : 28));
            assert(data.clock.value.tm_wday == (running ? 3 : 2));
            assert(data.clock.value.tm_sec == (running ? 0 : 59));
            assert(data.rtc_alarm[11] == 0);
            if (!running) {
                now_us += 2000000;
                put_clock_ricoh(&data, 13, 8 | bank);
                now_us += 1000000;
                get_clock_ricoh(&data, 13, nullptr);
                assert(data.clock.value.tm_mday == 29 && data.clock.value.tm_wday == 3);
                assert(data.clock.value.tm_sec == 0);
            }
        }
    }
    // Even a calendar matching the host must remain frozen when stopped.
    {
        time_t then = (time_t)((now_us - age) / 1000000);
        struct tm t = *localtime(&then);
        msm_digits(d, t, true);
        rtc_msm_data data{};
        data.clock_control_f = 6;
        assert(rtc_restore_calendar(&data, d, age));
        assert(data.clock.value.tm_hour == t.tm_hour && data.clock.value.tm_min == t.tm_min);
    }
    // The chip counts calendar days, not the host's daylight-saving jumps.
    {
        setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1);
        tzset();
        struct tm t = {};
        t.tm_year = 124; t.tm_mon = 2; t.tm_mday = 9; t.tm_hour = 12; t.tm_wday = 2;
        msm_digits(d, t, true);
        rtc_msm_data data{};
        data.clock_control_f = 4;
        assert(rtc_restore_calendar(&data, d, 86400000000LL));
        assert(data.clock.value.tm_mday == 10 && data.clock.value.tm_hour == 12);
        assert(data.clock.value.tm_wday == 3);
    }
}
""")

    def test_rtc_savestate_samples_and_restores_the_save_instant(self):
        rtc = source("src/rtc.cpp")
        cia = source("src/cia.cpp")
        serializers = "\n".join(function(cia, signature) for signature in (
            "static uae_u8 getclockreg(", "static void save_rtc_tm(",
            "static uae_u8 *restore_rtc_tm(", "void restore_rtc_start(",
            "uae_u8 *save_rtc(", "uae_u8 *restore_rtc(",
        ))
        run_cpp(r"""
#include <cstdlib>
struct { int cs_rtc, cs_rtc_adjust; } currprefs;
uae_s64 now_us = 1700000000700000;
uae_s64 rtc_microseconds() { return now_us; }
""" + source("src/include/rtc.h") + "\n" +
                rtc[rtc.index("static void clock_advance("):] + r"""
rtc_msm_data rtc_msm{};
rtc_ricoh_data rtc_ricoh{};
bool rtc_state_restored;
#define xmalloc(type, count) ((type *)malloc(sizeof(type) * (count)))
void push32(uae_u8 *&p, uae_u32 v) {
    for (int i = 3; i >= 0; --i) *p++ = v >> (i * 8);
}
uae_u32 pull32(uae_u8 *&p) {
    uae_u32 v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | *p++;
    return v;
}
void push16(uae_u8 *&p, uae_u16 v) { *p++ = v >> 8; *p++ = v; }
uae_u16 pull16(uae_u8 *&p) { uae_u16 v = *p++; return (v << 8) | *p++; }
#define save_u32(v) push32(dst, (v))
#define restore_u32() pull32(src)
#define save_u16(v) push16(dst, (v))
#define restore_u16() pull16(src)
#define save_u8(v) (*dst++ = (v))
#define restore_u8() (*src++)
""" + serializers + r"""
void same_tm(const struct tm &a, const struct tm &b) {
    assert(a.tm_sec == b.tm_sec && a.tm_min == b.tm_min && a.tm_hour == b.tm_hour);
    assert(a.tm_mday == b.tm_mday && a.tm_mon == b.tm_mon && a.tm_year == b.tm_year);
    assert(a.tm_wday == b.tm_wday);
}
int main() {
    for (int chip : {1, 2, 3}) for (int state = 0; state < 5; ++state) {
        currprefs.cs_rtc = chip;
        now_us = 1700000000700000;
        rtc_msm = {};
        rtc_ricoh = {};
        const bool ricoh = chip == 2;
        const bool stopped = ricoh ? state == 4 : state == 1 || state == 2 || state == 4;
        const bool held = !ricoh && state >= 3;
        rtc_msm.clock_control_d = held ? 1 : 0;
        rtc_msm.clock_control_f = 4 | (state == 2 ? 1 : stopped ? 2 : 0);
        rtc_ricoh.clock_control_d = state < 4 ? 8 | state : 3;
        rtc_ricoh.rtc_alarm[10] = 1;
        rtc_ricoh.rtc_alarm[11] = 1;
        rtc_ricoh.rtc_memory[3] = 0xab;
        auto &c = ricoh ? rtc_ricoh.clock : rtc_msm.clock;
        c.initialized = c.written = c.hour12_written = true;
        c.hour12 = 11;
        c.last_us = now_us;
        c.phase_us = 700000;
        c.value.tm_year = 123; c.value.tm_mon = 11; c.value.tm_mday = 31;
        c.value.tm_hour = 23; c.value.tm_min = 59; c.value.tm_sec = 58; c.value.tm_wday = 2;
        c.held_value = c.value;
        now_us += 5500000;
        uae_u8 buffer[200];
        size_t length = 0;
        assert(save_rtc(&length, buffer) == buffer && length <= sizeof buffer);
        assert(c.last_us == now_us);
        if (stopped || held) {
            assert(c.value.tm_year == 123 && c.value.tm_sec == 58 && c.phase_us == (stopped ? 700000 : 200000));
            assert(c.hour12_written && c.carry_pending == (held && !stopped));
        } else {
            assert(c.value.tm_year == 124 && c.value.tm_mon == 0 && c.value.tm_mday == 1);
            assert(c.value.tm_hour == 0 && c.value.tm_min == 0 && c.value.tm_sec == 4);
            assert(c.value.tm_wday == 3 && c.phase_us == 200000 && !c.hour12_written);
        }
        const auto expected = c;
        const auto msm = rtc_msm;
        const auto rf = rtc_ricoh;
        now_us += 3600000000LL;
        rtc_msm = {};
        rtc_ricoh = {};
        restore_rtc_start();
        assert(!rtc_msm.clock.initialized && !rtc_ricoh.clock.initialized && !rtc_state_restored);
        assert(restore_rtc(buffer) == buffer + length && rtc_state_restored);
        assert(c.initialized && c.written && c.last_us == now_us);
        same_tm(c.value, expected.value);
        same_tm(c.held_value, expected.held_value);
        assert(c.phase_us == expected.phase_us && c.hour12 == expected.hour12);
        assert(c.hour12_written == expected.hour12_written && c.carry_pending == expected.carry_pending);
        if (ricoh) {
            assert(rtc_ricoh.clock_control_d == rf.clock_control_d);
            assert(rtc_ricoh.rtc_alarm[11] == (stopped ? 1 : 2));
            assert(!memcmp(rtc_ricoh.rtc_alarm, rf.rtc_alarm, sizeof rf.rtc_alarm));
            assert(!memcmp(rtc_ricoh.rtc_memory, rf.rtc_memory, sizeof rf.rtc_memory));
        } else {
            assert(rtc_msm.clock_control_d == msm.clock_control_d);
            assert(rtc_msm.clock_control_f == msm.clock_control_f);
        }
    }
    restore_rtc_start();
    currprefs.cs_rtc = 1;
    rtc_msm.clock_control_d = 0;
    rtc_msm.clock_control_f = 4;
    getclockreg(13, nullptr);
    const time_t host = now_us / 1000000;
    assert(rtc_msm.clock.initialized && !rtc_msm.clock.written);
    same_tm(rtc_msm.clock.value, *localtime(&host));
}
""")

    def test_rtc_hold_writes_and_banked_leap_reads(self):
        text = source("src/rtc.cpp")
        run_cpp(r"""
struct { int cs_rtc_adjust; } currprefs;
uae_s64 now_us = 1700000000700000;
uae_s64 rtc_microseconds() { return now_us; }
""" + source("src/include/rtc.h") + "\n" +
                text[text.index("static void clock_advance("):] + r"""
int main() {
    rtc_msm_data msm{};
    msm.clock_control_f = 4;
    clock_sample(&msm.clock, true, nullptr);
    msm.clock.value.tm_sec = 10;
    msm.clock.written = true;
    put_clock_msm(&msm, 13, 1);
    now_us += 400000;
    assert(get_clock_msm(&msm, 0, nullptr) == 0);
    put_clock_msm(&msm, 12, 4);
    assert(get_clock_msm(&msm, 0, nullptr) == 0);
    assert(get_clock_msm(&msm, 12, nullptr) == 4);
    assert(get_clock_msm(&msm, 13, nullptr) == 1);
    put_clock_msm(&msm, 13, 0);
    assert(get_clock_msm(&msm, 0, nullptr) == 1);
    assert(get_clock_msm(&msm, 12, nullptr) == 4);
    put_clock_msm(&msm, 13, 1);
    now_us += 100000;
    put_clock_msm(&msm, 0, 7);
    assert(get_clock_msm(&msm, 0, nullptr) == 7);
    put_clock_msm(&msm, 13, 0);
    assert(get_clock_msm(&msm, 0, nullptr) == 7);

    // A held 12-hour write retains its staging across a carry.
    put_clock_msm(&msm, 15, 0);
    put_clock_msm(&msm, 13, 1);
    put_clock_msm(&msm, 4, 1);
    now_us += 1000000;
    put_clock_msm(&msm, 5, 1);
    assert(get_clock_msm(&msm, 4, nullptr) == 1);
    assert(get_clock_msm(&msm, 5, nullptr) == 1);
    put_clock_msm(&msm, 13, 0);
    assert(get_clock_msm(&msm, 4, nullptr) == 1);
    assert(get_clock_msm(&msm, 5, nullptr) == 1);

    for (int bank : {1, 2, 3}) {
        rtc_ricoh_data ricoh{};
        ricoh.clock_control_d = 8 | bank;
        ricoh.clock.initialized = ricoh.clock.written = true;
        ricoh.clock.last_us = now_us;
        ricoh.clock.value.tm_year = 123;
        ricoh.clock.value.tm_mon = 11;
        ricoh.clock.value.tm_mday = 31;
        ricoh.clock.value.tm_hour = 23;
        ricoh.clock.value.tm_min = 59;
        ricoh.clock.value.tm_sec = 59;
        ricoh.rtc_alarm[11] = 3;
        ricoh.rtc_memory[11] = 0xab;
        now_us += 2000000;
        int value = get_clock_ricoh(&ricoh, 11, nullptr);
        assert(value == (bank == 1 ? 0 : bank == 2 ? 11 : 10));
        assert(ricoh.rtc_alarm[11] == 0);
        assert(ricoh.clock.value.tm_year == 124);
        assert(ricoh.clock.value.tm_sec == 1);
    }
}
""")
        for path, signatures in {
            "src/devices.cpp": ("void devices_reset(", "void devices_restore_start(", "void devices_unpause("),
            "src/inputdevice.cpp": ("void warpmode(",),
        }.items():
            for signature in signatures:
                self.assertIn("rtc_rebase();", function(source(path), signature))

    def test_rtc_digits_and_hour_modes(self):
        text = source("src/rtc.cpp")
        run_cpp(r"""
struct { int cs_rtc_adjust; } currprefs;
uae_s64 rtc_microseconds() { return 1700000000000000; }
""" + source("src/include/rtc.h") + "\n" +
                text[text.index("static void clock_advance("):] + r"""
int main() {
    rtc_msm_data msm{};
    rtc_ricoh_data ricoh{};
    tm date{};
    for (int year : {1999, 2000, 2026, 2099, 2100}) {
        date.tm_year = year - 1900;
        for (bool mode : {false, true}) {
            msm.yearmode = mode;
            assert(get_clock_msm(&msm, 10, &date) == year % 10);
            assert(get_clock_msm(&msm, 11, &date) == (year % 100) / 10);
        }
    }
    for (int hour = 0; hour < 24; ++hour) {
        date.tm_hour = hour;
        for (bool mode24 : {false, true}) {
            msm.clock_control_f = mode24 ? 4 : 0;
            ricoh.rtc_alarm[10] = mode24 ? 1 : 0;
            int expected = mode24 ? hour : (hour % 12 ? hour % 12 : 12);
            assert(get_clock_msm(&msm, 4, &date) == expected % 10);
            assert(get_clock_msm(&msm, 5, &date) ==
                   (expected / 10 | (!mode24 && hour >= 12 ? 4 : 0)));
            assert(get_clock_ricoh(&ricoh, 4, &date) == expected % 10);
            assert(get_clock_ricoh(&ricoh, 5, &date) ==
                   (expected / 10 | (!mode24 && hour >= 12 ? 2 : 0)));
        }
    }
    ricoh.clock_control_d = 2;
    ricoh.rtc_memory[3] = 0xab;
    assert(get_clock_ricoh(&ricoh, 3, &date) == 11);
    ricoh.clock_control_d = 3;
    assert(get_clock_ricoh(&ricoh, 3, &date) == 10);
}
""")

    def test_rtc_writable_counters_hold_stop_phase_and_calendar(self):
        text = source("src/rtc.cpp")
        run_cpp(r"""
struct { int cs_rtc_adjust; } currprefs;
uae_s64 now_us = 1700000000700000;
uae_s64 rtc_microseconds() { return now_us; }
""" + source("src/include/rtc.h") + "\n" +
                text[text.index("static void clock_advance("):] + r"""
void msm_set(rtc_msm_data *data, tm value) {
    put_clock_msm(data, 15, 7);
    for (int i = 0; i < 13; ++i)
        put_clock_msm(data, i, get_clock_msm(data, i, &value));
}
void ricoh_set(rtc_ricoh_data *data, tm value, int leap) {
    put_clock_ricoh(data, 13, 1);
    put_clock_ricoh(data, 11, leap);
    put_clock_ricoh(data, 13, 0);
    put_clock_ricoh(data, 15, 2);
    for (int i = 0; i < 13; ++i)
        put_clock_ricoh(data, i, get_clock_ricoh(data, i, &value));
}
int main() {
    rtc_msm_data msm{};
    msm.clock_control_d = 1;
    msm.clock_control_f = 4;
    assert(get_clock_msm(&msm, 8, nullptr) > 0);
    put_clock_msm(&msm, 13, 0);
    rtc_ricoh_data ricoh{};
    ricoh.clock_control_d = 8;
    ricoh.rtc_alarm[10] = 1;
    tm date{};
    date.tm_sec = 42; date.tm_min = 37; date.tm_hour = 13;
    date.tm_mday = 14; date.tm_mon = 6; date.tm_year = 95; date.tm_wday = 5;
    msm_set(&msm, date);
    ricoh_set(&ricoh, date, 3);
    now_us += 1500000;
    for (int i = 0; i < 13; ++i) {
        assert(get_clock_msm(&msm, i, nullptr) == get_clock_msm(&msm, i, &date));
        assert(get_clock_ricoh(&ricoh, i, nullptr) == get_clock_ricoh(&ricoh, i, &date));
    }
    put_clock_msm(&msm, 15, 4);
    put_clock_ricoh(&ricoh, 13, 8);
    now_us += 999999;
    assert(get_clock_msm(&msm, 0, nullptr) == 2);
    assert(get_clock_ricoh(&ricoh, 0, nullptr) == 2);
    ++now_us;
    assert(get_clock_msm(&msm, 0, nullptr) == 3);
    assert(get_clock_ricoh(&ricoh, 0, nullptr) == 3);
    assert(get_clock_msm(&msm, 13, nullptr) & 2);
    rtc_msm_data pulse = msm;
    uae_s64 pulse_start = now_us;
    for (int phase : {1, 243, 244, 999999, 1000000, 1000243, 1000244}) {
        now_us = pulse_start + phase;
        assert(bool(get_clock_msm(&pulse, 13, nullptr) & 2) == (phase % 1000000 < 244));
    }
    now_us = pulse_start;
    now_us += 450000;
    put_clock_msm(&msm, 13, 1);
    now_us += 850000;
    assert(get_clock_msm(&msm, 0, nullptr) == 3);
    put_clock_msm(&msm, 13, 0);
    assert(get_clock_msm(&msm, 0, nullptr) == 4);
    now_us += 700000;
    assert(get_clock_msm(&msm, 0, nullptr) == 5);
    assert(get_clock_ricoh(&ricoh, 0, nullptr) == 5);
    for (int month : {1, 3, 11}) for (int year : {23, 24, 99}) {
        date.tm_sec = date.tm_min = 59; date.tm_hour = 23;
        date.tm_mon = month; date.tm_year = year; date.tm_wday = 6;
        date.tm_mday = month == 1 ? 28 : month == 3 ? 30 : 31;
        msm_set(&msm, date);
        ricoh_set(&ricoh, date, year & 3);
        put_clock_msm(&msm, 15, 4);
        put_clock_ricoh(&ricoh, 13, 8);
        now_us += 1000000;
        int day = month == 1 && year == 24 ? 29 : 1;
        assert(get_clock_msm(&msm, 6, nullptr) == day % 10);
        assert(get_clock_msm(&msm, 7, nullptr) == day / 10);
        assert(get_clock_msm(&msm, 12, nullptr) == 0);
        assert(get_clock_ricoh(&ricoh, 7, nullptr) == day % 10);
        assert(get_clock_ricoh(&ricoh, 8, nullptr) == day / 10);
        assert(get_clock_ricoh(&ricoh, 6, nullptr) == 0);
        if (month == 11) {
            put_clock_ricoh(&ricoh, 13, 9);
            assert(get_clock_ricoh(&ricoh, 11, nullptr) == ((year + 1) & 3));
        }
    }
    for (int seconds : {20, 40}) {
        date.tm_sec = seconds; date.tm_min = 37; date.tm_hour = 13;
        date.tm_mday = 14; date.tm_mon = 6; date.tm_year = 95;
        msm_set(&msm, date);
        put_clock_msm(&msm, 15, 4);
        put_clock_msm(&msm, 13, 8);
        assert(get_clock_msm(&msm, 0, nullptr) == 0);
        assert(get_clock_msm(&msm, 1, nullptr) == 0);
        assert(get_clock_msm(&msm, 2, nullptr) == (seconds < 30 ? 7 : 8));
        assert(!(get_clock_msm(&msm, 13, nullptr) & 8));
    }
    for (int initial = 0; initial < 24; ++initial) {
        for (int hour = 0; hour < 24; ++hour) for (int order = 0; order < 2; ++order) {
            date.tm_hour = initial;
            msm_set(&msm, date);
            ricoh.rtc_alarm[10] = 1;
            ricoh_set(&ricoh, date, 3);
            put_clock_msm(&msm, 15, 3);
            put_clock_ricoh(&ricoh, 13, 1);
            put_clock_ricoh(&ricoh, 10, 0);
            put_clock_ricoh(&ricoh, 13, 0);
            date.tm_hour = hour;
            for (int j = 0; j < 2; ++j) {
                int reg = 4 + (j ^ order);
                put_clock_msm(&msm, reg, get_clock_msm(&msm, reg, &date));
                put_clock_ricoh(&ricoh, reg, get_clock_ricoh(&ricoh, reg, &date));
            }
            assert(msm.clock.value.tm_hour == hour);
            assert(ricoh.clock.value.tm_hour == hour);
        }
    }
    for (int hour = 0; hour < 24; ++hour) {
        put_clock_msm(&msm, 15, 3);
        put_clock_ricoh(&ricoh, 13, 1);
        put_clock_ricoh(&ricoh, 10, 0);
        put_clock_ricoh(&ricoh, 13, 0);
        date.tm_hour = hour;
        date.tm_min = date.tm_sec = 59;
        for (int i = 0; i < 13; ++i) {
            put_clock_msm(&msm, i, get_clock_msm(&msm, i, &date));
            put_clock_ricoh(&ricoh, i, get_clock_ricoh(&ricoh, i, &date));
        }
        for (int i : {4, 5}) {
            assert(get_clock_msm(&msm, i, nullptr) == get_clock_msm(&msm, i, &date));
            assert(get_clock_ricoh(&ricoh, i, nullptr) == get_clock_ricoh(&ricoh, i, &date));
        }
        put_clock_msm(&msm, 15, 0);
        put_clock_ricoh(&ricoh, 13, 8);
        now_us += 1000000;
        tm next = date;
        next.tm_hour = (hour + 1) % 24;
        for (int i : {4, 5}) {
            assert(get_clock_msm(&msm, i, nullptr) == get_clock_msm(&msm, i, &next));
            assert(get_clock_ricoh(&ricoh, i, nullptr) == get_clock_ricoh(&ricoh, i, &next));
        }
        put_clock_ricoh(&ricoh, 13, 0);
        put_clock_ricoh(&ricoh, 15, 2);
    }
    ricoh.rtc_alarm[10] = 1;
    date.tm_hour = 23; date.tm_min = date.tm_sec = 59;
    date.tm_mday = 28; date.tm_mon = 1; date.tm_year = 24;
    ricoh_set(&ricoh, date, 3);
    put_clock_ricoh(&ricoh, 13, 8);
    now_us += 1000000;
    assert(get_clock_ricoh(&ricoh, 7, nullptr) == 1);
    assert(get_clock_ricoh(&ricoh, 9, nullptr) == 3);
    put_clock_ricoh(&ricoh, 13, 10);
    put_clock_ricoh(&ricoh, 3, 0xb);
    put_clock_ricoh(&ricoh, 13, 11);
    put_clock_ricoh(&ricoh, 3, 0xa);
    assert(get_clock_ricoh(&ricoh, 3, nullptr) == 0xa);
    put_clock_ricoh(&ricoh, 13, 10);
    assert(get_clock_ricoh(&ricoh, 3, nullptr) == 0xb);
    put_clock_ricoh(&ricoh, 13, 9);
    for (int leap = 0; leap < 4; ++leap) {
        put_clock_ricoh(&ricoh, 11, leap);
        assert(get_clock_ricoh(&ricoh, 11, nullptr) == leap);
    }
}
""")

    def _run_event2(self, scenario):
        """Run scenario against the whole production event2 queue of events.cpp."""
        text = source("src/events.cpp")
        header = source("src/include/events.h")
        start = text.index("static int event2max;")
        end = text.index("void event_init(void)", start)
        declarations = "".join(function(header, signature) + ";\n" for signature in (
            "struct ev\n", "struct ev2\n", "enum {\n\tev_sync", "enum {\n\tev2_misc"))
        run_cpp(r"""
using evt_t = long long;
using evfunc = void (*)();
using evfunc2 = void (*)(uae_u32);
constexpr evt_t EVT_MAX = 0x7fffffffffffffffLL;
constexpr int CYCLE_UNIT = 512;
#define _T(x) x
""" + declarations + r"""
ev eventtab[ev_max];
ev2 eventtab2[ev2_max];
struct { bool cpu_memory_cycle_exact = true; } currprefs;
evt_t now = 1000, nextevent;
evt_t get_cycles() { return now; }
void events_schedule() {}
void write_log(const char*, ...) {}
void event_doint_delay_do_ext(uae_u32);
void event2_newevent_xx(int, evt_t, uae_u32, evfunc2);
""" + text[start:end] + function(text, "void clear_events(void)") + r"""
using Trace = std::vector<uae_u32>;
constexpr uae_u32 CLR = 0x80000000;
Trace trace;
uae_u32 intreq;
void event_doint_delay_do_ext(uae_u32 v) { intreq |= v; trace.push_back(v); }
void clear_intreq(uae_u32 v) { intreq &= ~v; trace.push_back(CLR | v); }
void note(uae_u32 v) { trace.push_back(v); }
void filler(uae_u32) { assert(false); }
void at(evt_t t, uae_u32 data, evfunc2 func) { event2_newevent_xx(-1, t, data, func); }
void reset() { clear_events(); trace.clear(); intreq = 0; }
void dispatch(evt_t t) { now += t; MISC_handler(); }
Trace sequence(uae_u32 first, uae_u32 last) {
    Trace values;
    for (uae_u32 v = first; v <= last; ++v) values.push_back(v);
    return values;
}
""" + scenario)

    def test_event2_same_cycle_events_keep_enqueue_order_across_slot_wrap(self):
        self._run_event2(r"""
int main() {
    const auto set = event_doint_delay_do_ext;
    // The second event lands in the lower slot freed by the cancelled filler.
    for (bool set_first : {true, false}) {
        reset();
        at(10, 0, filler);
        at(10, 8, set_first ? set : clear_intreq);
        event2_newevent_x_remove(filler);
        at(10, 8, set_first ? clear_intreq : set);
        dispatch(10);
        assert(trace == (set_first ? Trace{8, CLR | 8} : Trace{CLR | 8, 8}));
        assert(intreq == (set_first ? 0u : 8u));
    }
    // #2988: the two CIA requests must leave the level-2 bit set.
    reset();
    now = 11061992448LL - CYCLE_UNIT;
    at(CYCLE_UNIT, 0, filler);
    at(CYCLE_UNIT, 1, filler);
    at(CYCLE_UNIT, 8, clear_intreq);
    at(CYCLE_UNIT, 8, set);
    event2_newevent_x_remove(filler);
    at(CYCLE_UNIT, 8, set);
    dispatch(CYCLE_UNIT);
    assert(intreq == 8);

    // Neither an identical nor a mergeable SET may move ahead of the CLEAR.
    for (uae_u32 second : {1u, 2u}) {
        reset();
        at(10, 1, set);
        at(10, 3, clear_intreq);
        at(10, second, set);
        dispatch(10);
        assert((trace == Trace{1, CLR | 3, second}));
        assert(intreq == second);
    }
}
""")

    def test_event2_callbacks_cancel_and_requeue_behind_pending_events(self):
        self._run_event2(r"""
void victim(uae_u32) { assert(false); }
void cancel(uae_u32 v) { note(v); event2_newevent_x_remove(victim); }
void requeue(uae_u32 v) { note(v); at(0, 4, note); }
int main() {
    reset();
    at(10, 1, cancel);
    at(10, 2, victim);
    at(10, 3, note);
    dispatch(10);
    assert((trace == Trace{1, 3}));
    assert(!eventtab[ev_misc].active);

    // The requeued event reuses the dispatching slot but is the newest.
    reset();
    at(10, 1, requeue);
    at(10, 2, note);
    at(10, 3, note);
    dispatch(10);
    assert((trace == sequence(1, 4)));
    assert(!eventtab[ev_misc].active);
}
""")

    def test_event2_full_queue_merges_only_latest_ext_and_overflows_fifo(self):
        self._run_event2(r"""
void fill(uae_u32 first, uae_u32 last) {
    for (uae_u32 v = first; v <= last; ++v) at(10, v, note);
}
int main() {
    const auto set = event_doint_delay_do_ext;
    // Overflow runs the oldest event, not the one in the lowest slot.
    reset();
    at(10, 0, filler);
    fill(1, 15);
    event2_newevent_x_remove(filler);
    fill(16, 16);
    assert(trace.empty());
    fill(17, 17);
    assert(trace == Trace{1});
    dispatch(10);
    assert(trace == sequence(1, 17));

    reset();
    fill(1, 15);
    at(10, 0x100, set);
    at(10, 0x200, set);
    assert(trace.empty());
    dispatch(10);
    Trace expected = sequence(1, 15);
    expected.push_back(0x300);
    assert(trace == expected);

    // A newer event separates the two SETs: merging would reorder them.
    reset();
    at(10, 0x100, set);
    fill(1, 15);
    at(10, 0x200, set);
    assert(trace == Trace{0x100});
    dispatch(10);
    expected = sequence(1, 15);
    expected.insert(expected.begin(), 0x100);
    expected.push_back(0x200);
    assert(trace == expected);
}
""")

    def test_event2_overflow_skips_rearmed_timers(self):
        self._run_event2(r"""
void tick(uae_u32 v) {
    note(v);
    assert(trace.size() <= ev2_max);
    at(5, v, tick);
}
int main() {
    reset();
    at(5, 1, tick);
    for (unsigned v = 2; v <= ev2_max; ++v) at(10, v, note);
    at(10, 17, note);
    assert((trace == Trace{1, 2}));
    dispatch(5);
    assert((trace == Trace{1, 2, 1}));

    reset();
    for (unsigned v = 1; v <= ev2_max; ++v) at(5, v, tick);
    at(10, 17, note);
    assert(trace == sequence(1, ev2_max));
    uae_u64 through;
    int slots[ev2_max];
    assert(event2_pending(slots, through) == ev2_max);
    for (int i : slots) assert(eventtab2[i].handler == tick);
}
""")

    def test_event2_restore_keeps_identical_pending_writes(self):
        self._run_event2(r"""
int main() {
    reset();
    event2_restore(10, 42, note);
    event2_restore(10, 42, note);
    dispatch(10);
    assert((trace == Trace{42, 42}));
}
""")

    def test_event2_pending_and_drain_follow_time_then_enqueue_order(self):
        self._run_event2(r"""
Trace pending() {
    int slots[ev2_max];
    uae_u64 through;
    const int count = event2_pending(slots, through);
    Trace values;
    for (int i = 0; i < count; ++i) {
        assert(eventtab2[slots[i]].active);
        values.push_back(eventtab2[slots[i]].data);
    }
    return values;
}
void again(uae_u32 v) { note(v); at(5, v, again); }
void victim(uae_u32) { assert(false); }
void replace(uae_u32 v) {
    note(v);
    event2_newevent_x_remove(victim);
    at(5, 3, note);
}
int main() {
    reset();
    at(10, 90, filler);
    at(10, 1, note);
    at(20, 4, note);
    at(10, 2, note);
    event2_newevent_x_remove(filler);
    at(10, 3, note); // Lowest slot, but last of its cycle.
    assert(pending() == sequence(1, 4));
    assert(trace.empty());
    event2_drain();
    assert(trace == sequence(1, 4));
    assert(pending().empty());

    // Only the initially pending batch runs.
    reset();
    at(10, 1, again);
    at(10, 2, note);
    event2_drain();
    assert((trace == Trace{1, 2}));
    assert(pending() == Trace{1});
    dispatch(5);
    assert((trace == Trace{1, 2, 1}));
    assert(pending() == Trace{1});

    reset();
    at(10, 1, replace);
    at(10, 2, victim);
    event2_drain();
    assert(trace == Trace{1});
    assert(pending() == Trace{3});
}
""")

    def test_misc_dispatch_ignores_inactive_events(self):
        self._run_event2(r"""
int calls[4];
void callback(uae_u32 n) { ++calls[n]; }
void reschedule(uae_u32 n) {
    ++calls[n];
    eventtab2[1] = {true, now + 5, 1, callback};
}
int main() {
    reset();
    event2max = 4;
    now = 42;
    for (int i = 0; i < 4; ++i) eventtab2[i] = {false, now, uae_u32(i), callback};
    eventtab2[1].active = true;
    MISC_handler();
    assert(calls[0] == 0 && calls[1] == 1 && calls[2] == 0 && calls[3] == 0);
    MISC_handler();
    assert(calls[1] == 1);
    eventtab2[1] = {true, now, 1, reschedule};
    events_schedule_misc();
    MISC_handler();
    assert(calls[1] == 2 && eventtab2[1].active);
    assert(eventtab[ev_misc].active && eventtab[ev_misc].evtime == now + 5);
    now += 5;
    MISC_handler();
    assert(calls[1] == 3 && !eventtab2[1].active);
}
""")

    def test_mmu030_movem_postincrement_load_restarts_after_prefetch_fault(self):
        # In prefetch mode a fault on the prefetch that ends the instruction
        # restarts it from scratch, so An must not have advanced yet.
        handlers = "\n".join(
            function(source(f"src/cpuemu_{variant}.cpp"),
                     f"{result} REGPARAM2 op_{opcode}_{variant}_ff(uae_u32 opcode)")
            for variant, result in (("34", "uae_u32"), ("35", "void"))
            for opcode in ("4c98", "4cd8"))
        run_cpp(r"""
#define REGPARAM2
#define CYCLE_UNIT 512
#define MMU030_STATEFLAG1_MOVEM1 1
#define MMU030_STATEFLAG1_MOVEM2 2
#define m68k_areg(r, n) ((r).a[n])
#define m68k_dreg(r, n) ((r).d[n])
struct { uae_u32 d[8], a[8], irc; } regs;
int movem_index1[256], movem_next[256];
uae_u16 mmu030_state[2];
uae_u32 mmu030_data_buffer_out;
bool prefetch_faults;
struct PrefetchFault {};
uae_u16 get_iword_mmu030c_state(int) { return 0x0301; } // D0/A0/A1, including the base
uae_u32 get_iword_mmu030c_opcode_state(int) {
    if (prefetch_faults)
        throw PrefetchFault();
    return 0x4e71;
}
uaecptr state_store_mmu030(uaecptr a) { return a; }
uae_u32 get_word_mmu030c(uaecptr) { return 1; }
uae_u32 get_long_mmu030c(uaecptr) { return 1; }
void m68k_incpci(int) {}
""" + handlers + r"""
template <typename Handler> void check(Handler handler, uae_u32 size) {
    regs = {};
    regs.a[1] = 0x1000;
    for (bool fault : {true, false}) {
        mmu030_state[0] = mmu030_state[1] = 0;
        prefetch_faults = fault;
        try {
            handler(0x4cd9); // (A1)+
            assert(!fault);
        } catch (const PrefetchFault &) {
            assert(fault);
        }
        assert(regs.d[0] == 1 && regs.a[0] == 1);
        assert(regs.a[1] == (fault ? 0x1000u : 0x1000u + 3 * size));
    }
}
int main() {
    for (int i = 1; i < 256; i++) {
        int bit = 0;
        while (!(i & (1 << bit)))
            bit++;
        movem_index1[i] = bit;
        movem_next[i] = i & ~(1 << bit);
    }
    check(op_4c98_34_ff, 2);
    check(op_4cd8_34_ff, 4);
    check(op_4c98_35_ff, 2);
    check(op_4cd8_35_ff, 4);
}
""")

    def test_mmu_atc_page_offsets_and_function_codes(self):
        text = source("src/cpummu30.cpp")
        run_cpp(r"""
constexpr int ATC030_NUM_ENTRIES = 4, TT_OK_MATCH = 1;
constexpr int MMUSR_INVALID = 1, MMUSR_TRANSP_ACCESS = 2, MMUSR_BUS_ERROR = 4;
constexpr int MMUSR_WRITE_PROTECTED = 8, MMUSR_MODIFIED = 16;
struct ATC {
    struct { uae_u32 addr, fc; bool valid; } logical;
    struct { bool bus_error, write_protect, modified; } physical;
};
struct {
    int status;
    struct { struct { uae_u32 imask; } page; } translation;
    ATC atc[ATC030_NUM_ENTRIES];
} mmu030;
int searches;
void mmu030_flush_cache(uae_u32) {}
int mmu030_match_ttr(uaecptr, uae_u32, bool) { return 0; }
bool mmu_op30_invea(uae_u32) { return false; }
bool mmu_op30_helper_get_fc(uae_u16 next, uae_u32 *fc) { *fc = next & 7; return true; }
void mmu030_table_search(uaecptr, uae_u32 fc, bool, int) {
    ++searches;
    assert(!mmu030.atc[0].logical.valid);
    assert(mmu030.atc[1].logical.valid && mmu030.atc[1].logical.fc != fc);
}
""" + function(text, "static void mmu030_flush_atc_page_fc(") + "\n" +
                function(text, "static bool mmu_op30_pload (") + "\n" +
                function(text, "static void mmu030_ptest_atc_search(") + r"""
int main() {
    for (uae_u32 size : {256u, 4096u, 32768u}) {
        mmu030.translation.page.imask = ~(size - 1);
        mmu030.atc[0] = {{0x10000, 1, true}, {false, true, true}};
        mmu030.atc[1] = {{0x10000, 5, true}, {false, false, false}};
        for (uae_u32 offset : {0u, 1u, size - 1}) {
            mmu030_ptest_atc_search(0x10000 + offset, 1, false);
            assert(mmu030.status == (MMUSR_WRITE_PROTECTED | MMUSR_MODIFIED));
        }
        mmu030_ptest_atc_search(0x10000, 2, false);
        assert(mmu030.status == MMUSR_INVALID);
        assert(!mmu_op30_pload(0, 0, 1, 0x10001));
        assert(!mmu030.atc[0].logical.valid && mmu030.atc[1].logical.valid);
    }
    assert(searches == 3);
}
""")

    def test_mmu030_locked_access_routes_and_cache_checks(self):
        text = source("src/cpummu30.cpp")
        accessors = "\n".join(function(text, signature) for signature in (
            "void mmu030_put_long(", "void mmu030_put_word(", "void mmu030_put_byte(",
            "uae_u32 mmu030_get_long(", "uae_u16 mmu030_get_word(", "uae_u8 mmu030_get_byte(",
            "uae_u8 uae_mmu030_check_fc("))
        run_cpp(r"""
constexpr int sz_byte = 0, sz_word = 1, sz_long = 2;
constexpr int MMU030_SSW_SIZE_B = 1, MMU030_SSW_SIZE_W = 2, MMU030_SSW_SIZE_L = 4;
constexpr int MMU030_SSW_RM = 16, CACHE_ENABLE_ALL = 0;
int mmu030_cache_state, generic_calls, atc_calls, last_size, last_flags;
bool islrmw030, tt_enabled = true, atc_present = true, last_write;
struct { bool enabled = true; } mmu030;
struct { uae_u32 fc030 = 5; } regs;
uae_u8 ce_cachable[65536];
int mmu030_size[] = {1, 2, 4};
uae_u32 last_address;
int hardware_bus_error, fault_calls, fault_flags;
uae_u32 fault_address, fault_fc;
bool fault_read;
void mmu030_page_fault(uaecptr addr, bool read, int flags, uae_u32 fc) {
    ++fault_calls; fault_address = addr; fault_read = read; fault_flags = flags; fault_fc = fc;
    hardware_bus_error = 0;
}
int mmu030_match_ttr_access(uaecptr, uae_u32, bool) { return 1; }
int mmu030_match_lrmw_ttr_access(uaecptr, uae_u32) { return 0; }
int mmu030_logical_is_in_atc(uaecptr, uae_u32, bool write) {
    ++atc_calls; last_write = write; return atc_present ? 0 : -1;
}
void mmu030_table_search(uaecptr, uae_u32, bool write, int) {
    last_write = write; atc_present = true;
}
uae_u32 mmu030_get_atc_generic(uaecptr addr, int, uae_u32, int flags, bool write) {
    assert(write && (flags & MMU030_SSW_RM));
    return 0x20000 | (addr & 65535);
}
uae_u32 mmu030_get_atc(uaecptr addr, int, uae_u32, int) { return addr + 65536; }
uae_u32 mmu030_put_atc(uaecptr addr, int, uae_u32, int) { return addr + 65536; }
void cacheablecheck(uaecptr) {}
void mmu030_put_generic(uaecptr addr, uae_u32, uae_u32, int size, int flags) {
    ++generic_calls; last_size = size; last_flags = flags; last_address = addr;
}
uae_u32 mmu030_get_generic(uaecptr addr, uae_u32, int size, int flags) {
    ++generic_calls; last_size = size; last_flags = flags; last_address = addr;
    return 0x42;
}
void x_phys_put_long(uaecptr addr, uae_u32) { last_address = addr; }
void x_phys_put_word(uaecptr addr, uae_u16) { last_address = addr; }
void x_phys_put_byte(uaecptr addr, uae_u8) { last_address = addr; }
uae_u32 x_phys_get_long(uaecptr addr) { last_address = addr; return 0x24; }
uae_u16 x_phys_get_word(uaecptr addr) { last_address = addr; return 0x24; }
uae_u8 x_phys_get_byte(uaecptr addr) { last_address = addr; return 0x24; }
""" + accessors + r"""
int main() {
    for (bool locked : {false, true}) {
        islrmw030 = locked;
        generic_calls = 0;
        mmu030_put_byte(0x10010, 1, 5);
        assert(last_address == 0x10010 && (!locked || (last_size == 0 && (last_flags & 16))));
        mmu030_put_word(0x10010, 1, 5);
        assert(!locked || (last_size == 1 && (last_flags & 16)));
        mmu030_put_long(0x10010, 1, 5);
        assert(!locked || (last_size == 2 && (last_flags & 16)));
        assert(mmu030_get_byte(0x10010, 5) == (locked ? 0x42 : 0x24));
        assert(mmu030_get_word(0x10010, 5) == (locked ? 0x42 : 0x24));
        assert(mmu030_get_long(0x10010, 5) == (locked ? 0x42 : 0x24));
        assert(generic_calls == (locked ? 6 : 0));
    }
    ce_cachable[1] = 3;
    ce_cachable[2] = 7;
    for (bool cached : {false, true}) for (bool write : {false, true}) {
        islrmw030 = true;
        atc_present = cached;
        assert(uae_mmu030_check_fc(0x10010, write, sz_long) == 7);
        assert(last_write);
    }
    islrmw030 = false;
    assert(uae_mmu030_check_fc(0x10010, false, sz_byte) == 3);
    // A bus error on the translated address reports the logical one.
    tt_enabled = false;
    atc_present = true;
    for (int size = 0; size < 3; ++size) {
        hardware_bus_error = 1;
        fault_calls = 0;
        if (size == 0) mmu030_get_byte(0x10010, 5);
        if (size == 1) mmu030_get_word(0x10010, 5);
        if (size == 2) mmu030_get_long(0x10010, 5);
        assert(last_address == 0x20010);
        assert(fault_calls == 1 && fault_address == 0x10010 && fault_read && fault_fc == 5);
        assert(fault_flags == (1 << size) && !hardware_bus_error);
        hardware_bus_error = 1;
        fault_calls = 0;
        if (size == 0) mmu030_put_byte(0x10010, 1, 5);
        if (size == 1) mmu030_put_word(0x10010, 1, 5);
        if (size == 2) mmu030_put_long(0x10010, 1, 5);
        assert(last_address == 0x20010);
        assert(fault_calls == 1 && fault_address == 0x10010 && !fault_read && fault_fc == 5);
        assert(fault_flags == (1 << size) && !hardware_bus_error);
    }
    fault_calls = 0;
    mmu030_get_long(0x10010, 5);
    mmu030_put_long(0x10010, 1, 5);
    assert(!fault_calls);
}
""")


if __name__ == "__main__":
    unittest.main()
