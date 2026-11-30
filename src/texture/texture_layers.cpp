#include "texture/texture_layers.h"
#include <algorithm>
#include <cmath>
#include <future>
#include <stdexcept>
#include <thread>

namespace
{
    float Blend(LayerBlend mode, float backdrop, float source)
    {
        switch (mode)
        {
        case LayerBlend::Multiply:
            return backdrop * source;
        case LayerBlend::Screen:
            return 1 - (1 - backdrop) * (1 - source);
        case LayerBlend::Overlay:
            return backdrop < 0.5f ? 2 * backdrop * source : 1 - 2 * (1 - backdrop) * (1 - source);
        case LayerBlend::Add:
            return std::min(1.0f, backdrop + source);
        default:
            return source;
        }
    }

    void AdjustColor(const TextureLayer& layer, float rgb[3])
    {
        const float high = std::max({rgb[0], rgb[1], rgb[2]}), low = std::min({rgb[0], rgb[1], rgb[2]});
        const float chroma = high - low;
        float hue = 0;
        if (chroma > 0)
            hue = high == rgb[0] ? std::fmod((rgb[1] - rgb[2]) / chroma + 6, 6.0f)
                : high == rgb[1] ? (rgb[2] - rgb[0]) / chroma + 2
                                 : (rgb[0] - rgb[1]) / chroma + 4;
        hue = std::fmod(hue + layer.hue / 60 + 12, 6.0f);
        const float saturation = std::clamp((high > 0 ? chroma / high : 0) * (1 + layer.saturation), 0.0f, 1.0f);
        const float value = std::clamp(high + layer.brightness, 0.0f, 1.0f);
        const float c = value * saturation, x = c * (1 - std::abs(std::fmod(hue, 2.0f) - 1)), m = value - c;
        const int sector = std::min(5, int(hue));
        const float table[6][3] = {{c, x, 0}, {x, c, 0}, {0, c, x}, {0, x, c}, {x, 0, c}, {c, 0, x}};
        for (int i = 0; i < 3; ++i)
            rgb[i] = table[sector][i] + m;
    }

    bool SampleImage(const TextureLayer& layer, float u, float v, float rgba[4])
    {
        const BUPng::Image& image = layer.image;
        if (!image.width || !image.height || layer.scale <= 0)
            return false;
        const float s = (u - layer.offset[0] - 0.5f) / layer.scale + 0.5f;
        const float t = (v - layer.offset[1] - 0.5f) / layer.scale + 0.5f;
        if (s < 0 || s >= 1 || t < 0 || t >= 1)
            return false;
        const float x = std::max(0.0f, s * image.width - 0.5f), y = std::max(0.0f, t * image.height - 0.5f);
        const uint32_t x0 = std::min(uint32_t(x), image.width - 1), y0 = std::min(uint32_t(y), image.height - 1);
        const uint32_t x1 = std::min(x0 + 1, image.width - 1), y1 = std::min(y0 + 1, image.height - 1);
        const float fx = x - float(x0), fy = y - float(y0);
        auto at = [&](uint32_t px, uint32_t py, int c) { return image.rgba[(size_t(py) * image.width + px) * 4 + c]; };
        for (int c = 0; c < 4; ++c)
        {
            const float top = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * fx;
            const float bottom = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * fx;
            rgba[c] = (top + (bottom - top) * fy) / 255.0f;
        }
        return true;
    }

    void CompositeRows(const BUPng::Image& base, const std::vector<const TextureLayer*>& layers, uint32_t first,
        uint32_t last, uint8_t* out)
    {
        for (uint32_t y = first; y < last; ++y)
            for (uint32_t x = 0; x < base.width; ++x)
            {
                const size_t pixel = (size_t(y) * base.width + x) * 4;
                float rgb[3] = {base.rgba[pixel] / 255.0f, base.rgba[pixel + 1] / 255.0f, base.rgba[pixel + 2] / 255.0f};
                const float u = (x + 0.5f) / base.width, v = (y + 0.5f) / base.height;
                for (const TextureLayer* layer : layers)
                {
                    float source[4] = {layer->color[0], layer->color[1], layer->color[2], 1.0f};
                    if (layer->kind == TextureLayer::Kind::Image && !SampleImage(*layer, u, v, source))
                        continue;
                    if (layer->kind == TextureLayer::Kind::Adjust)
                    {
                        std::copy_n(rgb, 3, source);
                        AdjustColor(*layer, source);
                    }
                    const float alpha = source[3] * layer->opacity;
                    for (int c = 0; c < 3; ++c)
                        rgb[c] += (Blend(layer->blend, rgb[c], source[c]) - rgb[c]) * alpha;
                }
                for (int c = 0; c < 3; ++c)
                    out[pixel + c] = uint8_t(std::lround(std::clamp(rgb[c], 0.0f, 1.0f) * 255));
                out[pixel + 3] = base.rgba[pixel + 3];
            }
    }
}

std::vector<uint8_t> CompositeLayers(const BUPng::Image& base, const std::vector<TextureLayer>& layers)
{
    if (base.rgba.size() != size_t(base.width) * base.height * 4)
        throw std::runtime_error("Layer base image has an unexpected pixel count.");
    std::vector<const TextureLayer*> visible;
    for (const TextureLayer& layer : layers)
        if (layer.visible && layer.opacity > 0)
            visible.push_back(&layer);
    std::vector<uint8_t> out(base.rgba.size());
    const uint32_t bands = std::clamp(std::thread::hardware_concurrency(), 1u, std::max(1u, base.height));
    std::vector<std::future<void>> work;
    for (uint32_t band = 0; band < bands; ++band)
        work.push_back(std::async(std::launch::async, CompositeRows, std::cref(base), std::cref(visible),
            base.height * band / bands, base.height * (band + 1) / bands, out.data()));
    for (auto& task : work)
        task.get();
    return out;
}
