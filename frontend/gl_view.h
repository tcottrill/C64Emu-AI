#pragma once
// The C64 picture as an OpenGL 3.3 texture drawn on one quad through a shader.
// GlView owns only GL objects; the window and its context belong to the caller,
// which makes the context current before every call here.
#include "host/gl/aae_gl.h"   // must come before any other GL header (glgen loader, tools/glgen)
#include <cstdint>
#include <string>

namespace frontend {

// Settings > Screen Type, in menu order.
enum class ScreenType { Smooth, Sharp, Crisp, Tv };

class GlView {
public:
    // The TV screen type's faults and settings. One table (gl_view.cpp) defines every knob;
    // tv_knob_count is the only place the number appears. Blur, shift, distance and jitter
    // are in C64 (source) pixels.
    static constexpr int tv_knob_count = 16;
    struct TvKnob { const char* name; const char* label; float low, high, step, initial; };
    static const TvKnob& tv_knob(int index);
    // These only store numbers: they work before init() and need no GL context.
    float tv_value(int index) const;
    void set_tv_value(int index, float value);     // clamped to the knob's range
    void reset_tv_values();
    // Seconds, kept small by the caller; animates snow, line wobble and hum bars.
    void set_time(float seconds) { time_ = seconds; }
    // Named value sets: "Good monitor" (the defaults), "Family TV", "Worn out".
    static constexpr int tv_preset_count = 3;
    static const char* tv_preset_name(int index);
    void apply_tv_preset(int index);
    int matching_tv_preset() const;     // the preset the current values equal exactly, or -1

    GlView();
    // Loads the GL functions and builds the quad and shaders. Needs a current
    // OpenGL 3.3 context. On failure returns false with a message for the user.
    bool init(std::string* error);
    // False when the TV shader could not be built; ScreenType::Tv then draws as Smooth.
    bool tv_available() const { return tv_program_ != 0; }
    // Pixels are 0xAARRGGBB, top row first, tightly packed.
    void upload(const uint32_t* pixels, int width, int height);
    // Draws into the viewport the caller has set (no clear, no glViewport).
    void draw(ScreenType type, int viewport_width, int viewport_height);
    void shutdown();

private:
    void set_filter(GLint filter);
    GLuint texture_ = 0, vao_ = 0, vbo_ = 0;
    GLuint scale_program_ = 0, tv_program_ = 0;
    GLint scale_source_ = -1, scale_output_ = -1, scale_crisp_ = -1;
    GLint tv_source_ = -1, tv_time_ = -1;
    GLint tv_locations_[tv_knob_count];     // one uniform per knob, same order as the knob table
    float tv_values_[tv_knob_count];
    float time_ = 0.0f;
    int width_ = 0, height_ = 0;
    GLint filter_ = 0;
};

}
