#include <netinet/in.h>
#include <unistd.h>
#include <stdlib.h>
#include <system_error>
#include <iostream>
#include <vector>
#include <sys/epoll.h>
#include <memory>

#include "Server.hpp"

int main () {

    Server server;
    server.submit_accept();
    while (true) {
        struct io_uring_cqe *cqe;
        size_t head;
        size_t count = 0;
        
        io_uring_submit_and_wait(&server.ring, 1);

        io_uring_for_each_cqe(&server.ring, head, cqe) {
            IoRequest *req = (IoRequest *)io_uring_cqe_get_data(cqe);
            int res = cqe->res;
            if (req->type == OpType::ACCEPT) {
                if (res >= 0) {
                    int client_fd = res;
                    // a changer
                    auto conn = std::make_unique<Conn>(client_fd);
                    Conn *ptr = conn.get();
                    if ((size_t)client_fd >= server.clients.size())
                    server.clients.resize(client_fd + 1);
                    server.clients[client_fd] = std::move(conn);
                    //
                    server.submit_read(*ptr); 
                } else {
                    fprintf(stderr, "accept: %s\n", strerror(res));
                }
                server.submit_accept();
            } else if (req->type == OpType::READ) {
                Conn *conn = req->conn;
                if (res > 0) {
                    Buffer::buf_append(conn->incoming, conn->read_buf, res);
                    while(server.excute(*conn)) {}
                        if (conn->outgoing.size() > 0)
                            server.submit_write(*conn);
                        else
                        server.submit_read(*conn);
                    } else {
                        close(conn->fd);
                        server.remove_client(conn->fd);;
                    }
            } else if (req->type == OpType::WRITE) {
                    Conn *conn = req->conn;
                if (res > 0) {
                        Buffer::buf_consume(conn->outgoing, res);
                    if (conn->outgoing.size() > 0)
                        server.submit_write(*conn);
                    else
                        server.submit_read(*conn);
                } else {
                    close(conn->fd);
                    server.remove_client(conn->fd);;
                }
            }
            delete req;
            count++;
        }
        io_uring_cq_advance(&server.ring, count);
    }
    return 0;
}
