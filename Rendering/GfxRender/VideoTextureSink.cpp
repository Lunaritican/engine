/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "stdafx.h"
#include "VideoTextureSink.h"
#include "GfxCore/Device.h"
#include "GfxCore/Texture.h"
#include <vector>
#include <string.h>

namespace RBX {
namespace Graphics {

namespace {

const unsigned int kBytesPerTexel = 4;
const int kRetryIntervalFrames = 30;

} // anonymous namespace

VideoTextureSink::VideoTextureSink(Device* device, int width, int height, const ProxyFactory& proxyFactory)
    : device(device)
    , texWidth(width)
    , texHeight(height)
    , proxyFactory(proxyFactory)
    , writeIndex(0)
    , readIndex(0)
    , valid(false)
    , retryCountdown(0)
{
    if (!device || width <= 0 || height <= 0 || !proxyFactory)
        return;
    valid = createResources();
    if (!valid)
        retryCountdown = kRetryIntervalFrames;
}

VideoTextureSink::~VideoTextureSink()
{
    releaseResources();
}

bool VideoTextureSink::createResources()
{
    for (int i = 0; i < 2; ++i) {
        textures[i] = device->createTexture(Texture::Type_2D, Texture::Format_RGBA8, static_cast<unsigned int>(texWidth), static_cast<unsigned int>(texHeight), 1, 1, Texture::Usage_Dynamic);
        if (!textures[i]) {
            for (int j = 0; j < 2; ++j) {
                textures[j].reset();
                proxies[j] = TextureProxyBaseRef();
            }
            return false;
        }
        proxies[i] = proxyFactory(textures[i]);
        if (!proxies[i]) {
            for (int j = 0; j < 2; ++j) {
                textures[j].reset();
                proxies[j] = TextureProxyBaseRef();
            }
            return false;
        }
    }
    writeIndex = 0;
    readIndex = 0;
    return true;
}

void VideoTextureSink::releaseResources()
{
    for (int i = 0; i < 2; ++i) {
        proxies[i] = TextureProxyBaseRef();
        textures[i].reset();
    }
    writeIndex = 0;
    readIndex = 0;
    valid = false;
    retryCountdown = 0;
}

TextureProxyBaseRef VideoTextureSink::present(const void* data, unsigned int size, int stride)
{
    if (!data || stride <= 0)
        return TextureProxyBaseRef();
    if (!valid) {
        if (!device)
            return TextureProxyBaseRef();
        if (retryCountdown > 0) {
            --retryCountdown;
            return TextureProxyBaseRef();
        }
        valid = createResources();
        if (!valid) {
            retryCountdown = kRetryIntervalFrames;
            return TextureProxyBaseRef();
        }
    }
    const unsigned int dstPitch = static_cast<unsigned int>(texWidth) * kBytesPerTexel;
    const unsigned int required = dstPitch * static_cast<unsigned int>(texHeight);
    if (size < required || static_cast<unsigned int>(stride) < dstPitch)
        return TextureProxyBaseRef();
    const boost::shared_ptr<Texture>& target = textures[writeIndex];
    const TextureRegion region(0, 0, static_cast<unsigned int>(texWidth), static_cast<unsigned int>(texHeight));
    const unsigned char* src = static_cast<const unsigned char*>(data);
    if (target->supportsLocking()) {
        Texture::LockResult lock = target->lock(0, 0, region);
        if (lock.data) {
            unsigned char* dst = static_cast<unsigned char*>(lock.data);
            if (lock.rowPitch == dstPitch && static_cast<unsigned int>(stride) == dstPitch) {
                memcpy(dst, src, required);
            } else {
                for (int y = 0; y < texHeight; ++y)
                    memcpy(dst + static_cast<size_t>(y) * lock.rowPitch, src + static_cast<size_t>(y) * static_cast<size_t>(stride), dstPitch);
            }
            target->unlock(0, 0);
        } else {
            return proxies[readIndex];
        }
    } else {
        if (static_cast<unsigned int>(stride) == dstPitch) {
            target->upload(0, 0, region, src, required);
        } else {
            std::vector<unsigned char> packed(required);
            for (int y = 0; y < texHeight; ++y)
                memcpy(&packed[static_cast<size_t>(y) * dstPitch], src + static_cast<size_t>(y) * static_cast<size_t>(stride), dstPitch);
            target->upload(0, 0, region, &packed[0], required);
        }
    }
    target->commitChanges();
    readIndex = writeIndex;
    writeIndex = 1 - writeIndex;
    return proxies[readIndex];
}

} // namespace Graphics
} // namespace RBX