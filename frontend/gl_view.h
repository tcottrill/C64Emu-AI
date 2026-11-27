#pragma once
// The C64 picture as an OpenGL 3.3 texture drawn on one quad through a shader.
// GlView owns only GL objects; the window and its context belong to the caller,
// which makes the context current before every call here.
#include "glew.h"      // must come before any other GL header
#include <cstdint>
#include <string>

namespace frontend {

// Settings > Screen Type, in menu order.
enum class ScreenType { Smooth, Sharp, Crisp, Tv };

class GlView {
public:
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
    GLint tv_source_ = -1, tv_luma_ = -1, tv_chroma_ = -1, tv_shift_ = -1, tv_scanline_ = -1;
    int width_ = 0, height_ = 0;
    GLint filter_ = 0;
};

}
