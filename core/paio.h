/* paio.h: files and memory, for the command line. */
#ifndef PAIO_H
#define PAIO_H

#include "pa.h"

void *pa_io_memory(void *context, void *block, size_t size);
char *pa_io_read(const char *filename, size_t *length);         /* NULL if it can't be read */
int pa_io_create(const char *filename);                         /* then write, then close */
int pa_io_write(void *context, const unsigned char *data, size_t length);
int pa_io_close(void);
void pa_io_error(const char *text);                             /* to the standard error stream */

#endif
