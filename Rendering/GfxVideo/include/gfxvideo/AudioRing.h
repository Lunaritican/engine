/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <vector>
#include <boost/thread/mutex.hpp>
#include <boost/noncopyable.hpp>

namespace RBX {
namespace Video {

class AudioRing : boost::noncopyable {
public:
    explicit AudioRing(size_t capacitySamples);
    size_t write(const float* src, size_t count);
    size_t readOrSilence(float* dst, size_t count);
    size_t available() const;
    size_t capacity() const { return buffer.size(); }
    void clear();

private:
    mutable boost::mutex mutex;
    std::vector<float> buffer;
    size_t head;
    size_t tail;
};

} // namespace Video
} // namespace RBX