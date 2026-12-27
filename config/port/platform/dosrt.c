/* dosrt.c -- the calls of a DOS program's own runtime, over the C library of today (see dosrt.h). */
#ifndef _WIN32
#define _GNU_SOURCE			/* (fopencookie: a stream with DOS's line ends) */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <direct.h>
#define O_FLAGS	O_BINARY
#else
#include <unistd.h>
#include <dirent.h>
#define O_FLAGS	0
#endif
#define DOSRT_IMPL			/* (today's O_ numbers here, not the old ones) */
#include "dosrt.h"
#include "dosrt_config.h"		/* (the old runtime's ways: written by the port from its profile) */
#ifndef DOSRT_CONSOLE_TEXT
#define DOSRT_CONSOLE_TEXT DOSRT_TEXT_MODE	/* (the console as files - unless BINMODE made the files alone binary) */
#endif
#ifndef DOSRT_TEXT_MODE
#define DOSRT_TEXT_MODE 0		/* (1: the old library had text mode - \n written \r\n, as Microsoft C 3's) */
#endif
#undef open			/* (here the names are the C library's own) */
#undef creat
#undef read
#undef write
#undef lseek
#undef close
#undef unlink
#undef isatty
#undef fopen
#undef fdopen
#undef fileno
#undef exit

#ifndef DOSRT_EXIT_STATUS
#define DOSRT_EXIT_STATUS 1		/* (0: the old library's exit gave DOS no code - Lattice's) */
#endif

#ifdef _WIN32
#define dos_path(name)	(name)
#else
/* a file's name as DOS took it: no drive, \ between folders, any case - the file there is, whatever case it
   has, or the name as it was given when there is none; NUL and CON the devices */
static const char *dos_path(const char *name)
{
	static char paths[4][1024];		/* (a few at a time: a call may be given two) */
	static int turn;
	char *out = paths[turn++ & 3], *part;
	size_t n;
	struct stat st;
	if (!name) return name;
	if (dos_strcmpi(name, "NUL") == 0 || dos_strcmpi(name, "NUL:") == 0) return "/dev/null";
	if (dos_strcmpi(name, "CON") == 0 || dos_strcmpi(name, "CON:") == 0) return "/dev/tty";
	if (isalpha((unsigned char)name[0]) && name[1] == ':') name += 2;
	for (n = 0; name[n] && n < sizeof paths[0] - 1; n++) out[n] = name[n] == '\\' ? '/' : name[n];
	out[n] = 0;
	if (stat(out, &st) == 0) return out;
	for (part = out; part; ) {			/* (each folder's name, and the file's, as the disk has it) */
		char *end = strchr(part, '/'), *slash = part > out ? part - 1 : 0;
		if (end) *end = 0;
		if (*part && stat(out, &st) != 0) {
			char was = slash ? slash[1] : 0;
			DIR *d;
			struct dirent *e;
			if (slash) slash[1] = 0;
			d = opendir(slash ? out : ".");
			if (slash) slash[1] = was;
			while (d && (e = readdir(d)) != 0)
				if (dos_strcmpi(e->d_name, part) == 0) { strcpy(part, e->d_name); break; }
			if (d) closedir(d);
		}
		if (end) *end = '/';
		part = end ? end + 1 : 0;
	}
	return out;
}

/* text mode, which the library of a system without it does not have: \n is \r\n in the file, and a Ctrl-Z its
   end; which handles are in it */
#define TEXT_HANDLES 256
static unsigned char in_text[TEXT_HANDLES];
#define IS_TEXT(fd)	((fd) >= 0 && (fd) < TEXT_HANDLES && in_text[fd])

static int handle_made(int fd, int text)
{
	if (fd >= 0 && fd < TEXT_HANDLES) in_text[fd] = (unsigned char)text;
	return fd;
}

