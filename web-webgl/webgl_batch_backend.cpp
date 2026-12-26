#if defined(EATS_ENABLE_WEBGL2) && defined(__EMSCRIPTEN__)

#include "eatsbits/ui/batch_renderer_2d.hpp"

#include <GLES3/gl3.h>
#include <emscripten/html5.h>
#include <emscripten/html5_webgl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace eatsbits::ui {

namespace {

constexpr uint32_t kFontAtlasSize = 1024u;
constexpr uint32_t kBgTexSize = 2048u;

GLuint compileShader(GLenum type, const char* src, const char* debugName) {
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        GLint logLen = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(static_cast<size_t>(std::max(1, logLen)), '\0');
        glGetShaderInfoLog(shader, logLen, nullptr, log.data());
        std::cerr << "[WebGL2] Shader compile failed (" << debugName << "):\n" << log << std::endl;
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc, const char* debugName) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc, debugName);
    if (!vs) return 0;
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc, debugName);
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (ok != GL_TRUE) {
        GLint logLen = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(static_cast<size_t>(std::max(1, logLen)), '\0');
        glGetProgramInfoLog(prog, logLen, nullptr, log.data());
        std::cerr << "[WebGL2] Program link failed (" << debugName << "):\n" << log << std::endl;
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

// ============================================================================
// GLSL ES 3.00 Shaders (Focused ThrowDice pipeline: Color, Terminus FontAtlas,
// Analytical SDF rounded rects/shadows, RGBA & Lit Tabletop BgTexture)
// ============================================================================

const char* kMainVertexShader = R"GLSL(#version 300 es
precision highp float;
precision highp int;

layout(std140) uniform Uniforms {
    vec2 uViewport;
    float uGamma;
    float uTime;
    vec3 uLightPos;
    float uLightIntensity;
    vec4 uLightColor;
    vec4 uAmbientLight;
    vec4 uCameraTransform;
};

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in uint aColor;
layout(location = 3) in uint aMode;
layout(location = 4) in vec2 aPad;
layout(location = 5) in vec2 aLocalUV;

out vec2 vUV;
out vec4 vColor;
flat out uint vMode;
out vec2 vLocalPos;
flat out vec2 vHalfSize;
flat out float vRadius;
out vec2 vLocalUV;
out vec2 vWorldPos;

void main() {
    uint c = aColor;
    float r = float(c & 255u) / 255.0;
    float g = float((c >> 8u) & 255u) / 255.0;
    float b = float((c >> 16u) & 255u) / 255.0;
    float a = float((c >> 24u) & 255u) / 255.0;
    vColor = vec4(r, g, b, a);
    vUV = aUV;
    vMode = aMode;
    vLocalPos = aPad;
    vHalfSize = abs(aPad);
    vRadius = aUV.x;
    vLocalUV = aLocalUV;
    vWorldPos = aPos;

    vec2 vp = max(uViewport, vec2(1.0));
    float ndcX = (aPos.x / vp.x) * 2.0 - 1.0;
    float ndcY = 1.0 - (aPos.y / vp.y) * 2.0;
    gl_Position = vec4(ndcX, ndcY, 0.0, 1.0);
}
)GLSL";

const char* kMainFragmentShader = R"GLSL(#version 300 es
precision highp float;
precision highp int;

layout(std140) uniform Uniforms {
    vec2 uViewport;
    float uGamma;
    float uTime;
    vec3 uLightPos;
    float uLightIntensity;
    vec4 uLightColor;
    vec4 uAmbientLight;
    vec4 uCameraTransform;
};

uniform sampler2D uFontTexture;
uniform sampler2D uBgTexture;

in vec2 vUV;
in vec4 vColor;
flat in uint vMode;
in vec2 vLocalPos;
flat in vec2 vHalfSize;
flat in float vRadius;
in vec2 vLocalUV;
in vec2 vWorldPos;

out vec4 fragColor;

