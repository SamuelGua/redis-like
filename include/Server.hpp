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

#endif 