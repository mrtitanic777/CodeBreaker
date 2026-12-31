/* stdio.h -- files as streams, and text with numbers in it. */
#ifndef _INC_STDIO
#define _INC_STDIO

#include <stdarg.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A stream has the members of Microsoft's, for programs that look into it; the first two are all that a macro getc needs. */
#ifndef _FILE_DEFINED
#define _FILE_DEFINED
struct _iobuf {
    char *_ptr;                         /* the next character */
    int _cnt;                           /* so many are there, or have room */
    char *_base;                        /* the buffer */
#ifdef _M_I86
    char _flag;
    char _file;                         /* its number (io.h) */
#else
    int _flag;
    int _file;
    int _charbuf;                       /* (these three are Microsoft's; the library here keeps them elsewhere) */
    int _bufsiz;
    char *_tmpfname;
#endif
};
typedef struct _iobuf FILE;
#endif

#define _WIDE_STREAMS
#include <_wide.h>

#define _NFILE 20
extern FILE _LIB_NEAR _iob[_NFILE];
#define stdin (&_iob[0])
#define stdout (&_iob[1])
#define stderr (&_iob[2])

#define _IOREAD 0x0001                  /* _flag */
#define _IOWRT 0x0002
#define _IONBF 0x0004                   /* (and for setvbuf) */
#define _IOMYBUF 0x0008
#define _IOEOF 0x0010
#define _IOERR 0x0020
#define _IOSTRG 0x0040
#define _IORW 0x0080

#define _IOFBF 0x0000                   /* setvbuf: a whole buffer at a time */
#define _IOLBF 0x0040                   /* a line at a time; here as _IOFBF */

#define EOF (-1)
#define BUFSIZ 512
#define FOPEN_MAX 20
#define FILENAME_MAX 260
#define L_tmpnam 14
#define TMP_MAX 32767
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

typedef long fpos_t;

FILE *_LIB_CALL fopen(const char *path, const char *mode);
FILE *_LIB_CALL freopen(const char *path, const char *mode, FILE *stream);
int _LIB_CALL fclose(FILE *stream);
int _LIB_CALL fflush(FILE *stream);
void _LIB_CALL setbuf(FILE *stream, char *buffer);
int _LIB_CALL setvbuf(FILE *stream, char *buffer, int how, size_t size);
FILE *_LIB_CALL tmpfile(void);
char *_LIB_CALL tmpnam(char *to);
int _LIB_CALL remove(const char *path);
int _LIB_CALL rename(const char *from, const char *to);

int _LIB_CALL fgetc(FILE *stream);
int _LIB_CALL getc(FILE *stream);
int _LIB_CALL getchar(void);
char *_LIB_CALL fgets(char *to, int size, FILE *stream);
char *_LIB_CALL gets(char *to);
int _LIB_CALL ungetc(int c, FILE *stream);
int _LIB_CALL fputc(int c, FILE *stream);
int _LIB_CALL putc(int c, FILE *stream);
int _LIB_CALL putchar(int c);
int _LIB_CALL fputs(const char *text, FILE *stream);
int _LIB_CALL puts(const char *text);
size_t _LIB_CALL fread(void *to, size_t size, size_t count, FILE *stream);
size_t _LIB_CALL fwrite(const void *from, size_t size, size_t count, FILE *stream);

int _LIB_CALL fseek(FILE *stream, long distance, int from);
long _LIB_CALL ftell(FILE *stream);
void _LIB_CALL rewind(FILE *stream);
int _LIB_CALL fgetpos(FILE *stream, fpos_t *place);
int _LIB_CALL fsetpos(FILE *stream, const fpos_t *place);

int _LIB_CALL feof(FILE *stream);
int _LIB_CALL ferror(FILE *stream);
void _LIB_CALL clearerr(FILE *stream);
void _LIB_CALL perror(const char *before);

int _LIB_CALL printf(const char *format, ...);
int _LIB_CALL fprintf(FILE *stream, const char *format, ...);
int _LIB_CALL sprintf(char *to, const char *format, ...);
int _LIB_CALL vprintf(const char *format, va_list more);
int _LIB_CALL vfprintf(FILE *stream, const char *format, va_list more);
int _LIB_CALL vsprintf(char *to, const char *format, va_list more);
int _LIB_CALL scanf(const char *format, ...);
int _LIB_CALL fscanf(FILE *stream, const char *format, ...);
int _LIB_CALL sscanf(const char *from, const char *format, ...);

/* ---- not in standard C */

FILE *_LIB_CALL _fsopen(const char *path, const char *mode, int share);
FILE *_LIB_CALL _fdopen(int file, const char *mode);
int _LIB_CALL _fileno(FILE *stream);
int _LIB_CALL _fcloseall(void);                         /* all but the first three */
int _LIB_CALL _flushall(void);
int _LIB_CALL _rmtmp(void);                             /* closes and deletes the files of tmpfile */
#ifndef _LIB_16
FILE *_LIB_CALL _popen(const char *command, const char *mode);  /* a command that runs beside the program: "r" reads what it writes, "w" writes what it reads */
int _LIB_CALL _pclose(FILE *stream);                    /* waits for its end, and gives its exit code */
#endif
char *_LIB_CALL _tempnam(const char *folder, const char *begins);
int _LIB_CALL _fgetchar(void);
int _LIB_CALL _fputchar(int c);
int _LIB_CALL _getw(FILE *stream);
int _LIB_CALL _putw(int number, FILE *stream);
int _LIB_CALL _filbuf(FILE *stream);                    /* the next character when the buffer is empty */
int _LIB_CALL _flsbuf(int c, FILE *stream);             /* one more character when it is full */
int _LIB_CALL _snprintf(char *to, size_t size, const char *format, ...);        /* -1, and no 0 at the end: there was more */
int _LIB_CALL _vsnprintf(char *to, size_t size, const char *format, va_list more);

#if !__STDC__                           /* the older names */
FILE *_LIB_CALL fdopen(int file, const char *mode);
int _LIB_CALL fileno(FILE *stream);
int _LIB_CALL fcloseall(void);
int _LIB_CALL flushall(void);
int _LIB_CALL rmtmp(void);
char *_LIB_CALL tempnam(const char *folder, const char *begins);
int _LIB_CALL fgetchar(void);
int _LIB_CALL fputchar(int c);
int _LIB_CALL getw(FILE *stream);
int _LIB_CALL putw(int number, FILE *stream);
#endif

#ifdef __cplusplus
}
#endif

#endif