float evalShadowSdf(vec2 pos, vec2 baseHalf, float baseRad, float rawRad) {
    if (rawRad <= 0.05) {
        vec2 q = abs(pos) - baseHalf;
        float outsideDist = mix(max(q.x, q.y), length(max(q, vec2(0.0))), 0.30);
        return (q.x > 0.0 || q.y > 0.0) ? outsideDist : max(q.x, q.y);
    }
    vec2 q = abs(pos) - baseHalf + vec2(baseRad);
    return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - baseRad;
}

vec2 toBoardSpace(vec2 screenPos) {
    if (uCameraTransform.w < 0.5) {
        return screenPos;
    }
    vec2 viewCenter = uViewport * 0.5;
    return uCameraTransform.yz + (screenPos - viewCenter) * uCameraTransform.x;
}

void main() {
    vec4 col = vColor;
    uint baseMode = vMode & 15u;
    bool isSceneLit = (vMode & 16u) != 0u;

    if (baseMode == 1u) {
        float alpha = textureLod(uFontTexture, vUV, 0.0).r;
        col = vec4(vColor.rgb, vColor.a * alpha);
    } else if (baseMode == 2u) {
        float outset = vUV.y;
        bool hasShadowVec = abs(vLocalUV.x) < 9000.0;
        float finalAlpha = 0.0;
        float contactFactor = 0.0;
        if (outset > 0.5) {
            vec2 baseHalf = max(vec2(0.0), vHalfSize - vec2(outset));
            float baseRad = min(vRadius, min(baseHalf.x, baseHalf.y));
            float sdf = evalShadowSdf(vLocalPos, baseHalf, baseRad, vRadius);
            float effOutset = outset;
            if (hasShadowVec) {
                float casterSdf = evalShadowSdf(vLocalPos + vLocalUV, baseHalf, baseRad, vRadius);
                contactFactor = 1.0 - smoothstep(0.0, max(5.0, outset * 1.6), max(0.0, casterSdf));
                effOutset = mix(outset, min(outset, 2.2), contactFactor * 0.72);
            }
            float innerSoft = effOutset * 0.35;
            float invSpan = 1.0 / (effOutset + innerSoft);
            float t = clamp((effOutset - sdf) * invSpan, 0.0, 1.0);
            float alpha = t * t * (3.0 - 2.0 * t);
            finalAlpha = vColor.a * alpha * (1.0 + contactFactor * 0.16);
        } else {
            vec2 q = abs(vLocalPos) - vHalfSize + vec2(vRadius);
            float dist = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - vRadius;
            finalAlpha = vColor.a * clamp(0.5 - dist, 0.0, 1.0);
        }
        vec3 shadowRgb = vColor.rgb;
        if (isSceneLit && outset > 0.5) {
            finalAlpha = clamp(finalAlpha, 0.0, 0.92);
            shadowRgb = clamp(uAmbientLight.rgb * 0.18, vec3(0.0), vec3(0.16));
        }
        if (finalAlpha <= 0.001) {
            discard;
        }
        col = vec4(shadowRgb, finalAlpha);
    } else if (baseMode == 6u || baseMode == 3u) {
        vec4 tex = textureLod(uBgTexture, vUV, 0.0);
        col = tex * vColor;
    }

    if (isSceneLit && !(baseMode == 2u && vUV.y > 0.5)) {
        float darkness = uAmbientLight.w;
        float strength = uLightColor.w * uLightIntensity;
        vec2 litBoardPos = toBoardSpace(vWorldPos);
        vec2 dxy = litBoardPos - uLightPos.xy;
        float refR = max(300.0, max(uViewport.x, uViewport.y) * 0.62);
        float r2 = dot(dxy, dxy) / (refR * refR);
        float falloff = 1.0 / (1.0 + 1.25 * r2);
        float baseAmb = 1.0 - darkness;
        float lightPool = (darkness * strength + (strength - 1.0) * 0.24) * falloff;
        float gain = clamp(baseAmb + lightPool, 0.06, 1.45);
        vec3 specHighlight = vec3(0.0);

        if (baseMode == 6u) {
            float lacquerLevel = vLocalPos.x;
            if (lacquerLevel > 0.001) {
                vec3 toLight = vec3(uLightPos.xy - vWorldPos, max(120.0, uLightPos.z));
                vec3 lightDir = normalize(toLight);
                vec3 viewDir = vec3(0.0, 0.0, 1.0);
                vec3 halfDir = normalize(lightDir + viewDir);

                if (vLocalPos.y <= 0.05) {
                    float nDotH = max(0.0, halfDir.z);
                    float luma = dot(col.rgb, vec3(0.299, 0.587, 0.114));
                    float specPower = mix(96.0, 220.0, luma);
                    float specCrisp = pow(nDotH, specPower);
                    float specHalo = pow(nDotH, 14.0) * 0.18;
                    float fresnel = 0.05 + 0.95 * pow(1.0 - nDotH, 5.0);

                    vec2 vpSafe = max(uViewport.xy, vec2(1.0));
                    vec2 vuv = vWorldPos / vpSafe;
                    vec2 luv = uLightPos.xy / vpSafe;
                    float sbDist = length((vuv - mix(vec2(0.5, 0.35), luv, 0.65)) * vec2(0.85, 1.55));
                    float softbox = exp(-sbDist * sbDist * 3.8) * mix(0.065, 0.125, luma);

                    float stoneSheen = (specCrisp * (0.95 + fresnel * 1.8) + specHalo) * 0.42 * strength * falloff * lacquerLevel
                                     + softbox * strength * lacquerLevel;
                    specHighlight = uLightColor.rgb * stoneSheen;
                } else {
                    vec2 stepUV = vec2(1.0 / 2048.0, 1.0 / 2048.0);
                    vec3 sR = textureLod(uBgTexture, vUV + vec2(stepUV.x, 0.0), 0.0).rgb;
                    vec3 sL = textureLod(uBgTexture, vUV - vec2(stepUV.x, 0.0), 0.0).rgb;
                    vec3 sD = textureLod(uBgTexture, vUV + vec2(0.0, stepUV.y), 0.0).rgb;
                    vec3 sU = textureLod(uBgTexture, vUV - vec2(0.0, stepUV.y), 0.0).rgb;

                    vec3 lumaW = vec3(0.299, 0.587, 0.114);
                    float dX = dot(sR, lumaW) - dot(sL, lumaW);
                    float dY = dot(sD, lumaW) - dot(sU, lumaW);

                    float bumpStrength = vLocalPos.y;
                    vec3 bgNormal = normalize(vec3(-dX * bumpStrength, -dY * bumpStrength, 1.0));
                    float nDotL = max(0.0, dot(bgNormal, lightDir));
                    float nDotH = max(0.0, dot(bgNormal, halfDir));

                    float specGloss = pow(nDotH, 36.0);
                    float specSatin = pow(nDotH, 10.0);
                    float lacquerSheen = (specGloss * 0.70 + specSatin * 0.30) * 0.25 * strength * falloff * lacquerLevel;
                    specHighlight = uLightColor.rgb * lacquerSheen;

                    gain = gain * mix(1.0, mix(0.90, 1.12, nDotL), clamp(lacquerLevel, 0.0, 1.0));
                }
            }
        }

        vec3 ambTint = mix(vec3(1.0), uAmbientLight.rgb * 2.1, clamp(darkness * 0.65 * (1.0 - falloff), 0.0, 0.65));
        vec3 tint = mix(ambTint, uLightColor.rgb, clamp(falloff * 0.45 * strength, 0.0, 1.0));
        col = vec4(clamp(col.rgb * gain * tint + specHighlight, vec3(0.0), vec3(1.0)), col.a);
    }

    if (uGamma > 1.05) {
        col.rgb = pow(col.rgb, vec3(uGamma));
    }
    fragColor = col;
}
)GLSL";

