#include "protocol/ring_buffer.hpp"
#include <cstring>
#include <algorithm>

namespace gateway {

RingBuffer::RingBuffer(size_t capacity) : buffer_(capacity) {}

size_t RingBuffer::Write(const uint8_t* data, size_t len) {
   if (data == nullptr || len == 0 ||size_== Capacity()) {
        return 0;
    }

   size_t to_write = std::min(len, WritableBytes());

   size_t size_left = buffer_.size() - write_pos_;
   if (size_left>= to_write) {
         std::memcpy(&buffer_[write_pos_], data, to_write);
    } else {
         std::memcpy(&buffer_[write_pos_], data, size_left);
         std::memcpy(&buffer_[0], data + size_left, to_write - size_left);
   }
   write_pos_ = (write_pos_ + to_write) % buffer_.size();
   size_ += to_write;
   return to_write;
}

bool RingBuffer::Peek(uint8_t* out, size_t len, size_t offset) const {
    if (offset > size_ || len > size_ - offset) {
        return false;
    }
    if (len == 0) {
        return true;
    }
    if (out == nullptr) {
        return false;
    }
    size_t start = (read_pos_ + offset) % buffer_.size();
    for (size_t i = 0; i < len; ++i) {
        out[i] = buffer_[(start + i) % buffer_.size()];
    }
    return true;
}

void RingBuffer::Consume(size_t len) {
   size_t to_consume = std::min(len, size_);
   if (to_consume == 0) {
       return;
   }
   read_pos_ = (read_pos_ + to_consume) % buffer_.size();
   size_ -= to_consume;
}

void RingBuffer::Clear() {
    read_pos_ = 0;
    write_pos_ = 0;
    size_ = 0;
}

size_t RingBuffer::ReadableBytes() const {
    return size_;
}

size_t RingBuffer::WritableBytes() const {
    return buffer_.size() - size_;
}

size_t RingBuffer::Capacity() const {
    return buffer_.size();
}

}  // namespace gateway
