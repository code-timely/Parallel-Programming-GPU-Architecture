CC     ?= gcc
CFLAGS  = -O2 -Wall -Wextra -pthread

all: p1 p2 p3 p4

p1: p1.c custom_semaphore.c custom_semaphore.h common.h
	$(CC) $(CFLAGS) -DPAD_SLOTS p1.c custom_semaphore.c -o $@
p2: p2.c lock_semaphore.c lock_semaphore.h common.h
	$(CC) $(CFLAGS) -DPAD_SLOTS p2.c lock_semaphore.c -o $@
p3: p3.c common.h
	$(CC) $(CFLAGS) -DPAD_SLOTS p3.c -o $@
p4: p4.c common.h
	$(CC) $(CFLAGS) -DPAD_SLOTS p4.c -o $@

vanilla: p1v p2v p3v p4v

p1v: p1.c custom_semaphore.c custom_semaphore.h common.h
	$(CC) $(CFLAGS) p1.c custom_semaphore.c -o $@

p2v: p2.c lock_semaphore.c lock_semaphore.h common.h
	$(CC) $(CFLAGS) p2.c lock_semaphore.c -o $@

p3v: p3.c common.h
	$(CC) $(CFLAGS) p3.c -o $@

p4v: p4.c common.h
	$(CC) $(CFLAGS) p4.c -o $@

# Experiment: every array slot on its own cache line (removes false sharing between slots)

check: all
	./check.sh

clean:
	rm -f p1 p2 p3 p4 p1v p2v p3v p4v *.o

.PHONY: all padded check clean
