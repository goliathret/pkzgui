#pragma once
#include "BaseUtils/BUPng.h"
#include <cstdint>
#include <string>
#include <vector>

enum class LayerBlend
{
    Normal,
    Multiply,
    Screen,
    Overlay,
    Add,
};

constexpr const char* kLayerBlendNames[] = {"Normal", "Multiply", "Screen", "Overlay", "Add"};

struct TextureLayer
{
    enum class Kind
    {
        Image,
        Color,
        Adjust,
    };

    Kind kind = Kind::Image;
    std::string name;
    bool visible = true;
    LayerBlend blend = LayerBlend::Normal;
    float opacity = 1.0f;
    BUPng::Image image;
    float scale = 1.0f;
    float offset[2] = {0.0f, 0.0f};
    float color[3] = {1.0f, 1.0f, 1.0f};
    float hue = 0.0f;
    float saturation = 0.0f;
    float brightness = 0.0f;
};

std::vector<uint8_t> CompositeLayers(const BUPng::Image& base, const std::vector<TextureLayer>& layers);
