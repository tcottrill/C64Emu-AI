#include "gl_view.h"
#include "sys_log.h"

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

// Program B: a C64 on a composite monitor. All work is in source-pixel space, so
// the look is the same at any window size.
//   1. Nine horizontal taps of the LINEAR-filtered texture.
//   2. Each tap goes to YIQ on the gamma-encoded values: the bandwidth limit of a
//      composite signal acts on the electrical signal, not on linear light.
//   3. Luma (Y) is blurred slightly, chroma (I,Q) much more, and the chroma
//      window is centred uChromaShift pixels to the left, so colour lags to the
//      right of the edge that produced it (the colour fringing).
//   4. Back to RGB, clamped.
//   5. Optional scanline ripple, applied in linear light, one cycle per source row.
const char* const tv_source = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uTex;
uniform vec2  uSourceSize;
uniform float uLumaBlur;     // Gaussian sigma, source pixels
uniform float uChromaBlur;   // Gaussian sigma, source pixels
uniform float uChromaShift;  // source pixels; chroma is taken from this far left
uniform float uScanline;     // strength 0..1, 0 = off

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

void main() {
    float ls = max(uLumaBlur, 0.05);
    float cs = max(uChromaBlur, 0.05);
    float y = 0.0, ysum = 0.0;
    vec2  iq = vec2(0.0);
    float csum = 0.0;
    for (int n = -4; n <= 4; ++n) {
        float i = float(n);
        vec3 yiq = RGB_TO_YIQ * texture(uTex, vUV + vec2(i, 0.0) / uSourceSize).rgb;
        float wy = exp(-0.5 * i * i / (ls * ls));
        float d  = i + uChromaShift;
        float wc = exp(-0.5 * d * d / (cs * cs));
        y    += wy * yiq.x;  ysum += wy;
        iq   += wc * yiq.yz; csum += wc;
    }
    vec3 rgb = clamp(YIQ_TO_RGB * vec3(y / ysum, iq / csum), 0.0, 1.0);

    if (uScanline > 0.0) {
        rgb = pow(rgb, vec3(2.2));
        rgb *= 1.0 - uScanline * (0.5 - 0.5 * cos(6.2831853 * vUV.y * uSourceSize.y));
        rgb = pow(rgb, vec3(1.0 / 2.2));
    }
    fragColor = vec4(rgb, 1.0);
})";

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
        tv_luma_ = glGetUniformLocation(tv_program_, "uLumaBlur");
        tv_chroma_ = glGetUniformLocation(tv_program_, "uChromaBlur");
        tv_shift_ = glGetUniformLocation(tv_program_, "uChromaShift");
        tv_scanline_ = glGetUniformLocation(tv_program_, "uScanline");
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
        glUniform1f(tv_luma_, 0.8f);
        glUniform1f(tv_chroma_, 2.2f);
        glUniform1f(tv_shift_, 1.0f);
        glUniform1f(tv_scanline_, 0.0f);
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
