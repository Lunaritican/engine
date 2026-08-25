/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <vector>
#include <boost/shared_ptr.hpp>
#include <boost/weak_ptr.hpp>
#include <boost/enable_shared_from_this.hpp>
#include <boost/thread/mutex.hpp>
#include <boost/noncopyable.hpp>

namespace RBX {
namespace Video {

class FrameBufferPool : public boost::enable_shared_from_this<FrameBufferPool>, boost::noncopyable {
public:
    struct Buffer {
        unsigned char* data;
        size_t capacity;
        int width;
        int height;
        int stride;
        double pts;
        unsigned generation;
    };

    typedef boost::shared_ptr<Buffer> BufferRef;
    static boost::shared_ptr<FrameBufferPool> create(size_t maxBuffers);
    ~FrameBufferPool();
    BufferRef rent(int width, int height);
    size_t liveCount() const;

private:
    explicit FrameBufferPool(size_t maxBuffers);
    struct Slab {
        unsigned char* data;
        size_t capacity;
    };
    static void returnToPool(const boost::weak_ptr<FrameBufferPool>& weakPool, Buffer* buf);
    void reclaim(Buffer* buf);
    mutable boost::mutex mutex;
    std::vector<Slab> free_;
    size_t maxBuffers;
    size_t live;
};

} // namespace Video
} // namespace RBX