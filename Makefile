CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -pedantic
LDFLAGS ?=

UNAME_S := $(shell uname -s 2>/dev/null || echo Windows)
ifeq ($(UNAME_S),Linux)
    LDFLAGS += -lpthread -lm -ldl
endif
ifeq ($(UNAME_S),Darwin)
    LDFLAGS += -lpthread -lm
endif

SRC = src/main.c src/platform.c src/tui.c
TARGET = naghme

.PHONY: all clean win32 win64 linux32 linux64

all: $(TARGET)

$(TARGET): $(SRC)
 $(CC) $(CFLAGS) $(SRC) -o $(TARGET) $(LDFLAGS)

# cross-compile targets (requires multilib or mingw-w64)
linux64:
	gcc -m64 $(CFLAGS) $(SRC) -o naghme-linux-x64 -lpthread -lm -ldl

linux32:
	gcc -m32 $(CFLAGS) $(SRC) -o naghme-linux-x86 -lpthread -lm -ldl

win64:
	x86_64-w64-mingw32-gcc $(CFLAGS) $(SRC) -o naghme-win-x64.exe

win32:
	i686-w64-mingw32-gcc $(CFLAGS) $(SRC) -o naghme-win-x86.exe

clean:
	rm -f naghme naghme.exe naghme-linux-* naghme-win-*
