/* config.c - Yapılandırma dosyası ayrıştırıcısı.
 *
 * Satır türleri:  A[22]   P1>A   A>C1   B>C3>A   P1:2   t:20   // yorum
 *                P1>A+B   B+A>C1  (iki tamponu yazılan sırayla kilitler)
 * Dosya üç geçişte okunur: önce tamponlar, sonra bağlantılar, sonra süreler.
 * Böylece satırların dosyadaki sırası önemli olmaz. */
#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { PASS_BUFFERS, PASS_LINKS, PASS_TIMES, PASS_COUNT } Pass;

static int find_buffer(const Config *c, const char *name)
{
    for (int i = 0; i < c->buffer_count; i++)
        if (strcmp(c->buffers[i].name, name) == 0)
            return i;
    return NO_BUFFER;
}

static ThreadConfig *find_thread(Config *c, const char *name)
{
    for (int i = 0; i < c->thread_count; i++)
        if (strcmp(c->threads[i].name, name) == 0)
            return &c->threads[i];
    return NULL;
}

/* İsimler yalnızca harf ve rakam içerir; "t" çalışma süresine ayrılmıştır. */
static bool valid_name(const char *s)
{
    size_t length = strlen(s);
    if (length == 0 || length >= MAX_NAME || strcmp(s, "t") == 0)
        return false;
    for (; *s != '\0'; s++)
        if (!isalnum((unsigned char)*s))
            return false;
    return true;
}

/* Yalnızca 1..1000000 arasındaki tam sayıları kabul eder ("12abc" geçersizdir). */
static bool parse_positive(const char *s, int *out)
{
    char *end;
    errno = 0;
    long value = strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno != 0 || value < 1 || value > 1000000)
        return false;
    *out = (int)value;
    return true;
}

/* Yorumu ve tüm boşlukları (Windows satır sonu dahil) siler. */
static void clean_line(char *line)
{
    char *comment = strstr(line, "//");
    if (comment != NULL)
        *comment = '\0';

    char *out = line;
    for (char *in = line; *in != '\0'; in++)
        if (!isspace((unsigned char)*in))
            *out++ = *in;
    *out = '\0';
}

/* Aşağıdaki parse_* fonksiyonları başarıda NULL, hatada açıklama döndürür. */

/* A[22] */
static const char *parse_buffer(Config *c, char *line)
{
    char *open = strchr(line, '[');
    char *close = strchr(line, ']');
    if (close == NULL || close < open || close[1] != '\0')
        return "tampon biçimi A[22] gibi olmalı";
    *open = '\0';
    *close = '\0';

    if (!valid_name(line))
        return "geçersiz tampon adı";
    if (find_buffer(c, line) != NO_BUFFER)
        return "tampon iki kez tanımlanmış";
    if (c->buffer_count == MAX_BUFFERS)
        return "çok fazla tampon";

    BufferConfig *b = &c->buffers[c->buffer_count];
    if (!parse_positive(open + 1, &b->capacity))
        return "tampon boyutu pozitif tam sayı olmalı";
    strcpy(b->name, line);   /* Uzunluk valid_name ile denetlendi. */
    c->buffer_count++;
    return NULL;
}

/* "A" veya "A+B" metnini tampon numaralarına çevirir. Tamponlardan biri
 * tanımsızsa ya da ikisi aynıysa false döner ve out değişmez. */
static bool parse_buffer_refs(const Config *c, const char *text, int out[2])
{
    char first[256];
    strcpy(first, text);    /* Satırlar 256 karakteri geçemez, bkz. config_load. */

    int second = NO_BUFFER;
    char *plus = strchr(first, '+');
    if (plus != NULL) {
        *plus = '\0';
        second = find_buffer(c, plus + 1);
        if (second == NO_BUFFER)
            return false;
    }
    int index = find_buffer(c, first);
    if (index == NO_BUFFER || index == second)
        return false;
    out[0] = index;
    out[1] = second;
    return true;
}

