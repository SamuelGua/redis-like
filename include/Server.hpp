#ifndef SERVER_HPP
#define SERVER_HPP

#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <system_error>
#include <iostream>
#include <fcntl.h>
#include <vector>
#include <sys/epoll.h>
#include <memory>

#include "Conn.hpp"

#define MAX_EVENTS 10

class Server
{
    private:
        int epfd = -1;
        int sockfd = -1;
        struct sockaddr_in addr = {};
        struct epoll_event ev = {};
        struct epoll_event events[MAX_EVENTS] = {};
        std::vector<std::unique_ptr<Conn>> clients;
        
        
        public:
        void update_epoll(Conn &conn);
        void handle_write(Conn &conn);
        void handle_read(Conn &conn);
        
        Server();
        ~Server();
        
        int get_epfd() { return epfd; }
        int get_sockfd() { return sockfd; }
        struct epoll_event *get_events() { return events; }
        uint32_t get_event(int number) { return events[number].events; }

        Conn *get_client(int fd) {
            if (fd < 0 || (size_t)fd >= clients.size()) return nullptr;
            return clients[fd].get();
        }

        void add_client(int fd) {
            if ((size_t)fd >= clients.size())
                clients.resize(fd + 1);
            clients[fd] = std::make_unique<Conn>(fd);
        }

        void remove_client(int fd) {
            if (fd >= 0 && (size_t)fd < clients.size())
                clients[fd].reset();
        }

        struct sockaddr_in  &get_addr() { return addr; }

        void new_connection();
        void handle_events(int c_fd, uint32_t c_ev);
        
        static void fd_set_nonblock(int fd);
    };

Server::Server()
{
    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd == -1) {
        std::cerr << strerror(errno) << std::endl;
        exit(EXIT_FAILURE);
    }

    // a approfondir
    int val = 1;
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val));
    fd_set_nonblock(sockfd);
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

    epfd = epoll_create1(0);
    if (epfd == -1) {
        perror("epoll_create1");
        exit(EXIT_FAILURE);
    }

    ev.events = EPOLLIN | EPOLLET;
    ev.data.fd = sockfd;
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, sockfd, &ev) == -1) {
        perror("epoll_ctl: listen_sock");
        exit(EXIT_FAILURE);
    }
}

Server::~Server()
{
}

void Server::new_connection() {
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
        if (epoll_ctl(epfd, EPOLL_CTL_ADD, conn_sock, &ev) == -1) {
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
}

void Server::handle_events(int c_fd, uint32_t c_ev) {
    Conn *conn_ptr = clients[c_fd].get();
    if (!conn_ptr) {
        return;
    }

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

void Server::update_epoll(Conn &conn) {
    struct epoll_event ev_config{};
    ev_config.events = EPOLLET | EPOLLRDHUP;
    if (conn.want_read)  ev_config.events |= EPOLLIN;
    if (conn.want_write) ev_config.events |= EPOLLOUT;
    ev_config.data.fd = conn.fd;
    if (epoll_ctl(epfd, EPOLL_CTL_MOD, conn.fd, &ev_config) == -1) {
        perror("epoll_ctl MOD");
    }
}

// =========================

const size_t k_max_msg = 4096; 

static void buf_append(Buffer *buf, const uint8_t *data, size_t len) {
    if (buf->free_tail() < len) {
        size_t sz = buf->size();

        if (buf->free_tail() + buf->free_head() >= len) {
            // Compact : décaler data vers le début
            memmove(buf->storage.get(), buf->storage.get() + buf->data_begin, sz);
        } else {
            // Realloc : doubler la taille
            size_t new_cap = std::max(buf->capacity * 2, buf->capacity + len);
            auto new_storage = std::make_unique<uint8_t[]>(new_cap);
            memcpy(new_storage.get(), buf->storage.get() + buf->data_begin, sz);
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

// =========================

// checer les erreurs
void Server::handle_read(Conn &conn) {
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
        update_epoll(conn);  // ✅ active EPOLLOUT
    }
}

void Server::handle_write(Conn &conn) {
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
        update_epoll(conn);
    }
}

void Server::fd_set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

#endif 