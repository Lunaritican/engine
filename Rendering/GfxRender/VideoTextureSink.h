/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <boost/shared_ptr.hpp>
#include <boost/function.hpp>
#include <boost/noncopyable.hpp>
#include "GfxBase/TextureProxyBase.h"

namespace RBX {
namespace Graphics {

class Device;
class Texture;
class VideoTextureSink : boost::noncopyable {
public:
    typedef boost::function<TextureProxyBaseRef (const boost::shared_ptr<Texture>&)> ProxyFactory;
    VideoTextureSink(Device* device, int width, int height, const ProxyFactory& proxyFactory);
    ~VideoTextureSink();
    bool isValid() const { return valid; }
    int width() const { return texWidth; }
    int height() const { return texHeight; }
    TextureProxyBaseRef present(const void* data, unsigned int size, int stride);
    TextureProxyBaseRef currentProxy() const { return proxies[readIndex]; }
    void releaseResources();

private:
    bool createResources();
    Device* device;
    int texWidth;
    int texHeight;
    ProxyFactory proxyFactory;
    boost::shared_ptr<Texture> textures[2];
    TextureProxyBaseRef proxies[2];
    int writeIndex;
    int readIndex;
    bool valid;
    int retryCountdown;
};

} // namespace Graphics
} // namespace RBX