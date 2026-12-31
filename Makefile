CXX      ?= clang++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic -MMD -MP -Isrc

SDL_CFLAGS := $(shell sdl2-config --cflags)
SDL_LIBS   := $(shell sdl2-config --libs)

TARGET := mood_doom
BUILD_DIR := build

SRCS := \
	src/main.cpp \
	src/wad/wad.cpp \
	src/wad/doom_assets.cpp \
	src/world/map_loader.cpp \
	src/world/procedural_map.cpp \
	src/render/framebuffer.cpp \
	src/render/renderer.cpp \
	src/render/automap.cpp \
	src/render/hud.cpp \
	src/sound/mixer.cpp \
	src/sound/mus_parser.cpp \
	src/sound/music.cpp \
	src/sound/music_backends.cpp \
	src/game/game.cpp \
	src/platform/sdl_platform.cpp

OBJS := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(OBJS) -o $@ $(SDL_LIBS)

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(SDL_CFLAGS) -c $< -o $@

-include $(DEPS)

test: $(TARGET)
	./$(TARGET) --smoke-test --dump-tics 45

clean:
	rm -rf $(BUILD_DIR) $(TARGET)
