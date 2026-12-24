# make        -> projeyi derler
# make run    -> örnek yapılandırmayla çalıştırır
# make tsan   -> yarış durumu (race condition) denetimli sürümü derler
# make clean  -> üretilen dosyaları siler

CC       = gcc
CPPFLAGS = -D_POSIX_C_SOURCE=200809L -Isrc -MMD -MP
CFLAGS   = -std=c11 -O2 -g -Wall -Wextra -pthread
SRCS     = $(wildcard src/*.c src/common/*.c)
OBJS     = $(SRCS:src/%.c=build/%.o)

proje: $(OBJS)
	$(CC) $(CFLAGS) $^ -o $@

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

run: proje
	./proje configs/ornek.conf

tsan: $(SRCS)
	$(CC) $(CPPFLAGS) -MF /dev/null $(CFLAGS) -fsanitize=thread $^ -o proje_tsan

clean:
	rm -rf build proje proje_tsan

-include $(OBJS:.o=.d)

.PHONY: run tsan clean
