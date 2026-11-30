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