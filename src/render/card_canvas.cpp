#include "solengine/card_canvas.hpp"
#include "eatsbits/eatscript/evaluator.hpp"
#include "eatsbits/eatscript/vm.hpp"
#include "eatsbits/ui/base64.hpp"
#include "stb_image.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace solengine {

CardCanvas::CardCanvas(int width, int height)
    : width_(std::max(16, width)), height_(std::max(16, height)) {
    const size_t totalPixels = static_cast<size_t>(width_ * height_);
    rgba_.assign(totalPixels * 4, 0);
}

CardCanvas::~CardCanvas() = default;

void CardCanvas::clear(uint32_t color) {
    const uint8_t a = static_cast<uint8_t>((color >> 24) & 0xFF);
    const uint8_t r = static_cast<uint8_t>((color >> 16) & 0xFF);
    const uint8_t g = static_cast<uint8_t>((color >> 8) & 0xFF);
    const uint8_t b = static_cast<uint8_t>(color & 0xFF);

    const size_t totalPixels = static_cast<size_t>(width_ * height_);
    for (size_t i = 0; i < totalPixels; ++i) {
        rgba_[i * 4 + 0] = r;
        rgba_[i * 4 + 1] = g;
        rgba_[i * 4 + 2] = b;
        rgba_[i * 4 + 3] = a;
    }
}

void CardCanvas::blendPixel(int px, int py, uint8_t sr, uint8_t sg, uint8_t sb, float sa) noexcept {
    if (px < 0 || px >= width_ || py < 0 || py >= height_ || sa <= 1e-4f) return;
    const size_t idx = static_cast<size_t>(py * width_ + px) * 4;
    const float da = static_cast<float>(rgba_[idx + 3]) / 255.0f;
    const float outA = sa + da * (1.0f - sa);
    if (outA <= 1e-5f) return;
    const float invOutA = 1.0f / outA;
    const float dr = static_cast<float>(rgba_[idx + 0]);
    const float dg = static_cast<float>(rgba_[idx + 1]);
    const float db = static_cast<float>(rgba_[idx + 2]);
    rgba_[idx + 0] = static_cast<uint8_t>(std::clamp((sr * sa + dr * da * (1.0f - sa)) * invOutA, 0.0f, 255.0f));
    rgba_[idx + 1] = static_cast<uint8_t>(std::clamp((sg * sa + dg * da * (1.0f - sa)) * invOutA, 0.0f, 255.0f));
    rgba_[idx + 2] = static_cast<uint8_t>(std::clamp((sb * sa + db * da * (1.0f - sa)) * invOutA, 0.0f, 255.0f));
    rgba_[idx + 3] = static_cast<uint8_t>(std::clamp(outA * 255.0f, 0.0f, 255.0f));
}

void CardCanvas::fillRect(float x, float y, float w, float h, uint32_t color) {
    if (w <= 0.0f || h <= 0.0f) return;
    const float x0 = x;
    const float y0 = y;
    const float x1 = x + w;
    const float y1 = y + h;
    const int minX = std::max(0, static_cast<int>(std::floor(x0)));
    const int minY = std::max(0, static_cast<int>(std::floor(y0)));
    const int maxX = std::min(width_, static_cast<int>(std::ceil(x1)));
    const int maxY = std::min(height_, static_cast<int>(std::ceil(y1)));

    const uint8_t sr = static_cast<uint8_t>((color >> 16) & 0xFF);
    const uint8_t sg = static_cast<uint8_t>((color >> 8) & 0xFF);
    const uint8_t sb = static_cast<uint8_t>(color & 0xFF);
    const float baseA = static_cast<float>((color >> 24) & 0xFF) / 255.0f;

    for (int py = minY; py < maxY; ++py) {
        const float fpy = static_cast<float>(py) + 0.5f;
        const float cy = std::clamp(std::min(fpy + 0.5f, y1) - std::max(fpy - 0.5f, y0), 0.0f, 1.0f);
        for (int px = minX; px < maxX; ++px) {
            const float fpx = static_cast<float>(px) + 0.5f;
            const float cx = std::clamp(std::min(fpx + 0.5f, x1) - std::max(fpx - 0.5f, x0), 0.0f, 1.0f);
            blendPixel(px, py, sr, sg, sb, baseA * cx * cy);
        }
    }
}

