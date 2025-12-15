CC = gcc
CFLAGS = -Wall -Wextra -O2
SRC = main.c
TARGET = main

.PHONY: all run clean install

all: $(TARGET)

build: all

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRC)

run: $(TARGET)
	./$(TARGET) $(ARGS)

clean:
	rm -f $(TARGET)

install: $(TARGET)
	install -Dm755 $(TARGET) /usr/local/bin/$(TARGET)
