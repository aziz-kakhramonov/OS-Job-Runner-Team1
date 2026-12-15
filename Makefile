CC = gcc
TEAM ?= 1
CFLAGS = -O2 -g -Wall -Wextra -D_GNU_SOURCE
.PHONY: all clean FORCE
all: server worker client
server: src/server.c src/common.h src/journal.h FORCE
	$(CC) $(CFLAGS) -DTEAM_NUMBER=$(TEAM) -pthread -o $@ src/server.c
worker: src/worker.c src/common.h
	$(CC) $(CFLAGS) -o $@ src/worker.c
client: src/client.c src/common.h
	$(CC) $(CFLAGS) -o $@ src/client.c
clean:
	rm -f server worker client