void CardCanvas::strokeRect(float x, float y, float w, float h, uint32_t color, float lineWidth) {
    if (w <= 0.0f || h <= 0.0f || lineWidth <= 0.0f) return;
    const float halfLw = lineWidth * 0.5f;
    const int minX = std::max(0, static_cast<int>(std::floor(x - halfLw - 1.0f)));
    const int minY = std::max(0, static_cast<int>(std::floor(y - halfLw - 1.0f)));
    const int maxX = std::min(width_, static_cast<int>(std::ceil(x + w + halfLw + 1.0f)));
    const int maxY = std::min(height_, static_cast<int>(std::ceil(y + h + halfLw + 1.0f)));

    const float hx = std::max(0.0f, (w - lineWidth) * 0.5f);
    const float hy = std::max(0.0f, (h - lineWidth) * 0.5f);
    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;

    const uint8_t sr = static_cast<uint8_t>((color >> 16) & 0xFF);
    const uint8_t sg = static_cast<uint8_t>((color >> 8) & 0xFF);
    const uint8_t sb = static_cast<uint8_t>(color & 0xFF);
    const float baseA = static_cast<float>((color >> 24) & 0xFF) / 255.0f;

    for (int py = minY; py < maxY; ++py) {
        const float ly = (static_cast<float>(py) + 0.5f) - cy;
        const float dy = std::abs(ly) - hy;
        for (int px = minX; px < maxX; ++px) {
            const float lx = (static_cast<float>(px) + 0.5f) - cx;
            const float dx = std::abs(lx) - hx;
            const float boxSdf = std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f);
            const float ringSdf = std::abs(boxSdf) - halfLw;
            const float cov = std::clamp(0.5f - ringSdf, 0.0f, 1.0f);
            if (cov > 1e-4f) {
                blendPixel(px, py, sr, sg, sb, baseA * cov);
            }
        }
    }
}

void CardCanvas::applyMineralBuffer(const uint8_t* mineral, int imgW, int imgH,
                                    float noiseAmp, bool cover, float tileSizePx) {
    if (!mineral || imgW <= 0 || imgH <= 0 || width_ <= 0 || height_ <= 0) return;

    const size_t totalPixels = static_cast<size_t>(width_ * height_);
    if (rgba_.size() < totalPixels * 4) {
        rgba_.resize(totalPixels * 4, 255);
    }

    const float scaleX = static_cast<float>(width_) / static_cast<float>(imgW);
    const float scaleY = static_cast<float>(height_) / static_cast<float>(imgH);
    const float scale = cover ? std::max(scaleX, scaleY) : std::min(scaleX, scaleY);
    const float tx = (static_cast<float>(width_) - static_cast<float>(imgW) * scale) * 0.5f;
    const float ty = (static_cast<float>(height_) - static_cast<float>(imgH) * scale) * 0.5f;
    const float invScale = 1.0f / std::max(scale, 1e-6f);

    const bool tiled = (tileSizePx > 0.0f);
    const float invTile = tiled ? (1.0f / std::max(tileSizePx, 8.0f)) : 0.0f;
    const float fImgW = static_cast<float>(imgW);
    const float fImgH = static_cast<float>(imgH);

    #pragma omp parallel for schedule(static)
    for (int py = 0; py < height_; ++py) {
        int y0 = 0, y1 = 0;
        float wy = 0.0f;
        if (tiled) {
            float v = (static_cast<float>(py) + 0.5f) * invTile;
            v = v - std::floor(v);
            float sy = v * fImgH - 0.5f;
            y0 = static_cast<int>(std::floor(sy));
            wy = sy - static_cast<float>(y0);
            y1 = (y0 + 1) % imgH;
            y0 = (y0 % imgH + imgH) % imgH;
        } else {
            float sy = (static_cast<float>(py) + 0.5f - ty) * invScale - 0.5f;
            y0 = std::clamp(static_cast<int>(std::floor(sy)), 0, imgH - 1);
            y1 = std::clamp(y0 + 1, 0, imgH - 1);
            wy = std::clamp(sy - static_cast<float>(y0), 0.0f, 1.0f);
        }

        for (int px = 0; px < width_; ++px) {
            int x0 = 0, x1 = 0;
            float wx = 0.0f;
            if (tiled) {
                float u = (static_cast<float>(px) + 0.5f) * invTile;
                u = u - std::floor(u);
                float sx = u * fImgW - 0.5f;
                x0 = static_cast<int>(std::floor(sx));
                wx = sx - static_cast<float>(x0);
                x1 = (x0 + 1) % imgW;
                x0 = (x0 % imgW + imgW) % imgW;
            } else {
                float sx = (static_cast<float>(px) + 0.5f - tx) * invScale - 0.5f;
                x0 = std::clamp(static_cast<int>(std::floor(sx)), 0, imgW - 1);
                x1 = std::clamp(x0 + 1, 0, imgW - 1);
                wx = std::clamp(sx - static_cast<float>(x0), 0.0f, 1.0f);
            }

            const float m00 = static_cast<float>(mineral[static_cast<size_t>(y0 * imgW + x0)]);
            const float m10 = static_cast<float>(mineral[static_cast<size_t>(y0 * imgW + x1)]);
            const float m01 = static_cast<float>(mineral[static_cast<size_t>(y1 * imgW + x0)]);
            const float m11 = static_cast<float>(mineral[static_cast<size_t>(y1 * imgW + x1)]);

            const float w00 = (1.0f - wx) * (1.0f - wy);
            const float w10 = wx * (1.0f - wy);
            const float w01 = (1.0f - wx) * wy;
            const float w11 = wx * wy;

            const float scalar = (m00 * w00 + m10 * w10 + m01 * w01 + m11 * w11) / 255.0f;

            uint32_t h = static_cast<uint32_t>(px) * 374761393u + static_cast<uint32_t>(py) * 668265263u + 0x9E3779B9u;
            h = (h ^ (h >> 13)) * 1274126177u;
            h ^= (h >> 16);
            const float n = (static_cast<float>(h & 0xFFFFu) / 65535.0f - 0.5f) * 2.0f * noiseAmp;

            const float val = std::clamp(scalar + n, 0.0f, 1.0f);
            const uint8_t v8 = static_cast<uint8_t>(std::clamp(val * 255.0f, 0.0f, 255.0f));
            const size_t dstIdx = static_cast<size_t>(py * width_ + px) * 4;
            rgba_[dstIdx + 0] = v8;
            rgba_[dstIdx + 1] = v8;
            rgba_[dstIdx + 2] = v8;
            rgba_[dstIdx + 3] = 255;
        }
    }
}

