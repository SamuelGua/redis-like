#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <err.h>
#include <system_error>
#include <iostream>
#include <cassert>
#include <fcntl.h>
#include <vector>
#include <sys/epoll.h>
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
};


struct Conn {
    int fd = -1;

    bool want_read = false;
    bool want_write = false;
    bool want_close = false;

    Buffer incoming;
    Buffer outgoing;

    explicit Conn(int fd) : fd(fd) {}
    Conn(const Conn&) = delete;
    Conn& operator=(const Conn&) = delete;
    Conn(Conn&&) = default;
    Conn& operator=(Conn&&) = default;
};

static int g_epollfd = -1;


static void update_epoll(Conn *conn) {
    struct epoll_event ev{};
    ev.events = EPOLLET | EPOLLRDHUP;
    if (conn->want_read)  ev.events |= EPOLLIN;
    if (conn->want_write) ev.events |= EPOLLOUT;
    ev.data.fd = conn->fd;
    if (epoll_ctl(g_epollfd, EPOLL_CTL_MOD, conn->fd, &ev) == -1) {
        perror("epoll_ctl MOD");
    }
}

static void fd_set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

const size_t k_max_msg = 4096; 
#define MAX_EVENTS 10

static void buf_append(Buffer *buf, const uint8_t *data, size_t len) {
    if (buf->free_tail() < len) {
        size_t sz = buf->size();

        if (buf->free_tail() + buf->free_head() >= len) {
            // Compact : décaler data vers le début
            memmove(buf->storage.get(),
                    buf->storage.get() + buf->data_begin,
                    sz);
        } else {
            // Realloc : doubler la taille
            size_t new_cap = std::max(buf->capacity * 2,
                                       buf->capacity + len);
            auto new_storage = std::make_unique<uint8_t[]>(new_cap);
            memcpy(new_storage.get(),
                   buf->storage.get() + buf->data_begin,
                   sz);
            buf->storage = std::move(new_storage);  // ← RAII, delete auto
            buf->capacity = new_cap;
        }

        buf->data_begin = 0;
        buf->data_end = sz;
    }
    memcpy(buf->storage.get() + buf->data_end, data, len);
    buf->data_end += len;
}

// remove from the front
static void buf_consume(Buffer *buf, size_t n) {
    buf->data_begin += n;
    if (buf->data_begin == buf->data_end) {
        buf->data_begin = 0;
        buf->data_end = 0;
    }
}

static bool try_one_request(Conn &conn) {
    // 3. Try to parse the accumulated buffer.
    // Protocol: message header
    if (conn.incoming.size() < 4) {
        return false;   // want read
    }
    uint32_t len = 0;
    memcpy(&len, conn.incoming.data(), 4);
    if (len > k_max_msg) {  // protocol error
        conn.want_close = true;
        return false;   // want close
    }
    // Protocol: message body
    if (4 + len > conn.incoming.size()) {
        return false;   // want read
    }
    const uint8_t *request = conn.incoming.data() + 4;
    // 4. Process the parsed message.
    // ...
    // generate the response (echo)
    buf_append(&conn.outgoing, (const uint8_t *)&len, 4);
    buf_append(&conn.outgoing, request, len);
    // 5. Remove the message from `Conn::incoming`.
    buf_consume(&conn.incoming, 4 + len);
    return true;        // success
}

// checer les erreurs
static void handle_read(Conn &conn) {
    while (true) {
        uint8_t buf[64 * 1024];
        ssize_t rv = read(conn.fd, buf, sizeof(buf));
        if (rv > 0) {
            buf_append(&conn.incoming, buf, (size_t)rv);
        } else if (rv == 0) {
            conn.want_close = true;
            return;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;  // tout lu
        } else if (errno == EINTR) {
            continue;
        } else {
            conn.want_close = true;
            return;
        }
    }

    while (try_one_request(conn)) {}

        if (conn.outgoing.size() > 0 && !conn.want_write) {
            conn.want_write = true;
        update_epoll(&conn);  // ✅ active EPOLLOUT
    }
}

static void handle_write(Conn &conn) {
    while (conn.outgoing.size() > 0) {
        ssize_t rv = write(conn.fd, conn.outgoing.data(), conn.outgoing.size());
        if (rv > 0) {
            buf_consume(&conn.outgoing, (size_t)rv);
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return;  // réessayera au prochain EPOLLOUT
        } else if (errno == EINTR) {
            continue;
        } else {
            conn.want_close = true;
            return;
        }
    }
    // Tout envoyé → désactive EPOLLOUT
    if (conn.want_write) {
        conn.want_write = false;
        update_epoll(&conn);
    }
}

int main () {
    int sockfd = -1;
    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd == -1) {
        return (1);
    }

    // a approfondir
    int val = 1;
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val));
    fd_set_nonblock(sockfd);
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(1234);
    addr.sin_addr.s_addr = htonl(0);

    if (bind(sockfd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr))) {
        close(sockfd);
        std::cerr << strerror(errno) << std::endl;
        exit(EXIT_FAILURE);
    } 

    if (listen(sockfd, SOMAXCONN)) {
        close(sockfd);
        std::cerr << strerror(errno) << std::endl;
        exit(EXIT_FAILURE);
    }

    struct epoll_event ev{}, events[MAX_EVENTS];

    g_epollfd = epoll_create1(0);
    if (g_epollfd == -1) {
        perror("epoll_create1");
        exit(EXIT_FAILURE);
    }

    ev.events = EPOLLIN | EPOLLET;
    ev.data.fd = sockfd;
    if (epoll_ctl(g_epollfd, EPOLL_CTL_ADD, sockfd, &ev) == -1) {
        perror("epoll_ctl: listen_sock");
        exit(EXIT_FAILURE);
    }
    std::vector<std::unique_ptr<Conn>> clients;
    while (true) {
        int nfds = epoll_wait(g_epollfd, events, MAX_EVENTS, -1);
        if (nfds == -1) {
            perror("epoll_wait");
            exit(EXIT_FAILURE);
        }

        for (int n = 0; n < nfds; ++n) {
            int c_fd = events[n].data.fd;
            uint32_t c_ev = events[n].events;
            if (c_ev & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
                close(c_fd);
                clients[c_fd].reset(); 
                continue;
            }

            if (c_fd == sockfd) {
                while(true) {
                    socklen_t addrlen = sizeof(addr);
                    int conn_sock = accept(sockfd, reinterpret_cast<struct sockaddr *>(&addr), &addrlen);
                    if (conn_sock == -1) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) break;  // queue vide
                        perror("accept");
                        break;
                    }
                    fd_set_nonblock(conn_sock);
                    ev.events = EPOLLIN | EPOLLET;
                    ev.data.fd = conn_sock;
                    if (epoll_ctl(g_epollfd, EPOLL_CTL_ADD, conn_sock, &ev) == -1) {
                        perror("epoll_ctl: ADD");
                        close(conn_sock);
                        continue;
                    }
                    if ((size_t)conn_sock >= clients.size()) {
                        clients.resize(conn_sock + 1);
                    }
                    clients[conn_sock] = std::make_unique<struct Conn>(conn_sock);
                    clients[conn_sock]->want_read = true;
                }
            } else {
            
                Conn *conn_ptr = clients[c_fd].get();
                if (!conn_ptr) continue;
                Conn &conn = *conn_ptr;

                if (c_ev & EPOLLIN) {
                    handle_read(conn);
                }
                if (c_ev & EPOLLOUT) {
                    handle_write(conn);
                }
                
                if (conn.want_close) {
                    close(conn.fd);
                    clients[conn.fd].reset();
                }
            }
        }
    }
    return 0;
}
