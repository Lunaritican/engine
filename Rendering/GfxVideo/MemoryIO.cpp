/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "gfxvideo/MemoryIO.h"
#include "gfxvideo/FFmpegLoader.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

namespace RBX {
namespace Video {

MemoryIO::MemoryIO()
    : ioContext(0)
    , position(0)
{
}

MemoryIO::~MemoryIO()
{
    close();
}

bool MemoryIO::open(const boost::shared_ptr<const std::string>& bytes, int scratchSize)
{
    close();
    FFmpegLoader& ff = FFmpegLoader::singleton();
    if (!ff.isAvailable())
        return false;
    if (!bytes || bytes->empty())
        return false;
    if (scratchSize < 4096)
        scratchSize = 4096;
    unsigned char* scratch = static_cast<unsigned char*>(ff.fp_av_malloc(scratchSize));
    if (!scratch)
        return false;
    data = bytes;
    position = 0;
    ioContext = ff.fp_avio_alloc_context(scratch, scratchSize, 0, this, &MemoryIO::readPacket, 0, &MemoryIO::seekPacket);
    if (!ioContext) {
        ff.fp_av_free(scratch);
        data.reset();
        return false;
    }
    return true;
}

void MemoryIO::close()
{
    if (ioContext) {
        FFmpegLoader& ff = FFmpegLoader::singleton();
        if (ff.isAvailable()) {
            if (ioContext->buffer)
                ff.fp_av_free(ioContext->buffer);
            ff.fp_avio_context_free(&ioContext);
        }
        ioContext = 0;
    }
    data.reset();
    position = 0;
}

int MemoryIO::readPacket(void* opaque, unsigned char* buf, int bufSize)
{
    MemoryIO* self = static_cast<MemoryIO*>(opaque);
    if (!self || !self->data || bufSize <= 0)
        return AVERROR(EINVAL);
    const size_t total = self->data->size();
    if (self->position >= total)
        return AVERROR_EOF;
    size_t remaining = total - self->position;
    size_t toRead = (static_cast<size_t>(bufSize) < remaining) ? static_cast<size_t>(bufSize) : remaining;
    memcpy(buf, self->data->data() + self->position, toRead);
    self->position += toRead;
    return static_cast<int>(toRead);
}

int64_t MemoryIO::seekPacket(void* opaque, int64_t offset, int whence)
{
    MemoryIO* self = static_cast<MemoryIO*>(opaque);
    if (!self || !self->data)
        return AVERROR(EINVAL);
    const int64_t total = static_cast<int64_t>(self->data->size());
    if (whence & AVSEEK_SIZE)
        return total;
    whence &= ~AVSEEK_FORCE;
    int64_t target;
    switch (whence) {
        case SEEK_SET: target = offset; break;
        case SEEK_CUR: target = static_cast<int64_t>(self->position) + offset; break;
        case SEEK_END: target = total + offset; break;
        default: return AVERROR(EINVAL);
    }
    if (target < 0 || target > total)
        return AVERROR(EINVAL);
    self->position = static_cast<size_t>(target);
    return target;
}

} // namespace Video
} // namespace RBX