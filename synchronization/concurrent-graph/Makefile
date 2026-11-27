# Compiler settings
CC = gcc
CFLAGS = -Wall -Wextra -O3 -pthread

# Executable targets
TARGETS = p1 p2 p3 p4 p5 p6

# Default rule to build all targets
.PHONY: all clean

all: $(TARGETS)

# Pattern rule to compile each .c file into an executable of the same name
%: %.c
	$(CC) $(CFLAGS) $< -o $@

# Clean up build artifacts
clean:
	rm -f $(TARGETS)