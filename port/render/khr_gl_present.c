/* The finished picture on the screen with GL ES 2 (khr_render3d.h): uploaded as a texture and drawn
 * as one quad, scaled to fit the drawable with its aspect kept (nearest texels). Our own code. */
#include "khr_render3d.h"

#include <GLES2/gl2.h>
#include <stdio.h>

static const char *vs_source = "attribute vec2 a_pos;\n"
                               "varying vec2 v_uv;\n"
                               "void main() {\n"
                               "    v_uv = vec2(a_pos.x * 0.5 + 0.5, 0.5 - a_pos.y * 0.5);\n"
                               "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
                               "}\n";
/* the pixels are 0x00RRGGBB words: bytes B, G, R in memory */
static const char *fs_source = "precision mediump float;\n"
                               "uniform sampler2D u_tex;\n"
                               "varying vec2 v_uv;\n"
                               "void main() { gl_FragColor = vec4(texture2D(u_tex, v_uv).bgr, 1.0); }\n";

static int state;
static GLuint program, tex;
static GLint a_pos;
static int tex_w, tex_h;

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok ? s : 0;
}

int khr_gl_present(const unsigned int *pixels, int w, int h, int drawable_w, int drawable_h)
{
    static const float quad[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
    int vw, vh;
    if (state == 0) {
        GLuint vs = shader(GL_VERTEX_SHADER, vs_source), fs = shader(GL_FRAGMENT_SHADER, fs_source);
        GLint ok = 0;
        state = -1;
        if (!vs || !fs)
            return 0;
        program = glCreateProgram();
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glLinkProgram(program);
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
            return 0;
        a_pos = glGetAttribLocation(program, "a_pos");
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        state = 1;
    }
    if (state != 1)
        return 0;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (w != tex_w || h != tex_h) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        tex_w = w;
        tex_h = h;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, drawable_w, drawable_h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    /* the largest size of the picture's aspect that fits */
    if ((long)drawable_w * h > (long)drawable_h * w) {
        vh = drawable_h;
        vw = (int)((long)drawable_h * w / h);
    } else {
        vw = drawable_w;
        vh = (int)((long)drawable_w * h / w);
    }
    glViewport((drawable_w - vw) / 2, (drawable_h - vh) / 2, vw, vh);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "u_tex"), 0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray((GLuint)a_pos);
    glVertexAttribPointer((GLuint)a_pos, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray((GLuint)a_pos);
    return 1;
}