static int text_read(int fd, char *buf, unsigned n)
{
	int got = (int)read(fd, buf, n), i, k = 0;
	for (i = 0; i < got; i++) {
		if (buf[i] == 0x1A) {
			lseek(fd, i - got, SEEK_CUR);
			break;
		}
		if (buf[i] == '\r') {
			char after = 0;
			if (i + 1 < got) {
				if (buf[i + 1] == '\n') continue;
			} else if (read(fd, &after, 1) == 1) {
				if (after == '\n') { buf[k++] = '\n'; continue; }
				lseek(fd, -1, SEEK_CUR);
			}
		}
		buf[k++] = buf[i];
	}
	return got < 0 ? got : k;
}

static int text_write(int fd, const char *buf, unsigned n)
{
	char out[1024];
	unsigned i, k = 0;
	for (i = 0; i < n; i++) {
		if (buf[i] == '\n') out[k++] = '\r';
		out[k++] = buf[i];
		if (k >= sizeof out - 2 || i + 1 == n) {
			if (write(fd, out, k) != (ssize_t)k) return -1;
			k = 0;
		}
	}
	return (int)n;
}
#endif

#if defined(__GLIBC__)
/* a stream over a handle, its text mode the handle's: the library's own buffer off, so that its place in the
   file is known to the byte */
struct dos_stream { FILE *f; int fd; int at, have; char buf[2048]; };
static struct dos_stream *streams[TEXT_HANDLES];

static ssize_t stream_read(void *of, char *buf, size_t n)
{
	struct dos_stream *s = of;
	size_t k = 0;
	while (k < n) {
		char c;
		if (s->at == s->have) {
			s->at = 0;
			s->have = (int)read(s->fd, s->buf, sizeof s->buf);
			if (s->have <= 0) { int bad = s->have < 0; s->have = 0; return k ? (ssize_t)k : bad ? -1 : 0; }
		}
		c = s->buf[s->at];
		if (IS_TEXT(s->fd)) {
			if (c == 0x1A) break;
			if (c == '\r') {
				if (s->at + 1 == s->have && s->have < (int)sizeof s->buf) {
					int more = (int)read(s->fd, s->buf + s->have, 1);
					if (more > 0) s->have += more;
				} else if (s->at + 1 == s->have) {
					int more = (int)read(s->fd, s->buf + 1, sizeof s->buf - 1);
					s->buf[0] = c;
					s->at = 0;
					s->have = 1 + (more > 0 ? more : 0);
				}
				if (s->at + 1 < s->have && s->buf[s->at + 1] == '\n') { s->at++; continue; }
			}
		}
		s->at++;
		buf[k++] = c;
	}
	return (ssize_t)k;
}

static int stream_seek(void *of, off64_t *to, int how)
{
	struct dos_stream *s = of;
	off_t at;
	if (how == SEEK_CUR) *to -= s->have - s->at;	/* (what was read ahead is not yet the program's) */
	at = lseek(s->fd, (off_t)*to, how);
	if (at < 0) return -1;
	s->at = s->have = 0;
	*to = at;
	return 0;
}

static ssize_t stream_write(void *of, const char *buf, size_t n)
{
	struct dos_stream *s = of;
	if (s->at < s->have) lseek(s->fd, s->at - s->have, SEEK_CUR);
	s->at = s->have = 0;
	if (IS_TEXT(s->fd)) return text_write(s->fd, buf, (unsigned)n) < 0 ? 0 : (ssize_t)n;
	return write(s->fd, buf, n);
}

static int stream_close(void *of)
{
	struct dos_stream *s = of;
	int fd = s->fd;
	streams[fd] = 0;
	free(s);
	return close(handle_made(fd, 0));
}

