/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "gfxvideo/FrameBufferPool.h"
#include <boost/bind.hpp>
#include <stdlib.h>

namespace RBX {
namespace Video {

namespace {

const size_t kAlignment = 32;
unsigned char* allocAligned(size_t bytes)
{
#ifdef _WIN32
    return static_cast<unsigned char*>(_aligned_malloc(bytes, kAlignment));
#else
    void* p = 0;
    if (posix_memalign(&p, kAlignment, bytes) != 0)
        return 0;
    return static_cast<unsigned char*>(p);
#endif
}

void freeAligned(unsigned char* p)
{
    if (!p)
        return;
#ifdef _WIN32
    _aligned_free(p);
#else
    free(p);
#endif
}

} // anonymous namespace

boost::shared_ptr<FrameBufferPool> FrameBufferPool::create(size_t maxBuffers)
{
    return boost::shared_ptr<FrameBufferPool>(new FrameBufferPool(maxBuffers));
}

FrameBufferPool::FrameBufferPool(size_t maxBuffers) : maxBuffers(maxBuffers ? maxBuffers : 1)
    , live(0)
{
}

FrameBufferPool::~FrameBufferPool()
{
    boost::mutex::scoped_lock lock(mutex);
    for (size_t i = 0; i < free_.size(); ++i)
        freeAligned(free_[i].data);
    free_.clear();
}

FrameBufferPool::BufferRef FrameBufferPool::rent(int width, int height)
{
    if (width <= 0 || height <= 0)
        return BufferRef();
    const size_t needed = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    Slab slab;
    slab.data = 0;
    slab.capacity = 0;
    {
        boost::mutex::scoped_lock lock(mutex);
        if (live >= maxBuffers)
            return BufferRef();
        for (size_t i = 0; i < free_.size(); ++i) {
            if (free_[i].capacity >= needed) {
                slab = free_[i];
                free_.erase(free_.begin() + i);
                break;
            }
        }
        if (!slab.data) {
            for (size_t i = 0; i < free_.size(); ++i)
                freeAligned(free_[i].data);
            free_.clear();
        }
        ++live;
    }
    if (!slab.data) {
        slab.data = allocAligned(needed);
        if (!slab.data) {
            boost::mutex::scoped_lock lock(mutex);
            --live;
            return BufferRef();
        }
        slab.capacity = needed;
    }

    Buffer* buf = new Buffer();
    buf->data = slab.data;
    buf->capacity = slab.capacity;
    buf->width = width;
    buf->height = height;
    buf->stride = width * 4;
    buf->pts = 0.0;
    buf->generation = 0;
    return BufferRef(buf, boost::bind(&FrameBufferPool::returnToPool, boost::weak_ptr<FrameBufferPool>(shared_from_this()), _1));
}

void FrameBufferPool::returnToPool(const boost::weak_ptr<FrameBufferPool>& weakPool, Buffer* buf)
{
    if (!buf)
        return;
    boost::shared_ptr<FrameBufferPool> pool = weakPool.lock();
    if (pool) {
        pool->reclaim(buf);
    } else {
        freeAligned(buf->data);
        delete buf;
    }
}

void FrameBufferPool::reclaim(Buffer* buf)
{
    {
        boost::mutex::scoped_lock lock(mutex);
        Slab slab;
        slab.data = buf->data;
        slab.capacity = buf->capacity;
        free_.push_back(slab);
        if (live > 0)
            --live;
    }
    delete buf;
}

size_t FrameBufferPool::liveCount() const
{
    boost::mutex::scoped_lock lock(mutex);
    return live;
}

} // namespace Video
} // namespace RBX