#include "Conn.hpp"
#include <string.h>

void Buffer::buf_consume(Buffer &buf, size_t n) {
    buf.data_begin += n;
    if (buf.data_begin == buf.data_end) {
        buf.data_begin = 0;
        buf.data_end = 0;
    }
}

void Buffer::buf_append(Buffer &buf, const uint8_t *data, size_t len) {
    if (buf.free_tail() < len) {
        size_t sz = buf.size();
        if (sz == 0) {
            auto new_storage = std::make_unique<uint8_t[]>(len);
            buf.storage = std::move(new_storage);
            buf.capacity = len;
        } else if (buf.free_tail() + buf.free_head() >= len) {
                memmove(buf.storage.get(), buf.storage.get() + buf.data_begin, sz);
        } else {
            // Realloc : doubler la taille
            size_t new_cap = std::max(buf.capacity * 2, buf.capacity + len);
            auto new_storage = std::make_unique<uint8_t[]>(new_cap);
            memcpy(new_storage.get(), buf.storage.get() + buf.data_begin, sz);
            buf.storage = std::move(new_storage);
            buf.capacity = new_cap;
        }

        buf.data_begin = 0;
        buf.data_end = sz;
    }
    memcpy(buf.storage.get() + buf.data_end, data, len);
    buf.data_end += len;
}