static FILE *stream_over(int fd, const char *mode, int text)
{
	static const cookie_io_functions_t calls = { stream_read, stream_write, stream_seek, stream_close };
	struct dos_stream *s;
	if (fd < 0) return 0;
	if (fd >= TEXT_HANDLES || !(s = calloc(1, sizeof *s))) return fdopen(fd, mode);
	s->fd = fd;
	if (!(s->f = fopencookie(s, mode, calls))) { free(s); return 0; }
	setvbuf(s->f, NULL, _IONBF, 0);
	handle_made(fd, text);
	streams[fd] = s;
	return s->f;
}
#endif

#ifndef _WIN32
int dos_fileno(FILE *f)
{
#if defined(__GLIBC__)
	int i;
	for (i = 0; i < TEXT_HANDLES; i++)
		if (streams[i] && streams[i]->f == f) return i;
#endif
	return fileno(f);
}

FILE *dos_fdopen(int fd, const char *mode)
{
#if defined(__GLIBC__)
	if (DOSRT_TEXT_MODE && !strchr(mode, 'b')) return stream_over(fd, mode, strchr(mode, 't') || IS_TEXT(fd));
#endif
	return fdopen(fd, mode);
}
#endif

void dos_exit(int code)
{
	exit(DOSRT_EXIT_STATUS ? code & 0377 : 0);
}

FILE *dos_fopen(const char *name, const char *mode)
{
	char m[8];
	size_t n = 0;
	int bin = !DOSRT_TEXT_MODE;			/* (no text mode in the old library: every file binary) */
	for (; *mode && n < 5; mode++) {
		if (*mode == 'b') bin = 1;
		else if (*mode == 't') bin = 0;
		else m[n++] = *mode;
	}
	m[n++] = bin ? 'b' : 't';			/* (a text file: \n is \r\n in it, as DOS's library made it) */
	m[n] = 0;
#if defined(__GLIBC__)
	if (DOSRT_TEXT_MODE) {
		int both = strchr(m, '+') != 0, f = both ? O_RDWR : m[0] == 'r' ? O_RDONLY : O_WRONLY;
		if (m[0] != 'r') f |= O_CREAT | (m[0] == 'a' ? O_APPEND : O_TRUNC);
		m[n - 1] = 0;
		return stream_over(open(dos_path(name), f, 0666), m, !bin);
	}
#endif
	return fopen(dos_path(name), m);
}

/* the console as DOS's was: what the program writes goes out as it is written (no buffer, no line ends
   translated - the program writes its own carriage returns), before main */
static void dos_console(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);
#ifdef _WIN32
	if (!DOSRT_CONSOLE_TEXT) {		/* (a library with text mode wrote \r\n for \n to the console too) */
		_setmode(_fileno(stdin), O_BINARY);
		_setmode(_fileno(stdout), O_BINARY);
		_setmode(_fileno(stderr), O_BINARY);
	}
#elif defined(__GLIBC__)
	if (DOSRT_CONSOLE_TEXT) {
		stdin = stream_over(0, "r", 1);
		stdout = stream_over(1, "w", 1);
		stderr = stream_over(2, "w", 1);
	}
#endif
}
#if defined(_MSC_VER) && !defined(__clang__)
#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) static void (*dos_console_at_start)(void) = dos_console;
#else
__attribute__((constructor(101))) static void dos_console_at_start(void) { dos_console(); }
#endif

/* mode: 0 read, 1 write, 2 both - and Microsoft C's own bits above them, as its fcntl.h numbered them (8 append,
   100h create, 200h truncate, 400h exclusive; 4000h text, 8000h binary: every file binary here); a third
   argument, the new file's permission, when it is created */
int dos_open(const char *name, int mode, ...)
{
	static const int how[3] = { O_RDONLY, O_WRONLY, O_RDWR };
	int f = how[(mode & 3) < 3 ? mode & 3 : 2] | O_FLAGS;
	if (mode & 0x0008) f |= O_APPEND;
	if (mode & 0x0100) f |= O_CREAT;
	if (mode & 0x0200) f |= O_TRUNC;
	if (mode & 0x0400) f |= O_EXCL;
#ifdef _WIN32
	if (DOSRT_TEXT_MODE && !(mode & 0x8000)) f = (f & ~O_BINARY) | O_TEXT;	/* (text, unless 8000h: binary) */
#endif
#ifdef _WIN32
	return (f & O_CREAT) ? open(name, f, 0666) : open(name, f);
#else
	return handle_made(open(dos_path(name), f, 0666), DOSRT_TEXT_MODE && !(mode & 0x8000));
#endif
}