/* P1>A, A>C1, B>C3>A, P1>A+B veya A+B>C1 */
static const char *parse_link(Config *c, char *line)
{
    char *parts[3] = { line, NULL, NULL };
    int count = 1;
    for (char *p = line; *p != '\0'; p++) {
        if (*p == '>') {
            if (count == 3)
                return "bağlantıda en fazla iki '>' olabilir";
            *p = '\0';
            parts[count++] = p + 1;
        }
    }

    const char *name;
    int input[2] = { NO_BUFFER, NO_BUFFER };
    int output[2] = { NO_BUFFER, NO_BUFFER };
    bool has_input = parse_buffer_refs(c, parts[0], input);

    if (count == 3) {
        name = parts[1];
        if (!has_input || !parse_buffer_refs(c, parts[2], output))
            return "tanımsız tampon";
        if (input[1] != NO_BUFFER || output[1] != NO_BUFFER)
            return "tüketip üreten iş parçacığı '+' kullanamaz";
    } else if (has_input) {
        name = parts[1];                    /* A>C1: tüketici */
    } else {
        name = parts[0];                    /* P1>A: üretici */
        if (!parse_buffer_refs(c, parts[1], output))
            return "tanımsız tampon";
    }

    if (!valid_name(name) || find_buffer(c, name) != NO_BUFFER)
        return "geçersiz iş parçacığı adı";
    if (find_thread(c, name) != NULL)
        return "iş parçacığı iki kez tanımlanmış";
    if (c->thread_count == MAX_THREADS)
        return "çok fazla iş parçacığı";

    ThreadConfig *t = &c->threads[c->thread_count++];
    strcpy(t->name, name);
    memcpy(t->input, input, sizeof input);
    memcpy(t->output, output, sizeof output);
    t->interval_ms = 0;
    return NULL;
}

/* P1:2 (milisaniye) veya t:20 (saniye) */
static const char *parse_time(Config *c, char *line)
{
    char *colon = strchr(line, ':');
    *colon = '\0';

    int *target;
    if (strcmp(line, "t") == 0) {
        target = &c->duration_s;
    } else {
        ThreadConfig *t = find_thread(c, line);
        if (t == NULL)
            return "süresi verilen iş parçacığı tanımlı değil";
        target = &t->interval_ms;
    }
    if (*target != 0)
        return "süre iki kez verilmiş";
    if (!parse_positive(colon + 1, target))
        return "süre pozitif tam sayı olmalı";
    return NULL;
}

/* Satırın türünü belirler; yalnızca o geçişe ait satırları işler. */
static const char *parse_line(Config *c, char *line, Pass pass)
{
    if (line[0] == '\0')
        return NULL;
    if (strchr(line, '[') != NULL)
        return pass == PASS_BUFFERS ? parse_buffer(c, line) : NULL;
    if (strchr(line, '>') != NULL)
        return pass == PASS_LINKS ? parse_link(c, line) : NULL;
    if (strchr(line, ':') != NULL)
        return pass == PASS_TIMES ? parse_time(c, line) : NULL;
    return "anlaşılamayan satır";
}

/* Tüm satırlar okunduktan sonraki genel denetimler. */
static bool finish_config(const char *path, Config *c)
{
    if (c->duration_s == 0) {
        fprintf(stderr, "%s: HATA: çalışma süresi (t:saniye) eksik\n", path);
        return false;
    }
    if (c->thread_count < MIN_THREADS) {
        fprintf(stderr, "%s: HATA: en az %d iş parçacığı gerekli\n", path, MIN_THREADS);
        return false;
    }
    for (int i = 0; i < c->thread_count; i++) {
        ThreadConfig *t = &c->threads[i];
        if (t->interval_ms == 0) {
            t->interval_ms = DEFAULT_INTERVAL_MS;
            fprintf(stderr, "%s: UYARI: %s için süre yok, %d ms kullanılıyor\n",
                    path, t->name, DEFAULT_INTERVAL_MS);
        }
    }
    return true;
}

bool config_load(const char *path, Config *config)
{
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        perror(path);
        return false;
    }

    memset(config, 0, sizeof *config);
    for (Pass pass = PASS_BUFFERS; pass < PASS_COUNT; pass++) {
        char line[256];
        int number = 0;
        rewind(file);
        while (fgets(line, sizeof line, file) != NULL) {
            number++;
            clean_line(line);
            const char *error = parse_line(config, line, pass);
            if (error != NULL) {
                fprintf(stderr, "%s:%d: HATA: %s\n", path, number, error);
                fclose(file);
                return false;
            }
        }
    }
    fclose(file);
    return finish_config(path, config);
}
