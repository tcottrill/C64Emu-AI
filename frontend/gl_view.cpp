#include "gl_view.h"
#include "sys_log.h"
#include <algorithm>

namespace frontend {
namespace {

// One quad over the whole viewport. The texture's row 0 is the top row of the
// picture, while GL's V axis starts at the bottom, so V is flipped once here.
const char* const vertex_source = R"(
#version 330 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUV;
out vec2 vUV;
void main() {
    vUV = vec2(aUV.x, 1.0 - aUV.y);
    gl_Position = vec4(aPos, 0.0, 1.0);
})";

// Program A: Smooth, Sharp and Crisp. Smooth and Sharp differ only in the
// texture filter the caller selects (LINEAR or NEAREST), so they share the
// plain sample. Crisp ("sharp bilinear") remaps the coordinate so that each C64
// pixel is a flat block and only a one-screen-pixel band at its edge is blended:
//   scale  = whole-number enlargement that fits the output
//   region = half-width of the flat part of a texel, in texel units
// Inside the flat part the sample stays at the texel centre; across the edge the
// coordinate ramps over exactly one output pixel (1/scale of a texel).
const char* const scale_source = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uTex;
uniform vec2 uSourceSize;
uniform vec2 uOutputSize;
uniform int  uCrisp;
void main() {
    vec2 uv = vUV;
    if (uCrisp != 0) {
        vec2 texel  = vUV * uSourceSize;
        vec2 scale  = max(floor(uOutputSize / uSourceSize), vec2(1.0));
        vec2 i      = floor(texel);
        vec2 f      = fract(texel);
        vec2 region = 0.5 - 0.5 / scale;
        vec2 center = f - 0.5;
        uv = (i + (center - clamp(center, -region, region)) * scale + 0.5) / uSourceSize;
    }
    fragColor = vec4(texture(uTex, uv).rgb, 1.0);
})";

// Program B: a C64 on a composite TV, from a good monitor down to a worn-out set
// with a bad aerial. All work is in source-pixel space, so the look is the same
// at any window size. Every fault is a uniform (see tv_knobs); at the defaults
// only the filter stage is active. In order:
//   a. Line wobble: each source row is shifted sideways by a random amount that
//      changes 60 times a second.
//   b. Horizontal filter: 17 taps of the LINEAR-filtered texture, each to YIQ on
//      the gamma-encoded values (the bandwidth limit of a composite signal acts on
//      the electrical signal, not on linear light). Luma (Y) is blurred slightly,
//      chroma (I,Q) much more, and the chroma window is centred uChromaShift pixels
//      to the left, so colour lags to the right of the edge that produced it.
//      A wider luma blur is gathered in the same loop for stage d.
//   c. Vertical softness: the rows above and below are blended in (only when used).
//   d. Edge ringing: luma minus a wider blur of itself, added back, like a peaking
//      filter; it overshoots at edges.
//   e. Ghosting: a weaker copy of the picture from uGhostDistance pixels to the
//      left, so the echo appears to the right.
//   f. Tint and colour: (I,Q) rotated by the hue and scaled by the saturation.
//   g. Back to RGB, then contrast and brightness.
//   h. Snow: noise per output pixel, different every frame.
//   i. Hum bars: a wide dark band drifting up the picture.
//   j. Scanline ripple, applied in linear light, one cycle per source row.
//   k. Corner darkening.
//   l. Clamp.
const char* const tv_source = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uTex;
uniform vec2  uSourceSize;
uniform float uTime;           // seconds, wrapped by the caller
uniform float uLumaBlur;       // Gaussian sigma, source pixels
uniform float uChromaBlur;     // Gaussian sigma, source pixels
uniform float uChromaShift;    // source pixels; chroma is taken from this far left
uniform float uVerticalBlur;   // Gaussian sigma across rows, source pixels; 0 = off
uniform float uRinging;        // 0..1 peaking amount
uniform float uSaturation;     // 1 = unchanged
uniform float uHue;            // degrees
uniform float uBrightness;     // added after contrast
uniform float uContrast;       // 1 = unchanged
uniform float uScanline;       // strength 0..1, 0 = off
uniform float uGhost;          // 0..1, 0 = off
uniform float uGhostDistance;  // source pixels
uniform float uNoise;          // snow amplitude
uniform float uJitter;         // line wobble, source pixels
uniform float uHum;            // hum bar depth
uniform float uVignette;       // corner darkening

// NTSC YIQ transform. GLSL matrices are written column by column: each column
// is what one input channel contributes to the three outputs.
const mat3 RGB_TO_YIQ = mat3(
    0.299,  0.596,  0.211,
    0.587, -0.274, -0.523,
    0.114, -0.322,  0.312);
