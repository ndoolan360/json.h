CFLAGS=-Wall -Wextra -std=c11 -pedantic

example-c: example.c json.h
	$(CC) $(CFLAGS) -o example-c example.c