struct alignas(16) UniformBlock {
    float viewport[2]{1280.0f, 720.0f};
    float gamma{1.0f};
    float time{0.0f};
    float lightPos[3]{640.0f, 200.0f, 550.0f};
    float lightIntensity{1.0f};
    float lightColor[4]{1.04f, 1.00f, 0.94f, 1.0f};
    float ambientLight[4]{0.35f, 0.35f, 0.35f, 0.0f};
    float cameraTransform[4]{1.0f, 0.0f, 0.0f, 0.0f};
};

} // anonymous namespace

class WebGLBatchBackend final : public IBatchRenderBackend {
public:
    ~WebGLBatchBackend() override {
        shutdown();
    }

    bool initialize(void* /*windowHandle*/, uint32_t width, uint32_t height) override {
        width_ = std::max(1u, width);
        height_ = std::max(1u, height);

        EmscriptenWebGLContextAttributes attrs;
        emscripten_webgl_init_context_attributes(&attrs);
        attrs.majorVersion = 2;
        attrs.minorVersion = 0;
        attrs.alpha = EM_FALSE;
        attrs.depth = EM_FALSE;
        attrs.stencil = EM_FALSE;
        attrs.antialias = EM_TRUE;
        attrs.preserveDrawingBuffer = EM_FALSE;
        attrs.powerPreference = EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
        attrs.enableExtensionsByDefault = EM_TRUE;

        ctx_ = emscripten_webgl_create_context("#canvas", &attrs);
        if (ctx_ <= 0) {
            std::cerr << "[WebGL2] Failed to create WebGL2 context on #canvas (err=" << ctx_ << ")" << std::endl;
            ctx_ = 0;
            return false;
        }
        if (emscripten_webgl_make_context_current(ctx_) != EMSCRIPTEN_RESULT_SUCCESS) {
            std::cerr << "[WebGL2] Failed to make WebGL2 context current." << std::endl;
            emscripten_webgl_destroy_context(ctx_);
            ctx_ = 0;
            return false;
        }

        GLint maxTex = 0;
        GLint maxSamples = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        lowCapabilityHardware_ = (maxSamples < 4 || maxTex < 2048);

        mainProg_ = linkProgram(kMainVertexShader, kMainFragmentShader, "throwdice_main");
        if (!mainProg_) {
            shutdown();
            return false;
        }

        glUseProgram(mainProg_);
        GLuint blockIdx = glGetUniformBlockIndex(mainProg_, "Uniforms");
        if (blockIdx != GL_INVALID_INDEX) {
            glUniformBlockBinding(mainProg_, blockIdx, 0);
        }
        glUniform1i(glGetUniformLocation(mainProg_, "uFontTexture"), 0);
        glUniform1i(glGetUniformLocation(mainProg_, "uBgTexture"), 1);

        // VAO + streaming VBO
        glGenVertexArrays(1, &vao_);
        glBindVertexArray(vao_);

        glGenBuffers(1, &vbo_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        vboCapacity_ = 524288;
        glBufferData(GL_ARRAY_BUFFER, vboCapacity_, nullptr, GL_STREAM_DRAW);

        constexpr GLsizei stride = static_cast<GLsizei>(sizeof(Vertex2D));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex2D, x)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex2D, u)));
        glEnableVertexAttribArray(2);
        glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, stride, reinterpret_cast<const void*>(offsetof(Vertex2D, color)));
        glEnableVertexAttribArray(3);
        glVertexAttribIPointer(3, 1, GL_UNSIGNED_INT, stride, reinterpret_cast<const void*>(offsetof(Vertex2D, mode)));
        glEnableVertexAttribArray(4);
        glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex2D, pad)));
        glEnableVertexAttribArray(5);
        glVertexAttribPointer(5, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex2D, localUV)));

        glBindVertexArray(0);

        // UBO
        glGenBuffers(1, &ubo_);
        glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(UniformBlock), &uniforms_, GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubo_);

        // Font atlas texture (1024x1024 R8)
        glGenTextures(1, &fontTex_);
        glBindTexture(GL_TEXTURE_2D, fontTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8, static_cast<GLsizei>(kFontAtlasSize), static_cast<GLsizei>(kFontAtlasSize));

        // Background texture (2048x2048 RGBA8)
        glGenTextures(1, &bgTex_);
        glBindTexture(GL_TEXTURE_2D, bgTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, static_cast<GLsizei>(kBgTexSize), static_cast<GLsizei>(kBgTexSize));

        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        applyBlendMode();

        return true;
    }

    void shutdown() override {
        if (ctx_ <= 0) return;
        emscripten_webgl_make_context_current(ctx_);

        if (fontTex_) { glDeleteTextures(1, &fontTex_); fontTex_ = 0; }
        if (bgTex_) { glDeleteTextures(1, &bgTex_); bgTex_ = 0; }
        if (vbo_) { glDeleteBuffers(1, &vbo_); vbo_ = 0; }
        if (ubo_) { glDeleteBuffers(1, &ubo_); ubo_ = 0; }
        if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }
        if (mainProg_) { glDeleteProgram(mainProg_); mainProg_ = 0; }

        emscripten_webgl_destroy_context(ctx_);
        ctx_ = 0;
    }

    void resize(uint32_t width, uint32_t height) override {
        if (width == 0 || height == 0) return;
        width_ = width;
        height_ = height;
    }

    void beginPass(float width, float height) override {
        if (ctx_ <= 0) return;
        emscripten_webgl_make_context_current(ctx_);

        const uint32_t w = std::max(1u, static_cast<uint32_t>(std::round(width)));
        const uint32_t h = std::max(1u, static_cast<uint32_t>(std::round(height)));
        width_ = w;
        height_ = h;

        uniforms_.viewport[0] = static_cast<float>(width_);
        uniforms_.viewport[1] = static_cast<float>(height_);
        uniformsDirty_ = true;

        blendMode_ = BlendMode::Normal;
        hasScissor_ = false;
        vboOffset_ = 0;
        if (vbo_ && vboCapacity_ > 0) {
            glBindBuffer(GL_ARRAY_BUFFER, vbo_);
            glBufferData(GL_ARRAY_BUFFER, vboCapacity_, nullptr, GL_STREAM_DRAW);
        }

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, static_cast<GLsizei>(width_), static_cast<GLsizei>(height_));
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.05f, 0.09f, 0.07f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        applyBlendMode();
    }

    void updateFontTexture(int x, int y, int w, int h, const unsigned char* data, int atlasW, int atlasH) override {
        if (ctx_ <= 0 || !fontTex_ || !data || w <= 0 || h <= 0 || atlasW <= 0 || atlasH <= 0) return;
        if (x < 0 || y < 0 || x + w > static_cast<int>(kFontAtlasSize) || y + h > static_cast<int>(kFontAtlasSize)) return;
        emscripten_webgl_make_context_current(ctx_);

        glBindTexture(GL_TEXTURE_2D, fontTex_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, atlasW);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, x);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, y);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RED, GL_UNSIGNED_BYTE, data);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    }

    void renderBatch(const std::vector<Vertex2D>& vertices) override {
        if (ctx_ <= 0 || vertices.empty() || !mainProg_) return;
        emscripten_webgl_make_context_current(ctx_);

        if (uniformsDirty_) {
            glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
            glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(UniformBlock), &uniforms_);
            uniformsDirty_ = false;
        }

        const GLsizeiptr byteSize = static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex2D));
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        if (vboOffset_ + byteSize > vboCapacity_) {
            if (byteSize > vboCapacity_) {
                vboCapacity_ = std::max<GLsizeiptr>(byteSize, std::max<GLsizeiptr>(524288, vboCapacity_ * 2));
            }
            glBufferData(GL_ARRAY_BUFFER, vboCapacity_, nullptr, GL_STREAM_DRAW);
            vboOffset_ = 0;
        }
        glBufferSubData(GL_ARRAY_BUFFER, vboOffset_, byteSize, vertices.data());
        const GLint firstVertex = static_cast<GLint>(vboOffset_ / static_cast<GLsizeiptr>(sizeof(Vertex2D)));
        vboOffset_ += byteSize;

        glUseProgram(mainProg_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, fontTex_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, bgTex_);

        if (hasScissor_) {
            glEnable(GL_SCISSOR_TEST);
            GLint sx = std::max<GLint>(0, static_cast<GLint>(std::floor(scissor_.x)));
            GLint sw = std::max<GLint>(0, static_cast<GLint>(std::ceil(scissor_.w)));
            GLint sh = std::max<GLint>(0, static_cast<GLint>(std::ceil(scissor_.h)));
            GLint sy = static_cast<GLint>(height_) - static_cast<GLint>(std::ceil(scissor_.y + scissor_.h));
            if (sy < 0) {
                sh = std::max<GLint>(0, sh + sy);
                sy = 0;
            }
            glScissor(sx, sy, sw, sh);
        } else {
            glDisable(GL_SCISSOR_TEST);
        }

        glDrawArrays(GL_TRIANGLES, firstVertex, static_cast<GLsizei>(vertices.size()));
    }

    void renderRgbaRegion(float x, float y, float w, float h, const uint8_t* rgba, int imgW, int imgH,
                          float u0, float v0, float u1, float v1, float opacity) override {
        if (ctx_ <= 0 || !bgTex_ || !rgba || imgW <= 0 || imgH <= 0 || w <= 0.0f || h <= 0.0f) return;
        emscripten_webgl_make_context_current(ctx_);

        const uint32_t uploadW = static_cast<uint32_t>(std::min<int>(imgW, static_cast<int>(kBgTexSize)));
        const uint32_t uploadH = static_cast<uint32_t>(std::min<int>(imgH, static_cast<int>(kBgTexSize)));

        if (rgba != lastBgRgba_ || uploadW != lastBgUploadW_ || uploadH != lastBgUploadH_) {
            lastBgRgba_ = rgba;
            lastBgUploadW_ = uploadW;
            lastBgUploadH_ = uploadH;

            glBindTexture(GL_TEXTURE_2D, bgTex_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, imgW);
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(uploadW), static_cast<GLsizei>(uploadH),
                            GL_RGBA, GL_UNSIGNED_BYTE, rgba);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        }

        const float maxU = static_cast<float>(uploadW) / static_cast<float>(kBgTexSize);
        const float maxV = static_cast<float>(uploadH) / static_cast<float>(kBgTexSize);
        const uint8_t aByte = static_cast<uint8_t>(std::clamp(opacity * 255.0f, 0.0f, 255.0f));
        const uint32_t col = (static_cast<uint32_t>(aByte) << 24) | 0x00FFFFFFu;

        const float qU0 = u0 * maxU;
        const float qV0 = v0 * maxV;
        const float qU1 = u1 * maxU;
        const float qV1 = v1 * maxV;
        const uint32_t vMode = VertexMode::BgTexture | 16u;

        if (scratchQuad_.size() != 6) {
            scratchQuad_.resize(6);
        }
        scratchQuad_[0] = { x,     y,     qU0, qV0, col, vMode, {tableLacquer_, tableBump_}, {0.0f, 0.0f} };
        scratchQuad_[1] = { x + w, y,     qU1, qV0, col, vMode, {tableLacquer_, tableBump_}, {1.0f, 0.0f} };
        scratchQuad_[2] = { x + w, y + h, qU1, qV1, col, vMode, {tableLacquer_, tableBump_}, {1.0f, 1.0f} };
        scratchQuad_[3] = { x,     y,     qU0, qV0, col, vMode, {tableLacquer_, tableBump_}, {0.0f, 0.0f} };
        scratchQuad_[4] = { x + w, y + h, qU1, qV1, col, vMode, {tableLacquer_, tableBump_}, {1.0f, 1.0f} };
        scratchQuad_[5] = { x,     y + h, qU0, qV1, col, vMode, {tableLacquer_, tableBump_}, {0.0f, 1.0f} };

        renderBatch(scratchQuad_);
    }

    void renderRgba(float x, float y, float w, float h, const uint8_t* rgba, int imgW, int imgH, float opacity) override {
        renderRgbaRegion(x, y, w, h, rgba, imgW, imgH, 0.0f, 0.0f, 1.0f, 1.0f, opacity);
    }

    void endPass() override {
        if (ctx_ <= 0) return;
        emscripten_webgl_make_context_current(ctx_);
        glDisable(GL_SCISSOR_TEST);
    }

    RenderBackendType getBackendType() const noexcept override {
        return RenderBackendType::WebGL2;
    }

    uint32_t getFramebufferWidth() const noexcept override { return width_; }
    uint32_t getFramebufferHeight() const noexcept override { return height_; }

    void setBlendMode(BlendMode mode) override {
        if (blendMode_ == mode) return;
        blendMode_ = mode;
        if (ctx_ > 0) {
            emscripten_webgl_make_context_current(ctx_);
            applyBlendMode();
        }
    }

    void setGlobalLight(const LightSource2D& light,
                        float colR, float colG, float colB,
                        float ambR, float ambG, float ambB,
                        float sceneDarkness, float lightStrength) override {
        uniforms_.lightPos[0] = light.x;
        uniforms_.lightPos[1] = light.y;
        uniforms_.lightPos[2] = light.z;
        uniforms_.lightIntensity = light.intensity;
        uniforms_.lightColor[0] = colR;
        uniforms_.lightColor[1] = colG;
        uniforms_.lightColor[2] = colB;
        uniforms_.lightColor[3] = lightStrength;
        uniforms_.ambientLight[0] = ambR;
        uniforms_.ambientLight[1] = ambG;
        uniforms_.ambientLight[2] = ambB;
        uniforms_.ambientLight[3] = sceneDarkness;
        uniformsDirty_ = true;
    }

    void setTableSurfaceLighting(float lacquerStrength, float bumpStrength) override {
        tableLacquer_ = lacquerStrength;
        tableBump_ = bumpStrength;
    }

    void invalidateBgTexture() override {
        lastBgRgba_ = nullptr;
        lastBgUploadW_ = 0;
        lastBgUploadH_ = 0;
    }

    void setShaderTime(float timeSeconds) override {
        uniforms_.time = timeSeconds;
        uniformsDirty_ = true;
    }

    void setCameraTransform(float invZoom, float focusX, float focusY, float active) override {
        uniforms_.cameraTransform[0] = invZoom;
        uniforms_.cameraTransform[1] = focusX;
        uniforms_.cameraTransform[2] = focusY;
        uniforms_.cameraTransform[3] = active;
        uniformsDirty_ = true;
    }

    void setScissorRect(float x, float y, float w, float h) override {
        hasScissor_ = true;
        scissor_ = Rect2D{x, y, w, h};
    }

    void clearScissorRect() override {
        hasScissor_ = false;
    }

    bool isLowCapabilityHardware() const override {
        return lowCapabilityHardware_;
    }