const mat3 YIQ_TO_RGB = mat3(
    1.0,    1.0,    1.0,
    0.956, -0.272, -1.106,
    0.621, -0.647,  1.703);

// A cheap hash of two numbers into 0..1.
float hash(vec2 p, float t) {
    return fract(sin(dot(p, vec2(12.9898, 78.233)) + t * 17.131) * 43758.5453);
}

// Stage b for the row at uv: Y and (I,Q) in yiq, and the wide luma for stage d.
void filter_row(vec2 uv, out vec3 yiq_out, out float wide_out) {
    float ls = max(uLumaBlur, 0.05);
    float cs = max(uChromaBlur, 0.05);
    float ws = ls * 2.5;
    float y = 0.0, ysum = 0.0, yw = 0.0, wsum = 0.0;
    vec2  iq = vec2(0.0);
    float csum = 0.0;
    for (int n = -8; n <= 8; ++n) {
        float i = float(n);
        vec3 yiq = RGB_TO_YIQ * texture(uTex, uv + vec2(i, 0.0) / uSourceSize).rgb;
        float wy = exp(-0.5 * i * i / (ls * ls));
        float d  = i + uChromaShift;
        float wc = exp(-0.5 * d * d / (cs * cs));
        float ww = exp(-0.5 * i * i / (ws * ws));
        y    += wy * yiq.x;  ysum += wy;
        iq   += wc * yiq.yz; csum += wc;
        yw   += ww * yiq.x;  wsum += ww;
    }
    yiq_out = vec3(y / ysum, iq / csum);
    wide_out = yw / wsum;
}

void main() {
    // a. Line wobble.
    float row = floor(vUV.y * uSourceSize.y);
    float wobble = uJitter * (hash(vec2(row, 0.0), floor(uTime * 60.0)) - 0.5) * 2.0;
    vec2 uv = vUV + vec2(wobble, 0.0) / uSourceSize;

    // b, c. Horizontal filter, at three rows when vertical softness is on.
    vec3 yiq;
    float wide;
    if (uVerticalBlur > 0.01) {
        float vs = max(uVerticalBlur, 0.05);
        vec3 acc = vec3(0.0);
        float accw = 0.0, vsum = 0.0;
        for (int j = -1; j <= 1; ++j) {
            float wv = exp(-0.5 * float(j * j) / (vs * vs));
            vec3 r; float rw;
            filter_row(uv + vec2(0.0, float(j)) / uSourceSize, r, rw);
            acc += wv * r;  accw += wv * rw;  vsum += wv;
        }
        yiq = acc / vsum;  wide = accw / vsum;
    } else {
        filter_row(uv, yiq, wide);
    }

    // d. Edge ringing.
    yiq.x += uRinging * (yiq.x - wide);

    // e. Ghosting: the picture from the left, added to the right.
    if (uGhost > 0.0)
        yiq += uGhost * 0.5 * (RGB_TO_YIQ * texture(uTex, uv - vec2(uGhostDistance, 0.0) / uSourceSize).rgb);

    // f. Tint and colour.
    float h = radians(uHue);
    float hc = cos(h), hs = sin(h);
    yiq.yz = uSaturation * vec2(hc * yiq.y - hs * yiq.z, hs * yiq.y + hc * yiq.z);

    // g. Back to RGB, contrast and brightness.
    vec3 rgb = YIQ_TO_RGB * yiq;
    rgb = (rgb - 0.5) * uContrast + 0.5 + uBrightness;

    // h. Snow: the same value on all three channels, new every frame.
    rgb += uNoise * (hash(gl_FragCoord.xy, uTime) - 0.5) * 2.0;

    // i. Hum bars.
    rgb *= 1.0 - uHum * (0.5 + 0.5 * sin(6.2831853 * (vUV.y * 1.3 - uTime * 0.7)));

    // j. Scanlines, in linear light.
    rgb = clamp(rgb, 0.0, 1.0);
    if (uScanline > 0.0) {
        rgb = pow(rgb, vec3(2.2));
        rgb *= 1.0 - uScanline * (0.5 - 0.5 * cos(6.2831853 * vUV.y * uSourceSize.y));
        rgb = pow(rgb, vec3(1.0 / 2.2));
    }

    // k. Corner darkening.
    vec2 c = vUV - 0.5;
    rgb *= max(1.0 - uVignette * dot(c, c) * 1.6, 0.0);

    // l.
    fragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
})";

