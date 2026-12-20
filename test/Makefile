
CC := gcc
CFLAGS := -Wall -Wextra -O2
TARGET := test_all

SOURCES := main.c test.c hold.c stress.c

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) $(SOURCES) -o $(TARGET) -pthread

clean:
	rm -f $(TARGET)
