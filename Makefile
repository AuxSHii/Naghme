CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -pedantic -Isrc -Ivendor
LDFLAGS ?=

UNAME_S := $(shell uname -s 2>/dev/null || echo Windows)
ifeq ($(UNAME_S),Linux)
    LDFLAGS += -lpthread -lm -ldl
endif
ifeq ($(UNAME_S),Darwin)
    LDFLAGS += -lpthread -lm
endif

SRC = src/main.c src/platform.c src/tui.c src/audio.c src/library.c src/providers.c
TARGET = naghme

.PHONY: all clean linux32 linux64 win32 win64

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) $(SRC) -o $(TARGET) $(LDFLAGS)

linux64:
	gcc -m64 $(CFLAGS) $(SRC) -o naghme-linux-x64 -lpthread -lm -ldl

linux32:
	gcc -m32 $(CFLAGS) $(SRC) -o naghme-linux-x86 -lpthread -lm -ldl

win64:
	x86_64-w64-mingw32-gcc $(CFLAGS) $(SRC) -o naghme-win-x64.exe -lole32 -luuid

win32:
	i686-w64-mingw32-gcc $(CFLAGS) $(SRC) -o naghme-win-x86.exe -lole32 -luuid

clean:
	rm -f naghme naghme.exe naghme-linux-* naghme-win-*
