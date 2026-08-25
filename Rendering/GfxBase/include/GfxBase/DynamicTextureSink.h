/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include "GfxBase/TextureProxyBase.h"

namespace RBX {

class DynamicTextureSink {
public:
    virtual ~DynamicTextureSink() {}
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual TextureProxyBaseRef update(const void* data, unsigned int size, int stride) = 0;
    virtual TextureProxyBaseRef current() const = 0;
};

} // namespace RBX