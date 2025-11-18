CC = gcc
CFLAGS = -Wall -Wextra -pthread -g
LDFLAGS = -pthread

# Targets
all: name_server storage_server client

name_server: name_server.o common.o
	$(CC) $(LDFLAGS) -o name_server name_server.o common.o

storage_server: storage_server.o common.o
	$(CC) $(LDFLAGS) -o storage_server storage_server.o common.o

client: client.o common.o
	$(CC) $(LDFLAGS) -o client client.o common.o

name_server.o: name_server.c common.h
	$(CC) $(CFLAGS) -c name_server.c

storage_server.o: storage_server.c common.h
	$(CC) $(CFLAGS) -c storage_server.c

client.o: client.c common.h
	$(CC) $(CFLAGS) -c client.c

common.o: common.c common.h
	$(CC) $(CFLAGS) -c common.c

clean:
	rm -f *.o name_server storage_server client nm_metadata.dat nm_clients.dat *.log
	rm -f nm_metadata.dat
	rm -rf storage/
.PHONY: all clean