int dos_creat(const char *name, int mode)
{
	(void)mode;			/* (DOS made it with no attributes, whatever was asked) */
	return open(dos_path(name), O_CREAT | O_TRUNC | O_RDWR | O_FLAGS, 0666);
}

#ifdef _WIN32
int dos_read(int fd, void *buf, unsigned n)	{ return read(fd, buf, n); }
int dos_write(int fd, const void *buf, unsigned n)	{ return write(fd, buf, n); }
#else
int dos_read(int fd, void *buf, unsigned n)	{ return IS_TEXT(fd) ? text_read(fd, buf, n) : (int)read(fd, buf, n); }
int dos_write(int fd, const void *buf, unsigned n)	{ return IS_TEXT(fd) ? text_write(fd, buf, n) : (int)write(fd, buf, n); }
#endif
int32_t dos_lseek(int fd, int32_t off, int how)	{ return (int32_t)lseek(fd, off, how); }
#ifdef _WIN32
int dos_close(int fd)			{ return close(fd); }
#else
int dos_close(int fd)			{ return close(handle_made(fd, 0)); }
#endif
int dos_unlink(const char *name)		{ return unlink(dos_path(name)); }
int dos_isatty(int fd)			{ return isatty(fd) ? -1 : 0; }

void movbytes(unsigned n, const char *from, char *to)
{
	while (n--) *to++ = *from++;
}

void fillb(int c, void *p, unsigned n)	{ memset(p, c, n); }

int getdrive(void)
{
#ifdef _WIN32
	return _getdrive() - 1;
#else
	return 2;
#endif
}

/* the line as DOS read it: its characters, the carriage return, the line feed after */
static char line[132];
static int left, next;

int kbdchar(void)
{
	if (left == 0) {
		int n = 0, c;
		while ((c = getchar()) != EOF && c != '\n')
			if (n < 127) line[n++] = (char)c;
		if (c == EOF && n == 0) return -1;
		if (n && line[n - 1] == '\r') n--;
		if (!isatty(0)) {		/* (DOS echoed the line it read, and the return; a terminal echoes */
			fwrite(line, 1, n, stdout);	/*  of itself) - then the line feed kbdchar wrote */
			fputs("\r\n", stdout);
		}
		line[n++] = '\r';
		line[n++] = '\n';
		left = n;
		next = 0;
	}
	left--;
	return line[next++] & 0377;
}

void kbdnew(void)	{ left = 0; }

/* the memory above 64K: DOSRT_CORE_PAGES pages (default 896, what a 640K machine left a small
   program), held in the heap */
uint16_t ipnCore;
static char *core;

void coremax(void)
{
	const char *s = getenv("DOSRT_CORE_PAGES");
	ipnCore = s ? (unsigned)atoi(s) : 896;
	core = ipnCore ? calloc(ipnCore, 512) : 0;
	if (core == 0) ipnCore = 0;
}

void corein(unsigned ipn, char *buf)	{ memcpy(buf, core + (size_t)ipn * 512, 512); }
void coreout(unsigned ipn, char *buf)	{ memcpy(core + (size_t)ipn * 512, buf, 512); }

/* ---- DOS's own calls: intdos and INT 21h ---- */
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

/* the date and the time DOS gives: the clock's, or DOSRT_DATE ("1989-01-16 12:00:00") to have the same as
   another run */