// The TV knobs, in the order of the dialog. The save name is used in the settings
// (prefixed "tv_"); the uniform names below are parallel to this table.
const GlView::TvKnob tv_knobs[] = {
    {"luma_blur",      "Sharpness loss (luma blur)",  0.f,   4.f,   0.05f, 0.8f},
    {"chroma_blur",    "Colour smear (chroma blur)",  0.f,   8.f,   0.1f,  2.2f},
    {"chroma_shift",   "Colour lag",                 -4.f,   4.f,   0.1f,  1.0f},
    {"vertical_blur",  "Vertical softness",           0.f,   2.f,   0.05f, 0.0f},
    {"ringing",        "Edge ringing",                0.f,   1.f,   0.02f, 0.0f},
    {"saturation",     "Colour",                      0.f,   2.f,   0.02f, 1.0f},
    {"hue",            "Tint (degrees)",            -45.f,  45.f,   1.0f,  0.0f},
    {"brightness",     "Brightness",                 -0.3f,  0.3f,  0.01f, 0.0f},
    {"contrast",       "Contrast",                    0.5f,  2.f,   0.02f, 1.0f},
    {"scanlines",      "Scanlines",                   0.f,   1.f,   0.02f, 0.0f},
    {"ghost",          "Ghosting strength",           0.f,   1.f,   0.02f, 0.0f},
    {"ghost_distance", "Ghosting distance",           0.f,  32.f,   0.5f,  8.0f},
    {"noise",          "Snow",                        0.f,   0.5f,  0.01f, 0.0f},
    {"jitter",         "Line wobble",                 0.f,   3.f,   0.05f, 0.0f},
    {"hum",            "Hum bars",                    0.f,   0.5f,  0.01f, 0.0f},
    {"vignette",       "Corner darkening",            0.f,   1.f,   0.02f, 0.0f},
};
const char* const tv_uniform_names[] = {
    "uLumaBlur", "uChromaBlur", "uChromaShift", "uVerticalBlur", "uRinging", "uSaturation",
    "uHue", "uBrightness", "uContrast", "uScanline", "uGhost", "uGhostDistance",
    "uNoise", "uJitter", "uHum", "uVignette",
};
static_assert(sizeof(tv_knobs) / sizeof(tv_knobs[0]) == GlView::tv_knob_count, "one knob per TV value");
static_assert(sizeof(tv_uniform_names) / sizeof(tv_uniform_names[0]) == GlView::tv_knob_count, "one uniform per TV value");

