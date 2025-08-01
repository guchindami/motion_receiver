CC=g++
CFLAGS=-Wall -std=c++11
LIBS=-lbcm2835

all: motion_receiver

motion_receiver: motion_receiver.cpp
	$(CC) $(CFLAGS) -o motion_receiver motion_receiver.cpp $(LIBS)

clean:
	rm -f motion_receiver

install: motion_receiver
	sudo cp motion_receiver /usr/local/bin/

.PHONY: all clean install