static void dos_clock(int *y, int *mo, int *d, int *h, int *mi, int *s)
{
	const char *e = getenv("DOSRT_DATE");
	if (e && sscanf(e, "%d-%d-%d %d:%d:%d", y, mo, d, h, mi, s) == 6) return;
	time_t t = time(0);
	struct tm *tm = localtime(&t);
	*y = tm->tm_year + 1900; *mo = tm->tm_mon + 1; *d = tm->tm_mday;
	*h = tm->tm_hour; *mi = tm->tm_min; *s = tm->tm_sec;
}

/* r: rax rbx rcx rdx rsi rdi, then the flags (bit 0 the carry) - the registers as INT 21h had them */
void dos_int21(uint64_t *r)
{
	unsigned ah = (r[0] >> 8) & 0377, bx = r[1] & 0xFFFF, cx = r[2] & 0xFFFF;
	int y, mo, d, h, mi, s, n;
	r[6] &= ~(uint64_t)1;
	switch (ah) {
	case 0x3F:					/* read: bx the handle, cx bytes, ds:dx the buffer */
		n = dos_read(bx, (void *)(uintptr_t)r[3], cx);
		goto result;
	case 0x40:					/* write */
		n = dos_write(bx, (const void *)(uintptr_t)r[3], cx);
	result:
		if (n < 0) { r[0] = (r[0] & ~(uint64_t)0xFFFF) | 5; r[6] |= 1; }
		else r[0] = (r[0] & ~(uint64_t)0xFFFF) | (unsigned)n;
		return;
	case 0x42: {					/* seek: bx the handle, cx:dx where, al from where; dx:ax */
		int32_t at = dos_lseek(bx, (int32_t)((uint32_t)cx << 16 | (r[3] & 0xFFFF)), (int)(r[0] & 0377));
		if (at < 0) { r[0] = (r[0] & ~(uint64_t)0xFFFF) | 6; r[6] |= 1; return; }
		r[0] = (r[0] & ~(uint64_t)0xFFFF) | ((uint32_t)at & 0xFFFF);
		r[3] = (r[3] & ~(uint64_t)0xFFFF) | ((uint32_t)at >> 16);
		return;
	}
	case 0x48:					/* memory: bx paragraphs - the largest there is said when it is
							   more than there is (DOSRT_HEAP_AVAIL); a block is "given" (none is
							   needed: what the program reads of it is the number) */
		if (bx > heap_avail(0)) {
			r[1] = (r[1] & ~(uint64_t)0xFFFF) | heap_avail(0);
			r[0] = (r[0] & ~(uint64_t)0xFFFF) | 8;
			r[6] |= 1;
		} else
			r[0] = (r[0] & ~(uint64_t)0xFFFF) | 0x8000;
		return;
	case 0x2A:					/* the date: cx the year, dh the month, dl the day */
		dos_clock(&y, &mo, &d, &h, &mi, &s);
		r[2] = (r[2] & ~(uint64_t)0xFFFF) | (unsigned)y;
		r[3] = (r[3] & ~(uint64_t)0xFFFF) | (unsigned)(mo << 8 | d);
		return;
	case 0x2C:					/* the time: ch the hour, cl the minute, dh the second */
		dos_clock(&y, &mo, &d, &h, &mi, &s);
		r[2] = (r[2] & ~(uint64_t)0xFFFF) | (unsigned)(h << 8 | mi);
		r[3] = (r[3] & ~(uint64_t)0xFFFF) | (unsigned)(s << 8);
		return;
	}
	fprintf(stderr, "dosrt: INT 21h function %02Xh is not in the platform layer\n", ah);
	r[6] |= 1;
}

int intdos(union REGS *in, union REGS *out)
{
	uint64_t r[7] = { in->x.ax, in->x.bx, in->x.cx, in->x.dx, in->x.si, in->x.di, 0 };
	dos_int21(r);
	out->x.ax = (uint16_t)r[0]; out->x.bx = (uint16_t)r[1]; out->x.cx = (uint16_t)r[2];
	out->x.dx = (uint16_t)r[3]; out->x.si = (uint16_t)r[4]; out->x.di = (uint16_t)r[5];
	out->x.cflag = (uint16_t)(r[6] & 1);
	return out->x.ax;
}