// Named value sets, in the knob order above.
struct TvPreset { const char* name; float values[GlView::tv_knob_count]; };
const TvPreset tv_presets[GlView::tv_preset_count] = {
    {"Good monitor", {0.8f, 2.2f, 1.0f, 0.0f, 0.0f, 1.0f, 0.f, 0.0f, 1.0f, 0.0f, 0.0f, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"Family TV",    {1.3f, 3.4f, 1.8f, 0.4f, 0.12f, 1.0f, 0.f, 0.0f, 1.0f, 0.25f, 0.0f, 8.0f, 0.03f, 0.0f, 0.0f, 0.15f}},
    {"Worn out",     {1.2f, 4.5f, 2.2f, 0.5f, 0.25f, 0.85f, 5.f, 0.03f, 1.0f, 0.30f, 0.20f, 10.0f, 0.07f, 0.4f, 0.12f, 0.5f}},
};

GLuint compile(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        GLsizei n = 0;
        glGetShaderInfoLog(shader, sizeof(log), &n, log);
        LOG_ERROR("Shader compile error: %.*s", int(n), log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint link(GLuint vertex, GLuint fragment) {
    if (!vertex || !fragment) return 0;
    GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        GLsizei n = 0;
        glGetProgramInfoLog(program, sizeof(log), &n, log);
        LOG_ERROR("Program link error: %.*s", int(n), log);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

// Compiles and links one fragment shader against the shared vertex shader.
GLuint build(const char* fragment_source) {
    GLuint vs = compile(GL_VERTEX_SHADER, vertex_source);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragment_source);
    GLuint program = link(vs, fs);
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    return program;
}

}

GlView::GlView() {
    for (int i = 0; i < tv_knob_count; ++i) { tv_values_[i] = tv_knobs[i].initial; tv_locations_[i] = -1; }
}

const GlView::TvKnob& GlView::tv_knob(int index) { return tv_knobs[std::clamp(index, 0, tv_knob_count - 1)]; }
float GlView::tv_value(int index) const { return tv_values_[std::clamp(index, 0, tv_knob_count - 1)]; }
void GlView::set_tv_value(int index, float value) {
    if (index < 0 || index >= tv_knob_count) return;
    tv_values_[index] = std::clamp(value, tv_knobs[index].low, tv_knobs[index].high);
}
void GlView::reset_tv_values() { apply_tv_preset(0); }
const char* GlView::tv_preset_name(int index) { return tv_presets[std::clamp(index, 0, tv_preset_count - 1)].name; }
void GlView::apply_tv_preset(int index) {
    if (index < 0 || index >= tv_preset_count) return;
    for (int i = 0; i < tv_knob_count; ++i) set_tv_value(i, tv_presets[index].values[i]);
}

int GlView::matching_tv_preset() const {
    for (int p = 0; p < tv_preset_count; ++p) {
        bool same = true;
        for (int i = 0; i < tv_knob_count; ++i)
            same = same && tv_values_[i] == std::clamp(tv_presets[p].values[i], tv_knobs[i].low, tv_knobs[i].high);
        if (same) return p;
    }
    return -1;
}

bool GlView::init(std::string* error) {
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK || !GLEW_VERSION_3_3)
        return fail("The C64 picture needs OpenGL 3.3, which this display driver does not provide.");
    // GLEW probes a deprecated enum on some core-profile drivers.
    while (glGetError() != GL_NO_ERROR) {}

    // Quad covering the whole viewport: position (x,y), texture coordinate (u,v).
    const float quad[] = {
        -1.f, -1.f, 0.f, 0.f,
         1.f, -1.f, 1.f, 0.f,
         1.f,  1.f, 1.f, 1.f,
        -1.f, -1.f, 0.f, 0.f,
         1.f,  1.f, 1.f, 1.f,
        -1.f,  1.f, 0.f, 1.f };
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glBindVertexArray(0);

    scale_program_ = build(scale_source);
    tv_program_ = build(tv_source);
    if (!scale_program_) {
        shutdown();
        return fail("The C64 picture shader could not be built. Check the display driver; details are in c64Emu.log.");
    }
    glUseProgram(scale_program_);
    glUniform1i(glGetUniformLocation(scale_program_, "uTex"), 0);
    scale_source_ = glGetUniformLocation(scale_program_, "uSourceSize");
    scale_output_ = glGetUniformLocation(scale_program_, "uOutputSize");
    scale_crisp_ = glGetUniformLocation(scale_program_, "uCrisp");
    if (tv_program_) {
        glUseProgram(tv_program_);
        glUniform1i(glGetUniformLocation(tv_program_, "uTex"), 0);
        tv_source_ = glGetUniformLocation(tv_program_, "uSourceSize");
        tv_time_ = glGetUniformLocation(tv_program_, "uTime");
        for (int i = 0; i < tv_knob_count; ++i) tv_locations_[i] = glGetUniformLocation(tv_program_, tv_uniform_names[i]);
    } else {
        LOG_ERROR("The TV screen type is unavailable; it will draw as Smooth.");
    }
    glUseProgram(0);

    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    filter_ = GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    width_ = height_ = 0;
    return true;
}

void GlView::set_filter(GLint filter) {
    if (filter == filter_) return;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    filter_ = filter;
}

void GlView::upload(const uint32_t* pixels, int width, int height) {
    if (!pixels || width <= 0 || height <= 0 || !texture_) return;
    glBindTexture(GL_TEXTURE_2D, texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // 0xAARRGGBB read as little-endian bytes is B,G,R,A: GL_BGRA.
    if (width != width_ || height != height_) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
        width_ = width;
        height_ = height;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
    }
}

void GlView::draw(ScreenType type, int viewport_width, int viewport_height) {
    if (!texture_ || width_ <= 0 || height_ <= 0) return;
    if (type == ScreenType::Tv && !tv_program_) type = ScreenType::Smooth;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glBindVertexArray(vao_);
    if (type == ScreenType::Tv) {
        set_filter(GL_LINEAR);
        glUseProgram(tv_program_);
        glUniform2f(tv_source_, float(width_), float(height_));
        glUniform1f(tv_time_, time_);
        for (int i = 0; i < tv_knob_count; ++i) glUniform1f(tv_locations_[i], tv_values_[i]);
    } else {
        set_filter(type == ScreenType::Sharp ? GL_NEAREST : GL_LINEAR);
        glUseProgram(scale_program_);
        glUniform2f(scale_source_, float(width_), float(height_));
        glUniform2f(scale_output_, float(viewport_width), float(viewport_height));
        glUniform1i(scale_crisp_, type == ScreenType::Crisp ? 1 : 0);
    }
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);
}

void GlView::shutdown() {
    if (texture_) glDeleteTextures(1, &texture_);
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (scale_program_) glDeleteProgram(scale_program_);
    if (tv_program_) glDeleteProgram(tv_program_);
    texture_ = vbo_ = vao_ = scale_program_ = tv_program_ = 0;
    width_ = height_ = 0;
}

}
