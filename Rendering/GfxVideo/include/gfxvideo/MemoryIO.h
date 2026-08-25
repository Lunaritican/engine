/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <string>
#include <stdint.h>
#include <boost/shared_ptr.hpp>
#include <boost/noncopyable.hpp>

struct AVIOContext;

namespace RBX {
namespace Video {

class MemoryIO : boost::noncopyable {
public:
    MemoryIO();
    ~MemoryIO();
    bool open(const boost::shared_ptr<const std::string>& bytes, int scratchSize = 32768);
    AVIOContext* context() const { return ioContext; }
    void close();
    size_t size() const { return data ? data->size() : 0; }

private:
    static int readPacket(void* opaque, unsigned char* buf, int bufSize);
    static int64_t seekPacket(void* opaque, int64_t offset, int whence);
    boost::shared_ptr<const std::string> data;
    AVIOContext* ioContext;
    size_t position;
};

} // namespace Video
} // namespace RBX