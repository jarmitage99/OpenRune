#include "render/gl_canvas.h"

#include <glad/gl.h>

#include <algorithm>
#include <cmath>

namespace rune {
    GLCanvas::GLCanvas(UberShader& shaderRef, TextureCache& textureRef)
        : shader(shaderRef)
        , textures(textureRef)
    {
        glGenSamplers(1, &nearestSampler);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glGenSamplers(1, &clampedSampler);
        glSamplerParameteri(clampedSampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
        glSamplerParameteri(clampedSampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(clampedSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(clampedSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    GLCanvas::~GLCanvas()
    {
        glDeleteSamplers(1, &nearestSampler);
        if (imageTexture) {
            glDeleteTextures(1, &imageTexture);
        }
        glDeleteSamplers(1, &clampedSampler);
    }

    void GLCanvas::begin(int w, int h)
    {
        viewWidth = std::max(w, 1);
        viewHeight = std::max(h, 1);
        vertices.clear();
        clipping = false;
    }

    float GLCanvas::width() const
    {
        return static_cast<float>(viewWidth);
    }

    float GLCanvas::height() const
    {
        return static_cast<float>(viewHeight);
    }

    void GLCanvas::flush()
    {
        if (vertices.empty()) {
            return;
        }
        shader.use();
        shader.setViewProj(orthoMatrix(static_cast<float>(viewWidth), static_cast<float>(viewHeight)));
        shader.setPan(0, 0);
        shader.setTint(1, 1, 1, 1);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        if (clipping) {
            glEnable(GL_SCISSOR_TEST);
            glScissor(clipRect[0], viewHeight - clipRect[1] - clipRect[3], clipRect[2], clipRect[3]);
        } else {
            glDisable(GL_SCISSOR_TEST);
        }
        int32_t flags = SHADER_Textured;
        BlendMode mode = BlendMode::Alpha;
        switch (currentStyle) {
        case BlendStyle::Masked:
            flags |= SHADER_AlphaTest;
            mode = BlendMode::Masked;
            break;
        case BlendStyle::Translucent:
            mode = BlendMode::Translucent;
            break;
        case BlendStyle::Highlighted:
            mode = BlendMode::Highlight;
            break;
        case BlendStyle::AlphaBlend:
            mode = BlendMode::Alpha;
            break;
        case BlendStyle::Multiply:
            mode = BlendMode::Multiply;
            break;
        case BlendStyle::Modulated:
            mode = BlendMode::Modulated;
            if (currentMasked) {
                flags |= SHADER_AlphaTest;
            }
            break;
        case BlendStyle::None:
        case BlendStyle::Normal:
            mode = currentMasked ? BlendMode::Masked : (currentTexture == textures.white() ? BlendMode::Alpha : BlendMode::Opaque);
            if (currentMasked) {
                flags |= SHADER_AlphaTest;
            }
            break;
        }
        shader.setFlags(flags);
        shader.setBlend(mode);
        shader.bindTexture(currentTexture);
        uint32_t sampler = currentClamped ? clampedSampler : 0;
        glBindSampler(0, currentSmooth ? sampler : nearestSampler);
        shader.draw(vertices, currentPrimitive);
        glBindSampler(0, 0);
        vertices.clear();
        glDisable(GL_SCISSOR_TEST);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    void GLCanvas::setClip(float x, float y, float w, float h)
    {
        int rect[4] = { static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), static_cast<int>(std::ceil(w)), static_cast<int>(std::ceil(h)) };
        rect[2] = std::max(rect[2], 0);
        rect[3] = std::max(rect[3], 0);
        if (clipping && std::equal(rect, rect + 4, clipRect)) {
            return;
        }
        flush();
        clipping = true;
        std::copy(rect, rect + 4, clipRect);
    }

    void GLCanvas::clearClip()
    {
        if (!clipping) {
            return;
        }
        flush();
        clipping = false;
    }

    void GLCanvas::prepare(uint32_t texture, BlendStyle style, bool masked, bool smooth, bool clamped, uint32_t primitive)
    {
        if (!vertices.empty() && (texture != currentTexture || style != currentStyle || masked != currentMasked || smooth != currentSmooth || clamped != currentClamped || primitive != currentPrimitive)) {
            flush();
        }
        currentTexture = texture;
        currentStyle = style;
        currentMasked = masked;
        currentSmooth = smooth;
        currentClamped = clamped;
        currentPrimitive = primitive;
    }

    void GLCanvas::drawTile(UTexture* texture, float x, float y, float w, float h, float u, float v, float ul, float vl, LinearColor color, BlendStyle style, bool smooth)
    {
        if (style == BlendStyle::None) {
            return;
        }
        uint32_t id = textures.white();
        float texWidth = 1;
        float texHeight = 1;
        bool masked = false;
        UTexture* frame = textures.animated(texture);
        const GLTextureInfo* info = style == BlendStyle::Masked ? textures.getMasked(frame) : textures.get(frame);
        if (info) {
            id = info->id;
            texWidth = static_cast<float>(info->width);
            texHeight = static_cast<float>(info->height);
            masked = info->masked;
        } else if (texture) {
            return;
        }
        bool clamped = u >= 0 && v >= 0 && u + ul <= texWidth && v + vl <= texHeight;
        prepare(id, style, masked, smooth, clamped, GL_TRIANGLES);
        if (style == BlendStyle::Modulated) {
            color = { 1, 1, 1, 1 };
        }
        if (!smooth) {
            float left = std::floor(x + 0.5f);
            float top = std::floor(y + 0.5f);
            w = std::floor(x + w + 0.5f) - left;
            h = std::floor(y + h + 0.5f) - top;
            x = left;
            y = top;
        }
        pushQuad(x, y, w, h, u / texWidth, v / texHeight, (u + ul) / texWidth, (v + vl) / texHeight, color);
    }

    void GLCanvas::pushQuad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, LinearColor color)
    {
        GLVertex corners[4];
        float xs[4] = { x, x + w, x + w, x };
        float ys[4] = { y, y, y + h, y + h };
        float us[4] = { u0, u1, u1, u0 };
        float vs[4] = { v0, v0, v1, v1 };
        for (int i = 0; i < 4; i++) {
            corners[i].x = xs[i];
            corners[i].y = ys[i];
            corners[i].u = us[i];
            corners[i].v = vs[i];
            corners[i].r = color.r;
            corners[i].g = color.g;
            corners[i].b = color.b;
            corners[i].a = color.a;
        }
        const int order[6] = { 0, 1, 2, 0, 2, 3 };
        for (int index : order) {
            vertices.push_back(corners[index]);
        }
    }

    void GLCanvas::drawImage(const uint8_t* rgba, int imageWidth, int imageHeight, float x, float y, float w, float h)
    {
        flush();
        if (!imageTexture) {
            glGenTextures(1, &imageTexture);
        }
        glBindTexture(GL_TEXTURE_2D, imageTexture);
        if (imageSize[0] != imageWidth || imageSize[1] != imageHeight) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, imageWidth, imageHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            imageSize[0] = imageWidth;
            imageSize[1] = imageHeight;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, imageWidth, imageHeight, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        }
        prepare(imageTexture, BlendStyle::Normal, false, true, false, GL_TRIANGLES);
        pushQuad(x, y, w, h, 0, 0, 1, 1, { 1, 1, 1, 1 });
        flush();
    }

    void GLCanvas::drawRect(float x, float y, float w, float h, LinearColor color, BlendStyle style)
    {
        drawTile(nullptr, x, y, w, h, 0, 0, 1, 1, color, style == BlendStyle::Masked ? BlendStyle::Normal : style, false);
    }

    void GLCanvas::drawLine(float x1, float y1, float x2, float y2, LinearColor color)
    {
        prepare(textures.white(), BlendStyle::Normal, false, true, false, GL_LINES);
        GLVertex a;
        a.x = x1 + 0.5f;
        a.y = y1 + 0.5f;
        a.r = color.r;
        a.g = color.g;
        a.b = color.b;
        a.a = color.a;
        GLVertex b = a;
        b.x = x2 + 0.5f;
        b.y = y2 + 0.5f;
        vertices.push_back(a);
        vertices.push_back(b);
    }
}
