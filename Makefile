CC     = gcc
CFLAGS = -Wall -Wextra -pthread

server: main.c handler.c store.c store.h
	$(CC) $(CFLAGS) -o server main.c handler.c store.c

run: server
	./server 8080

clean:
	rm -f server
