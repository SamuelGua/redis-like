CXX      := g++
CXXFLAGS := -std=c++17 -Iinclude -O3\
            -Wall -Wextra -Werror \
            -Wshadow \
            -Wpedantic -Wnon-virtual-dtor \
            -Wcast-align -Wunused -Woverloaded-virtual \
            -Wnull-dereference 

CC       := gcc
CFLAGS   := -Wall -Wextra -Werror -O3

SANFLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer

SERVER   := server

all: $(SERVER)

$(SERVER): src/main.cpp include/Conn.hpp include/Server.hpp
	$(CXX) $(CXXFLAGS) src/main.cpp -o $@


# Build avec sanitizers (ASan + UBSan) pour la chasse aux bugs
san: CXXFLAGS += $(SANFLAGS)
san: clean $(SERVER)

clean:
	rm -f $(SERVER) a.out

re: clean all

.PHONY: all clean re san