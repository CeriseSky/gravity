APP_NAME:=raytracer

SRC:=src
INCLUDE:=include

PREFIX:=$(shell pwd)/install
TMP:=tmp
OUTPUT_DIRS:=$(PREFIX) \
             $(TMP) \
             $(PREFIX)/bin

CC:=gcc
CFLAGS:=-Wall -Werror -Wpedantic -std=gnu23 -I$(INCLUDE) -g -O3 \
        -MMD -MP -ffast-math -Wno-strict-aliasing

LD:=gcc
LDFLAGS:=-lwayland-client -lm

SOURCES:=$(wildcard $(SRC)/*.c)
OBJS:=$(patsubst $(SRC)/%.c,$(TMP)/%.o,$(SOURCES))
DEPENDS:=$(patsubst $(SRC)/%.c,$(TMP)/%.d,$(SOURCES))

.PHONEY: all dirs clean

all: dirs $(PREFIX)/bin/$(APP_NAME)

dirs: $(OUTPUT_DIRS)

clean: $(TMP)
	rm -rf $(TMP)

$(OUTPUT_DIRS):
	mkdir -p $@

$(PREFIX)/bin/$(APP_NAME): $(OBJS)
	$(LD) $(LDFLAGS) $(OBJS) -o $@

-include $(DEPENDS)

$(OBJS): $(TMP)/%.o: $(SRC)/%.c makefile
	$(CC) $(CFLAGS) -c $< -o $@

