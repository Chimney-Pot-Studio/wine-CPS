CC ?= gcc
CFLAGS ?= -O2 -Wall
OBJS = winediskd.o

all: winediskd

winediskd: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

winediskd.o: winediskd.c proto.h

clean:
	rm -f winediskd $(OBJS)

install: winediskd
	install -m 0755 winediskd /usr/local/bin/winediskd

.PHONY: all clean install