unsigned char dos_nullseg[256];

unsigned char dos_ctype[257] = {
	0,							/* EOF */
	0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x28,0x28,0x28,0x28,0x28,0x20,0x20,	/* 00 */
	0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,	/* 10 */
	0x48,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,	/* 20 */
	0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x10,0x10,0x10,0x10,0x10,0x10,	/* 30 */
	0x10,0x81,0x81,0x81,0x81,0x81,0x81,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,	/* 40 */
	0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x10,0x10,0x10,0x10,0x10,	/* 50 */
	0x10,0x82,0x82,0x82,0x82,0x82,0x82,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,	/* 60 */
	0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x10,0x10,0x10,0x10,0x20,	/* 70 */
};

/* the PSP: 256 bytes as DOS laid them out, the command line at 80h (its length, the text, a return) */
uint16_t _psp = 0x0100;
static unsigned char psp[256];
static int psp_made;

static void make_psp(void)
{
	char tail[200] = "";
	size_t n = 0;
#ifdef _WIN32
	const char *c = GetCommandLineA();		/* (what follows the program's own name) */
	if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
	else while (*c && *c != ' ' && *c != '\t') c++;
	n = strlen(c) < 126 ? strlen(c) : 126;
	memcpy(tail, c, n);
#else
	FILE *f = fopen("/proc/self/cmdline", "rb");
	if (f) {
		int ch, first = 1;
		while ((ch = fgetc(f)) != EOF && n < 126) {
			if (first) { if (ch == 0) first = 0; continue; }
			tail[n++] = ch ? ch : ' ';
		}
		fclose(f);
		if (n && tail[n - 1] == ' ') n--;
		if (n) { memmove(tail + 1, tail, n); tail[0] = ' '; n++; }
	}
#endif
	psp[0] = 0xCD; psp[1] = 0x20;
	psp[0x80] = (unsigned char)n;
	memcpy(psp + 0x81, tail, n);
	psp[0x81 + n] = '\r';
	psp_made = 1;
}

void *dos_far(unsigned seg, unsigned off)
{
	if (seg == _psp) {
		if (!psp_made) make_psp();
		return psp + (off & 0xFF);
	}
	fprintf(stderr, "dosrt: a far pointer into segment %04Xh, which is not in the platform layer\n", seg);
	return 0;
}

/* what is left of the heap, in paragraphs: DOSRT_HEAP_AVAIL, or as much as a small program had under DOS */
unsigned heap_avail(int which)
{
	const char *e = getenv("DOSRT_HEAP_AVAIL");
	(void)which;
	return e ? (unsigned)strtoul(e, 0, 0) : 0x6000;	/* (24K paragraphs' worth: a small machine's) */
}

void terminate(int code)
{
	fflush(0);
	dos_exit(code);
}

char *dos_gets(char *buf)
{
	if (!fgets(buf, 256, stdin)) return 0;	/* (the line without its end, as gets gave it) */
	buf[strcspn(buf, "\r\n")] = 0;
	return buf;
}

char *dos_itoa(int v, char *buf, int radix)
{
	char tmp[34], *p = tmp;
	unsigned u = (radix == 10 && v < 0) ? (unsigned)-v : (unsigned)v;
	do { int d = u % radix; *p++ = d < 10 ? '0' + d : 'a' + d - 10; u /= radix; } while (u);
	char *o = buf;
	if (radix == 10 && v < 0) *o++ = '-';
	while (p > tmp) *o++ = *--p;
	*o = 0;
	return buf;
}

int dos_strcmpi(const char *a, const char *b)
{
	for (;; a++, b++) {
		int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
		if (x != y || !x) return x - y;
	}
}

