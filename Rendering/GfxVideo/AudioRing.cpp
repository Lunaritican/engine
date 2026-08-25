/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "gfxvideo/AudioRing.h"
#include <string.h>

namespace RBX {
namespace Video {

AudioRing::AudioRing(size_t capacitySamples)
    : buffer(capacitySamples + 1)
    , head(0)
    , tail(0)
{
}

size_t AudioRing::write(const float* src, size_t count)
{
    if (!src || count == 0)
        return 0;
    boost::mutex::scoped_lock lock(mutex);
    const size_t size = buffer.size();
    const size_t used = (tail >= head) ? (tail - head) : (size - head + tail);
    const size_t freeSlots = size - 1 - used;
    const size_t toWrite = (count < freeSlots) ? count : freeSlots;
    if (toWrite == 0)
        return 0;
    const size_t firstChunk = (toWrite < size - tail) ? toWrite : (size - tail);
    memcpy(&buffer[tail], src, firstChunk * sizeof(float));
    const size_t remainder = toWrite - firstChunk;
    if (remainder > 0)
        memcpy(&buffer[0], src + firstChunk, remainder * sizeof(float));
    tail = (tail + toWrite) % size;
    return toWrite;
}

size_t AudioRing::readOrSilence(float* dst, size_t count)
{
    if (!dst || count == 0)
        return 0;
    boost::mutex::scoped_lock lock(mutex);
    const size_t size = buffer.size();
    const size_t used = (tail >= head) ? (tail - head) : (size - head + tail);
    const size_t toRead = (count < used) ? count : used;
    if (toRead > 0) {
        const size_t firstChunk = (toRead < size - head) ? toRead : (size - head);
        memcpy(dst, &buffer[head], firstChunk * sizeof(float));
        const size_t remainder = toRead - firstChunk;
        if (remainder > 0)
            memcpy(dst + firstChunk, &buffer[0], remainder * sizeof(float));
        head = (head + toRead) % size;
    }
    if (toRead < count)
        memset(dst + toRead, 0, (count - toRead) * sizeof(float));
    return toRead;
}

size_t AudioRing::available() const
{
    boost::mutex::scoped_lock lock(mutex);
    const size_t size = buffer.size();
    return (tail >= head) ? (tail - head) : (size - head + tail);
}

void AudioRing::clear()
{
    boost::mutex::scoped_lock lock(mutex);
    head = 0;
    tail = 0;
}

} // namespace Video
} // namespace RBX