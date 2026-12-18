CC ?= gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -D_POSIX_C_SOURCE=200809L
GTK_CFLAGS = $(shell pkg-config --cflags gtk+-3.0)
GTK_LIBS = $(shell pkg-config --libs gtk+-3.0)

BUILD = build

all: $(BUILD)/cpu-sim-cli $(BUILD)/cpu-sim

cli: $(BUILD)/cpu-sim-cli

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/cpu.o: src/cpu.c src/cpu.h | $(BUILD)
	$(CC) $(CFLAGS) -c src/cpu.c -o $@

$(BUILD)/cpu-sim-cli: src/cli.c $(BUILD)/cpu.o
	$(CC) $(CFLAGS) src/cli.c $(BUILD)/cpu.o -o $@

$(BUILD)/cpu-sim: src/gui.c src/gui.css.h $(BUILD)/cpu.o
	$(CC) $(CFLAGS) $(GTK_CFLAGS) -Wno-deprecated-declarations src/gui.c $(BUILD)/cpu.o -o $@ $(GTK_LIBS) -lm

# The stylesheet is compiled into the program so it runs from anywhere.
src/gui.css.h: src/gui.css
	{ echo 'static const char *APP_CSS ='; sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' src/gui.css; echo ';'; } > $@

$(BUILD)/test_cpu: tests/test_cpu.c $(BUILD)/cpu.o
	$(CC) $(CFLAGS) -Isrc tests/test_cpu.c $(BUILD)/cpu.o -o $@

test: $(BUILD)/test_cpu
	$(BUILD)/test_cpu

clean:
	rm -rf $(BUILD) src/gui.css.h

.PHONY: all cli test clean