#ifndef _WIN32
/* (weak: a program with a routine of its own of the name keeps it) */
__attribute__((weak)) char *dos_strlwr(char *s)
{
	char *p;
	for (p = s; *p; p++) *p = (char)tolower((unsigned char)*p);
	return s;
}

__attribute__((weak)) char *dos_strupr(char *s)
{
	char *p;
	for (p = s; *p; p++) *p = (char)toupper((unsigned char)*p);
	return s;
}

__attribute__((weak)) int dos_strnicmp(const char *a, const char *b, size_t n)
{
	for (; n; n--, a++, b++) {
		int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
		if (x != y || !x) return x - y;
	}
	return 0;
}
#endif

int dos_memicmp(const void *a, const void *b, size_t n)
{
	const unsigned char *p = a, *q = b;
	for (; n; n--, p++, q++) {
		int x = tolower(*p), y = tolower(*q);
		if (x != y) return x - y;
	}
	return 0;
}

static size_t far_used, far_limit;

void *dos_fmalloc(size_t n)
{
	size_t *p;
	if (!far_limit) {
		const char *e = getenv("DOSRT_FAR_HEAP");
		far_limit = e ? (size_t)strtoul(e, 0, 0) : 0x80000;	/* (512K: what a 640K machine left) */
	}
	if (n > far_limit - far_used)
		return 0;
	if (!(p = malloc(n + 16)))
		return 0;
	p[0] = n;
	far_used += n;
	return (char *)p + 16;
}

void dos_ffree(void *q)
{
	size_t *p;
	if (!q) return;
	p = (size_t *)((char *)q - 16);
	far_used -= p[0];
	free(p);
}

#define DOS_HANDLES 0x8000
static const void *handle_ptr[DOS_HANDLES];
static unsigned handle_hash[2 * DOS_HANDLES];		/* (open addressing: pointer -> handle + 1) */
static unsigned handles;

uint16_t dos_ph(const void *p)
{
	uintptr_t v = (uintptr_t)p;
	unsigned i;
	if (v < DOS_HANDLES || ((intptr_t)v >= -0x100 && (intptr_t)v < 0))
		return (uint16_t)v;			/* (no address: a number, as it was - -1 too) */
	i = (unsigned)((v >> 3) ^ (v >> 19)) & (2 * DOS_HANDLES - 1);
	while (handle_hash[i]) {
		if (handle_ptr[handle_hash[i] - 1] == p)
			return (uint16_t)(DOS_HANDLES + handle_hash[i] - 1);
		i = (i + 1) & (2 * DOS_HANDLES - 1);
	}
	if (handles >= DOS_HANDLES - 0x100) {
		fprintf(stderr, "dosrt: more than %u addresses kept in two bytes\n", DOS_HANDLES);
		abort();
	}
	handle_ptr[handles] = p;
	handle_hash[i] = ++handles;
	return (uint16_t)(DOS_HANDLES + handles - 1);
}

void *dos_hp(unsigned h)
{
	h &= 0xFFFF;
	if (h < DOS_HANDLES)
		return (void *)(uintptr_t)h;
	if (h >= 0xFF00)
		return (void *)(intptr_t)(int16_t)h;	/* (a small negative number: -1) */
	return (void *)handle_ptr[h - DOS_HANDLES];
}

void *dos_np(const void *p)
{
	return (uintptr_t)p < 0x100 ? (void *)(dos_nullseg + (uintptr_t)p) : (void *)p;
}

void *dos_hpr(unsigned h)
{
	return (h & 0xFFFF) ? dos_hp(h) : (void *)dos_nullseg;
}

int16_t _block = 512;			/* (Lattice's: a file's buffer, set by the program - today's library sizes its own) */