void CardCanvas::drawMineralB64(const std::string& b64Data, float noiseAmp, bool cover, float tileSizePx) {
    if (b64Data.empty() || width_ <= 0 || height_ <= 0) return;

    std::vector<uint8_t> raw = eatsbits::ui::base64Decode(b64Data);
    if (raw.empty()) return;

    int imgW = 0, imgH = 0, comp = 0;
    stbi_uc* mineral = stbi_load_from_memory(raw.data(), static_cast<int>(raw.size()), &imgW, &imgH, &comp, 1);
    if (!mineral || imgW <= 0 || imgH <= 0) {
        if (mineral) stbi_image_free(mineral);
        return;
    }

    applyMineralBuffer(mineral, imgW, imgH, noiseAmp, cover, tileSizePx);
    stbi_image_free(mineral);
}

void CardCanvas::applyShader(eatsbits::eatscript::FunctionDef* funcDef, const std::string& inlineSource,
                             float intensity,
                             float u0, float u1, float u2, float u3) {
    const int w = width_;
    const int h = height_;
    if (w <= 2 || h <= 2 || rgba_.size() < static_cast<size_t>(w * h * 4)) return;
    if (!funcDef && inlineSource.empty()) return;

    const float mixW = std::clamp(intensity, 0.0f, 1.0f);
    if (mixW <= 1e-4f) return;

    eatsbits::eatscript::VM vm;
    bool compiled = false;
    if (funcDef) {
        compiled = vm.compileShaderFunction(funcDef);
    } else if (!inlineSource.empty()) {
        compiled = vm.compileShaderSource(inlineSource);
    }
    if (!compiled) return;

    std::vector<uint8_t> srcCopy = rgba_;
    const uint8_t* srcData = srcCopy.data();

    const double aspect = static_cast<double>(h) / static_cast<double>(w);
    const double lightX = hasLightSource_ ? static_cast<double>(lightX_) : (static_cast<double>(w) * 0.5);
    const double lightY = hasLightSource_ ? static_cast<double>(lightY_) : (static_cast<double>(h) * 0.28);
    const double lightZ = hasLightSource_ ? static_cast<double>(lightZ_) : 550.0;
    const double lightIntensity = hasLightSource_ ? static_cast<double>(lightIntensity_) : 1.0;
    const double lightU = lightX / static_cast<double>(std::max(1, w - 1));
    const double lightV = lightY / static_cast<double>(std::max(1, h - 1));
    const double lightNx = lightU * 2.0 - 1.0;
    const double lightNy = (lightV * 2.0 - 1.0) * aspect;
    const double lightNz = (lightZ * 2.0) / static_cast<double>(std::max(1, w));
    const float cr = (cornerRadius_ <= 0.0f) ? 0.0f : std::max(1.0f, cornerRadius_ * (static_cast<float>(w) / 360.0f));
    const float halfW = static_cast<float>(w) * 0.5f;
    const float halfH = static_cast<float>(h) * 0.5f;

    #pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
        const double v = static_cast<double>(y) / static_cast<double>(h - 1);
        const double ny = (v * 2.0 - 1.0) * aspect;
        const float dyCard = std::abs((static_cast<float>(y) + 0.5f) - halfH) - (halfH - cr);

        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y * w + x);
            const uint8_t origA = srcData[idx * 4 + 3];

            float cardCov = 1.0f;
            if (cr > 0.0f) {
                const float dxCard = std::abs((static_cast<float>(x) + 0.5f) - halfW) - (halfW - cr);
                const float sdfCard = std::hypot(std::max(dxCard, 0.0f), std::max(dyCard, 0.0f)) +
                                      std::min(std::max(dxCard, dyCard), 0.0f) - cr;
                cardCov = std::clamp(0.5f - sdfCard, 0.0f, 1.0f);
                if (origA <= 2 && cardCov <= 0.01f) continue;
            }

            const double u = static_cast<double>(x) / static_cast<double>(w - 1);
            const double nx = u * 2.0 - 1.0;

            eatsbits::eatscript::ShaderPixelContext pCtx;
            pCtx.u              = u;
            pCtx.v              = v;
            pCtx.nx             = nx;
            pCtx.ny             = ny;
            pCtx.px             = static_cast<double>(x);
            pCtx.py             = static_cast<double>(y);
            pCtx.inR            = static_cast<double>(srcData[idx * 4 + 0]) / 255.0;
            pCtx.inG            = static_cast<double>(srcData[idx * 4 + 1]) / 255.0;
            pCtx.inB            = static_cast<double>(srcData[idx * 4 + 2]) / 255.0;
            pCtx.inA            = (origA > 0) ? (static_cast<double>(origA) / 255.0) : static_cast<double>(cardCov);
            pCtx.u0             = static_cast<double>(u0);
            pCtx.u1             = static_cast<double>(u1);
            pCtx.u2             = static_cast<double>(u2);
            pCtx.u3             = static_cast<double>(u3);
            pCtx.lightX         = lightX;
            pCtx.lightY         = lightY;
            pCtx.lightZ         = lightZ;
            pCtx.lightIntensity = lightIntensity;
            pCtx.lightU         = lightU;
            pCtx.lightV         = lightV;
            pCtx.lightNx        = lightNx;
            pCtx.lightNy        = lightNy;
            pCtx.lightNz        = lightNz;
            pCtx.srcRgba        = srcData;
            pCtx.width          = w;
            pCtx.heightPx       = h;

            double outR = pCtx.inR, outG = pCtx.inG, outB = pCtx.inB, outA = pCtx.inA;
            vm.executePixelShader(pCtx, outR, outG, outB, outA);

            const float fR = std::clamp(static_cast<float>(pCtx.inR * (1.0 - mixW) + outR * mixW), 0.0f, 1.0f);
            const float fG = std::clamp(static_cast<float>(pCtx.inG * (1.0 - mixW) + outG * mixW), 0.0f, 1.0f);
            const float fB = std::clamp(static_cast<float>(pCtx.inB * (1.0 - mixW) + outB * mixW), 0.0f, 1.0f);
            const float fA = (origA > 2)
                ? static_cast<float>(origA) / 255.0f
                : std::clamp(static_cast<float>(outA) * cardCov, 0.0f, 1.0f);

            rgba_[idx * 4 + 0] = static_cast<uint8_t>(fR * 255.0f);
            rgba_[idx * 4 + 1] = static_cast<uint8_t>(fG * 255.0f);
            rgba_[idx * 4 + 2] = static_cast<uint8_t>(fB * 255.0f);
            rgba_[idx * 4 + 3] = static_cast<uint8_t>(fA * 255.0f);
        }
    }
}

