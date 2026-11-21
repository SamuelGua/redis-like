#ifndef CONN_HPP
#define CONN_HPP

#define MAX_EVENTS 10

#include <memory>


struct Buffer {
    std::unique_ptr<uint8_t[]> storage;
    size_t capacity = 0;
    size_t data_begin = 0;
    size_t data_end = 0;

    size_t size()      const { return data_end - data_begin; }
    size_t free_tail() const { return capacity - data_end; }
    size_t free_head() const { return data_begin; }
    uint8_t *data()          { return storage.get() + data_begin; }
    
    static void buf_consume(Buffer &buf, size_t n);
    static void buf_append(Buffer &buf, const uint8_t *data, size_t len); 
};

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


struct Conn {
    int fd = -1;

    bool want_read = false;
    bool want_write = false;
    bool want_close = false;

    Buffer incoming;
    Buffer outgoing;
    uint8_t read_buf[64 * 1024];

    explicit Conn(int connfd) : fd(connfd) {}
    Conn(const Conn&) = delete;
    Conn& operator=(const Conn&) = delete;
    Conn(Conn&&) = default;
    Conn& operator=(Conn&&) = default;
};


#endif