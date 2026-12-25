/* FatFS as far as the iniparser fork needs it, on stdio (host test only) */
#pragma once
#include <stdio.h>
typedef struct { FILE* fp; } FIL;
typedef enum { FR_OK = 0, FR_NO_FILE = 4 } FRESULT;
#define FA_READ 1
static inline FRESULT f_open(FIL* f, const char* path, int mode) { (void)mode; f->fp = fopen(path, "rb"); return f->fp ? FR_OK : FR_NO_FILE; }
static inline FRESULT f_close(FIL* f) { if (f->fp) fclose(f->fp); f->fp = NULL; return FR_OK; }
static inline char* f_gets(char* b, int n, FIL* f) { return fgets(b, n, f->fp); }
static inline int f_eof(FIL* f) { int c = fgetc(f->fp); if (c == EOF) return 1; ungetc(c, f->fp); return 0; }
#define f_printf(f, ...) fprintf((f)->fp, __VA_ARGS__)
