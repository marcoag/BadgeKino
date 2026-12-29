# Host tests for the movie firmware (MOVIE=1 in the top Makefile).
# Needs only the compiler of this machine: make -C tests/movie

SRC = ../../src/movie
CFLAGS = -Wall -Wextra -O1 -g -fsanitize=address,undefined -I$(SRC)

test: test_movie
	./test_movie

test_movie: test_movie.c $(SRC)/movie_format.c $(SRC)/movie_rx.c $(SRC)/movie_format.h $(SRC)/movie_rx.h
	$(CC) $(CFLAGS) -o $@ test_movie.c $(SRC)/movie_format.c $(SRC)/movie_rx.c

clean:
	rm -f test_movie

.PHONY: test clean
