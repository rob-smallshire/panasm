/* paio.c: all the input and output of the command-line program. */
#include <stdio.h>
#include <stdlib.h>
#include "paio.h"

void *pa_io_memory(void *context, void *block, size_t size)
{
    (void) context;
    if (size == 0) {
        if (block)
            free(block);
        return NULL;
    }
    return block ? realloc(block, size) : malloc(size);
}

/* Reading is slow on Panos, so a file is read once, in large pieces. */
char *pa_io_read(const char *filename, size_t *length)
{
    FILE *f = fopen(filename, "rb");
    char *text = NULL, *bigger;
    size_t room = 0, used = 0, got;
    long size;
    if (!f)
        return NULL;
    if (fseek(f, 0L, 2) == 0 && (size = ftell(f)) > 0)
        room = (size_t) size + 1;       /* one more, so that the first read meets the end */
    else
        room = 4096;
    rewind(f);
    text = malloc(room);
    while (text && (got = fread(text + used, 1, room - used, f)) > 0) {
        used += got;
        if (used == room) {
            bigger = realloc(text, room + room / 2);
            if (!bigger) {
                free(text);
                text = NULL;
                break;
            }
            text = bigger;
            room += room / 2;
        }
    }
    fclose(f);
    *length = used;
    return text;
}

static FILE *output;

int pa_io_create(const char *filename)
{
    output = fopen(filename, "wb");
    return output != NULL;
}

int pa_io_write(void *context, const unsigned char *data, size_t length)
{
    (void) context;
    return fwrite((const char *) data, 1, length, output) == length;
}

int pa_io_close(void)
{
    return fclose(output) == 0;
}

void pa_io_error(const char *text)
{
    fputs(text, stderr);
}
