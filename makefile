CXX      := g++
CXXFLAGS := -std=c++17 -Iinclude -O3\
            -Wall -Wextra  \
            -Wshadow -Wunused\
            -Wpedantic -Wnon-virtual-dtor \
            -Wcast-align -Woverloaded-virtual \

LDFLAGS += -luring

SANFLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer

SERVER   := server

all: $(SERVER)

$(SERVER): src/main.cpp include/Conn.hpp include/Server.hpp
	$(CXX) $(CXXFLAGS) src/main.cpp $(LDFLAGS) -o $@ 


# Build avec sanitizers (ASan + UBSan) pour la chasse aux bugs
san: CXXFLAGS += $(SANFLAGS)
san: clean $(SERVER)

clean:
	rm -f $(SERVER) a.out

re: clean all

.PHONY: all clean re san