private:
    void applyBlendMode() {
        glEnable(GL_BLEND);
        switch (blendMode_) {
            case BlendMode::Multiply:
                glBlendFuncSeparate(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                break;
            case BlendMode::Screen:
                glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                break;
            case BlendMode::Add:
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                break;
            case BlendMode::Normal:
            case BlendMode::Overlay:
            case BlendMode::SoftLight:
            default:
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                break;
        }
    }

    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx_{0};
    uint32_t width_{1280};
    uint32_t height_{720};
    bool lowCapabilityHardware_{false};

    GLuint mainProg_{0};
    GLuint vao_{0};
    GLuint vbo_{0};
    GLuint ubo_{0};
    GLsizeiptr vboCapacity_{0};
    GLsizeiptr vboOffset_{0};

    GLuint fontTex_{0};
    GLuint bgTex_{0};
    const uint8_t* lastBgRgba_{nullptr};
    uint32_t lastBgUploadW_{0};
    uint32_t lastBgUploadH_{0};

    UniformBlock uniforms_{};
    bool uniformsDirty_{true};
    BlendMode blendMode_{BlendMode::Normal};
    bool hasScissor_{false};
    Rect2D scissor_{0.0f, 0.0f, 0.0f, 0.0f};
    float tableLacquer_{0.0f};
    float tableBump_{2.4f};
    std::vector<Vertex2D> scratchQuad_{};
};

std::unique_ptr<IBatchRenderBackend> createWebGL2BatchBackend() {
    return std::make_unique<WebGLBatchBackend>();
}

} // namespace eatsbits::ui

#endif // EATS_ENABLE_WEBGL2 && __EMSCRIPTEN__
