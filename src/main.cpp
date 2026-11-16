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
    while (true) {
        int nfds = epoll_wait(server.get_epfd(), server.get_events(), MAX_EVENTS, -1);
        if (nfds == -1) {
            perror("epoll_wait");
            exit(EXIT_FAILURE);
        }

        for (int n = 0; n < nfds; ++n) {
            int c_fd = server.get_events()[n].data.fd;
            uint32_t c_ev = server.get_event(n);
            if (c_ev & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
                close(c_fd);
                server.remove_client(c_fd); 
                continue;
            }

            if (c_fd == server.get_sockfd()) {
                server.new_connection(); 
            } else {
                server.handle_events(c_fd, c_ev);
            }
        }
    }
    return 0;
}
