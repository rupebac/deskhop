CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Werror -pedantic
TARGET = ../build/test/gaming_edge_test

.PHONY: test
test: $(TARGET)
	$(TARGET)
	node height_alignment_test.js

$(TARGET): gaming_edge_test.c ../src/gaming_edge.c ../src/include/gaming_edge.h ../src/include/screen.h
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -I../src/include $(filter %.c,$^) $(LDFLAGS) -lm -o $@
