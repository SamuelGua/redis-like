CXX      := g++
CXXFLAGS := -std=c++17 -Iinclude -O3 \
            -Wall -Wextra \
            -Wshadow -Wunused \
            -Wpedantic -Wnon-virtual-dtor \
            -Wcast-align -Woverloaded-virtual
DEPFLAGS := -MMD -MP
LDFLAGS  := -luring
SANFLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer

SERVER   := server
SRCS     := src/main.cpp \
            src/class/Conn.cpp \
            src/class/Database.cpp \
            src/class/Server.cpp

BUILD    := build
OBJS     := $(SRCS:%.cpp=$(BUILD)/%.o)
DEPS     := $(OBJS:.o=.d)

all: $(SERVER)

$(SERVER): $(OBJS)
	$(CXX) $(CXXFLAGS) $^ $(LDFLAGS) -o $@

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $@

# Build avec sanitizers (ASan + UBSan) pour la chasse aux bugs
san: CXXFLAGS += $(SANFLAGS)
san: LDFLAGS  += $(SANFLAGS)
san: clean $(SERVER)

clean:
	rm -rf $(BUILD) $(SERVER) a.out

re: clean
	$(MAKE) all

-include $(DEPS)

.PHONY: all clean re san