int dos_allmem(void)			{ return 0; }	/* (the heap is today's: there is room) */
/* (the program asks by the bytes its 16-bit structures had: a block four times that, zeroed - its pointers are
   four times as long now, and nothing it built in the block reaches past it) */
char *dos_getmem(unsigned n)		{ return calloc((size_t)(n ? n : 1) * 4, 1); }
int dos_rlsmem(void *p, unsigned n)	{ (void)n; free(p); return 0; }
long dos_sizmem(void)			{ return (long)heap_avail(0) * 16; }
char *dos_getml(long n)			{ return calloc((size_t)(n > 0 ? n : 1) * 4, 1); }
int dos_rlsml(void *p, long n)		{ (void)n; free(p); return 0; }

int dos_flushall(void)
{
	fflush(NULL);				/* (every stream written out; the old one said how many were open) */
	return 0;
}

int dos_sopen(const char *name, int mode, int share, ...)
{
	(void)share;				/* (no other program shares the file here) */
	return dos_open(name, mode, 0666);
}

int dos_setmode(int fd, int mode)
{
#ifdef _WIN32
	int was = _setmode(fd, (mode & 0x4000) ? O_TEXT : O_BINARY);
	return was == O_TEXT ? 0x4000 : 0x8000;
#else
	int was = IS_TEXT(fd);
	handle_made(fd, (mode & 0x4000) != 0);
	return was ? 0x4000 : 0x8000;
#endif
}

unsigned dos_freect(unsigned size)
{
	return heap_avail(0) / (size ? size : 2);
}

jmp_buf *dos_jmpbuf(void *old)
{
	static struct { void *old; jmp_buf b; } bufs[16];
	int i;
	for (i = 0; i < 16 && bufs[i].old; i++)
		if (bufs[i].old == old) return &bufs[i].b;
	if (i == 16) abort();			/* (more buffers than any old program had) */
	bufs[i].old = old;
	return &bufs[i].b;
}


/* the arguments of a function of any number of them, in the words they were on the stack (see dosrt.h) */
void dos_va_words(intptr_t *w, int n, const char *f, va_list ap)
{
	int k = 0, lng;
	memset(w, 0, n * sizeof *w);
	if (!f)
		return;
	for (; *f && k < n; f++) {
		if (*f != '%')
			continue;
		if (*++f == '%')
			continue;
		while (*f && strchr("-+ #0", *f))
			f++;
		if (*f == '*') {
			w[k++] = (int16_t)va_arg(ap, int);
			f++;
		} else
			while (*f >= '0' && *f <= '9')
				f++;
		if (*f == '.') {
			if (*++f == '*') {
				if (k < n)
					w[k++] = (int16_t)va_arg(ap, int);
				f++;
			} else
				while (*f >= '0' && *f <= '9')
					f++;
		}
		for (lng = 0; *f == 'l' || *f == 'h' || *f == 'F' || *f == 'N'; f++)
			lng |= *f == 'l';
		if (!*f || k >= n)
			return;
		switch (*f) {
		case 's': case 'p': case 'n':
			w[k++] = (intptr_t)va_arg(ap, void *);
			break;
		case 'e': case 'E': case 'f': case 'g': case 'G': {
			double d = va_arg(ap, double);
			if (k + 4 > n)
				return;
			memcpy(&w[k], &d, sizeof d);
			k += 4;
			break;
		}
		default:
			if (lng) {
				int32_t v = va_arg(ap, int32_t);
				w[k++] = v;
				if (k < n)
					w[k++] = (int16_t)(v >> 16);
			} else
				w[k++] = (int16_t)va_arg(ap, int);
		}
	}
}

/* the old FILE's flags a program read (see dosrt.h) */
int dos_fflag(FILE *f)
{
	return (feof(f) ? 0x10 : 0) | (ferror(f) ? 0x20 : 0);
}

/* the old library's floating accumulator: a routine of Microsoft C's gave a double through it (the program
   declares it, extern double _fac) */
double _fac;