uint32_t CardCanvas::parseColor(const std::string& colorStr) {
    if (colorStr.empty()) return 0xFFFFFFFF;
    if (colorStr[0] == '#') {
        std::string hex = colorStr.substr(1);
        if (hex.size() == 3) {
            uint32_t r = std::stoul(hex.substr(0, 1) + hex.substr(0, 1), nullptr, 16);
            uint32_t g = std::stoul(hex.substr(1, 1) + hex.substr(1, 1), nullptr, 16);
            uint32_t b = std::stoul(hex.substr(2, 1) + hex.substr(2, 1), nullptr, 16);
            return 0xFF000000 | (r << 16) | (g << 8) | b;
        } else if (hex.size() == 6) {
            uint32_t rgb = std::stoul(hex, nullptr, 16);
            return 0xFF000000 | rgb;
        } else if (hex.size() == 8) {
            return std::stoul(hex, nullptr, 16);
        }
    }
    if (colorStr == "red") return 0xFFCC0000;
    if (colorStr == "black") return 0xFF1A1A1A;
    if (colorStr == "white") return 0xFFFFFFFF;
    if (colorStr == "gold") return 0xFFD4AF37;
    return 0xFFFFFFFF;
}

void CardCanvas::bindToEvaluator(eatsbits::eatscript::Evaluator& eval, CardCanvas* canvas) {
    auto resolveColorVal = [](const eatsbits::eatscript::Value& val) -> uint32_t {
        if (val.isString()) return CardCanvas::parseColor(val.asString());
        if (val.isList()) {
            const auto& l = val.listVal;
            if (l.size() >= 3) {
                float r = l[0].asFloat();
                float g = l[1].asFloat();
                float b = l[2].asFloat();
                float a = (l.size() > 3) ? l[3].asFloat(1.0f) : 1.0f;
                uint32_t ir = static_cast<uint32_t>(std::clamp(r <= 1.0f ? r * 255.0f : r, 0.0f, 255.0f));
                uint32_t ig = static_cast<uint32_t>(std::clamp(g <= 1.0f ? g * 255.0f : g, 0.0f, 255.0f));
                uint32_t ib = static_cast<uint32_t>(std::clamp(b <= 1.0f ? b * 255.0f : b, 0.0f, 255.0f));
                uint32_t ia = static_cast<uint32_t>(std::clamp(a <= 1.0f ? a * 255.0f : a, 0.0f, 255.0f));
                return (ia << 24) | (ir << 16) | (ig << 8) | ib;
            }
        }
        return static_cast<uint32_t>(val.asInt(0xFFFFFFFF));
    };

    eval.registerMemberFunction("ctx", "clear", [canvas, resolveColorVal](const auto& args, const auto&) {
        if (!canvas) return eatsbits::eatscript::Value(false);
        uint32_t col = args.empty() ? 0u : resolveColorVal(args[0]);
        canvas->clear(col);
        return eatsbits::eatscript::Value(true);
    });

    eval.registerMemberFunction("ctx", "width", [canvas](const auto&, const auto&) {
        return eatsbits::eatscript::Value(canvas ? static_cast<double>(canvas->width()) : 0.0);
    });

    eval.registerMemberFunction("ctx", "height", [canvas](const auto&, const auto&) {
        return eatsbits::eatscript::Value(canvas ? static_cast<double>(canvas->height()) : 0.0);
    });

    eval.registerMemberFunction("ctx", "fill_rect", [canvas, resolveColorVal](const auto& args, const auto&) {
        if (!canvas || args.size() < 5) return eatsbits::eatscript::Value(false);
        canvas->fillRect(args[0].asFloat(), args[1].asFloat(), args[2].asFloat(), args[3].asFloat(), resolveColorVal(args[4]));
        return eatsbits::eatscript::Value(true);
    });

    eval.registerMemberFunction("ctx", "stroke_rect", [canvas, resolveColorVal](const auto& args, const auto&) {
        if (!canvas || args.size() < 5) return eatsbits::eatscript::Value(false);
        float lw = (args.size() > 5) ? args[5].asFloat(1.0f) : 1.0f;
        canvas->strokeRect(args[0].asFloat(), args[1].asFloat(), args[2].asFloat(), args[3].asFloat(), resolveColorVal(args[4]), lw);
        return eatsbits::eatscript::Value(true);
    });

    auto applyShaderFn = [&eval, canvas](const auto& args, const auto& kwargs) {
        if (!canvas) return eatsbits::eatscript::Value(false);
        auto fnVal = eatsbits::eatscript::resolveArg(args, kwargs, 0, "shader",
                     eatsbits::eatscript::resolveArg(args, kwargs, 0, "func", eatsbits::eatscript::Value("")));

        eatsbits::eatscript::FunctionDef* funcDef = nullptr;
        std::string inlineCode;
        if (fnVal.isFunction() && fnVal.funcDef) {
            funcDef = fnVal.funcDef.get();
        } else if (fnVal.isString()) {
            const std::string& s = fnVal.asString();
            if (eval.hasVariable(s)) {
                auto v = eval.getVariable(s);
                if (v.isFunction() && v.funcDef) {
                    funcDef = v.funcDef.get();
                }
            }
            if (!funcDef && s.find("def ") != std::string::npos) {
                inlineCode = s;
            }
        }

        float intensity = eatsbits::eatscript::resolveArg(args, kwargs, 3, "intensity", eatsbits::eatscript::Value(1.0)).asFloat(1.0f);
        float u0 = eatsbits::eatscript::resolveArg(args, kwargs, 4, "u0", eval.hasVariable("u0") ? eval.getVariable("u0") : (eval.hasVariable("tint_r") ? eval.getVariable("tint_r") : eatsbits::eatscript::Value(0.0))).asFloat(0.0f);
        float u1 = eatsbits::eatscript::resolveArg(args, kwargs, 5, "u1", eval.hasVariable("u1") ? eval.getVariable("u1") : (eval.hasVariable("tint_g") ? eval.getVariable("tint_g") : eatsbits::eatscript::Value(0.0))).asFloat(0.0f);
        float u2 = eatsbits::eatscript::resolveArg(args, kwargs, 6, "u2", eval.hasVariable("u2") ? eval.getVariable("u2") : (eval.hasVariable("tint_b") ? eval.getVariable("tint_b") : eatsbits::eatscript::Value(0.0))).asFloat(0.0f);
        float u3 = eatsbits::eatscript::resolveArg(args, kwargs, 7, "u3", eval.hasVariable("u3") ? eval.getVariable("u3") : (eval.hasVariable("tint_active") ? eval.getVariable("tint_active") : eatsbits::eatscript::Value(0.0))).asFloat(0.0f);

        canvas->applyShader(funcDef, inlineCode, intensity, u0, u1, u2, u3);
        return eatsbits::eatscript::Value(true);
    };

    eval.registerMemberFunction("ctx", "apply_shader", applyShaderFn);
    eval.registerMemberFunction("ctx", "draw_shader", applyShaderFn);

    eval.registerMemberFunction("ctx", "draw_mineral_b64", [canvas](const auto& args, const auto& kwargs) {
        if (!canvas) return eatsbits::eatscript::Value(false);
        auto b64Val = eatsbits::eatscript::resolveArg(args, kwargs, 0, "data", eatsbits::eatscript::Value(""));
        if (!b64Val.isString()) return eatsbits::eatscript::Value(false);
        float noiseAmp = eatsbits::eatscript::resolveArg(args, kwargs, 1, "noise_amp", eatsbits::eatscript::Value(0.02)).asFloat(0.02f);
        bool cover = eatsbits::eatscript::resolveArg(args, kwargs, 2, "cover", eatsbits::eatscript::Value(true)).asInt(1) != 0;
        float tileSize = eatsbits::eatscript::resolveArg(args, kwargs, 3, "tile_size", eatsbits::eatscript::Value(512.0)).asFloat(512.0f);
        canvas->drawMineralB64(b64Val.asString(), noiseAmp, cover, tileSize);
        return eatsbits::eatscript::Value(true);
    });
}

} // namespace solengine
