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
#include <memory>
#include <liburing.h>


#include "Conn.hpp"
#include "Database.hpp"


enum class OpType { ACCEPT, READ, WRITE, CLOSE};

struct IoRequest {
    OpType type;
    Conn *conn;
};

class Server
{
    private:
        int epfd = -1;
        int sockfd = -1;
        struct sockaddr_in addr = {};
        Database cmdHandler;
        
        public:
        Server();
        ~Server();
        
        struct io_uring ring;        
        std::vector<std::unique_ptr<Conn>> clients;
        void submit_accept();
        void submit_read(Conn &conn);
        void submit_write(Conn &conn);
        bool excute(Conn &conn) { return cmdHandler.execute(conn); }
        struct io_uring_sqe *get_sqe();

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

    if (io_uring_queue_init(256, &ring, 0) < 0) {
        perror("io_uring_queue_init");
        exit(EXIT_FAILURE);
    }

}

Server::~Server()
{
}

void Server::new_connection() {

}

void Server::fd_set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}


void Server::submit_accept() {
    struct io_uring_sqe *sqe = get_sqe();
    IoRequest *req = new IoRequest{OpType::ACCEPT, nullptr};

    io_uring_prep_accept(sqe, sockfd, nullptr, nullptr, 0);
    io_uring_sqe_set_data(sqe, req);
}

void Server::submit_read(Conn &conn) {
    struct io_uring_sqe *sqe = get_sqe();
    IoRequest *req = new IoRequest{OpType::READ, &conn};

    io_uring_prep_recv(sqe, conn.fd, conn.read_buf, sizeof(conn.read_buf), 0);
    io_uring_sqe_set_data(sqe, req);
}

void Server::submit_write(Conn &conn) {
    struct io_uring_sqe *sqe = get_sqe();
    IoRequest *req = new IoRequest{OpType::WRITE, &conn};

    io_uring_prep_send(sqe, conn.fd, conn.outgoing.data(), conn.outgoing.size(), 0);
    io_uring_sqe_set_data(sqe, req);
}

struct io_uring_sqe *Server::get_sqe() {
    struct io_uring_sqe *sqe = io_uring_get_sqe(&ring);
    if (!sqe) {
        io_uring_submit(&ring);
        sqe = io_uring_get_sqe(&ring);
    }
    return sqe;
}

#endif 