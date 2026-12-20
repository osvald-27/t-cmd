CC       := gcc
BASEFLAGS := -std=c11 -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE \
             -Wall -Wextra -Werror -pthread -Iinclude -MMD -MP
CFLAGS   := $(BASEFLAGS) -O2
LDFLAGS  := -pthread

BUILD_DIR := build
TARGET    := $(BUILD_DIR)/t-cmd
PREFIX    := /usr/local/bin

SRCS := src/main.c \
        src/cli.c \
        src/queue.c \
        src/worker.c \
        src/ipc_unix.c \
        src/transports/transport_factory.c \
        src/transports/telnet.c \
        src/transports/http.c \
        src/transports/https.c

OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)

.PHONY: all debug install uninstall clean test

all: $(TARGET)

debug: CFLAGS := $(BASEFLAGS) -g -O0 -DDEBUG
debug: clean $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)
	@echo "[BUILD] Built $(TARGET)"

$(BUILD_DIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

install: $(TARGET)
	install -m 0755 $(TARGET) $(PREFIX)/t-cmd
	@echo "[INSTALL] Installed to $(PREFIX)/t-cmd"

uninstall:
	rm -f $(PREFIX)/t-cmd
	@echo "[UNINSTALL] Removed $(PREFIX)/t-cmd"

test: $(TARGET)
	bash tests/test_runner.sh

clean:
	rm -rf $(BUILD_DIR)
	@echo "[CLEAN] Removed $(BUILD_DIR)"

-include $(DEPS)
