/*
 * gilius - newlib syscalls: Circle's heap, FatFs files (PicoDrive's fopen)
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <fatfs/ff.h>

struct _reent;

void *malloc (size_t nSize);
void *memalign (size_t nAlign, size_t nSize);
void free (void *pBlock);
void *calloc (size_t nBlocks, size_t nSize);
void *realloc (void *pBlock, size_t nSize);

// Circle's allocator
void *_malloc_r (struct _reent *r, size_t n)			{ (void) r; return malloc (n); }
void _free_r (struct _reent *r, void *p)			{ (void) r; free (p); }
void *_calloc_r (struct _reent *r, size_t a, size_t b)		{ (void) r; return calloc (a, b); }
void *_realloc_r (struct _reent *r, void *p, size_t n)		{ (void) r; return realloc (p, n); }
void *_memalign_r (struct _reent *r, size_t a, size_t n)	{ (void) r; return memalign (a, n); }

void *_sbrk (ptrdiff_t n)	{ (void) n; errno = ENOMEM; return (void *) -1; }

// fds 3..: FatFs; 0-2: nowhere
#define FIRST_FD	3
#define MAX_FILES	6
static FIL s_File[MAX_FILES];
static int s_bUsed[MAX_FILES];

static FIL *FileOf (int fd)
{
	fd -= FIRST_FD;
	return fd >= 0 && fd < MAX_FILES && s_bUsed[fd] ? &s_File[fd] : 0;
}

int _open (const char *pName, int nFlags, int nMode)
{
	(void) nMode;
	int i = 0;
	while (i < MAX_FILES && s_bUsed[i]) i++;
	if (i == MAX_FILES)
	{
		errno = EMFILE;
		return -1;
	}
	BYTE m = (nFlags & O_ACCMODE) == O_RDONLY ? FA_READ
	       : (nFlags & O_ACCMODE) == O_WRONLY ? FA_WRITE : FA_READ | FA_WRITE;
	if (nFlags & O_CREAT) m |= (nFlags & O_TRUNC) ? FA_CREATE_ALWAYS : FA_OPEN_ALWAYS;
	if (nFlags & O_APPEND) m |= FA_OPEN_APPEND;
	if (f_open (&s_File[i], pName, m) != FR_OK)
	{
		errno = ENOENT;
		return -1;
	}
	s_bUsed[i] = 1;
	return i + FIRST_FD;
}

int _close (int fd)
{
	FIL *f = FileOf (fd);
	if (!f) return -1;
	f_close (f);
	s_bUsed[fd - FIRST_FD] = 0;
	return 0;
}

int _read (int fd, void *p, int n)
{
	FIL *f = FileOf (fd);
	UINT nDone = 0;
	if (!f || f_read (f, p, (UINT) n, &nDone) != FR_OK) return -1;
	return (int) nDone;
}

int _write (int fd, const void *p, int n)
{
	FIL *f = FileOf (fd);
	UINT nDone = 0;
	if (!f) return n;			// stdout, stderr
	if (f_write (f, p, (UINT) n, &nDone) != FR_OK) return -1;
	return (int) nDone;
}

int _lseek (int fd, int nOffset, int nWhence)
{
	FIL *f = FileOf (fd);
	if (!f) return -1;
	FSIZE_t nPos = nWhence == SEEK_SET ? 0 : nWhence == SEEK_CUR ? f_tell (f) : f_size (f);
	nPos += (FSIZE_t) nOffset;
	return f_lseek (f, nPos) == FR_OK ? (int) nPos : -1;
}

int _fstat (int fd, struct stat *pStat)
{
	FIL *f = FileOf (fd);
	memset (pStat, 0, sizeof *pStat);
	pStat->st_mode = f ? S_IFREG : S_IFCHR;
	pStat->st_size = f ? (off_t) f_size (f) : 0;
	return 0;
}

int _stat (const char *pName, struct stat *pStat)
{
	FILINFO Info;
	memset (pStat, 0, sizeof *pStat);
	if (f_stat (pName, &Info) != FR_OK)
	{
		errno = ENOENT;
		return -1;
	}
	pStat->st_mode = (Info.fattrib & AM_DIR) ? S_IFDIR : S_IFREG;
	pStat->st_size = (off_t) Info.fsize;
	return 0;
}

int _unlink (const char *pName)		{ return f_unlink (pName) == FR_OK ? 0 : -1; }
int _isatty (int fd)			{ return fd < FIRST_FD; }
int _getpid (void)			{ return 1; }
int _kill (int p, int s)		{ (void) p; (void) s; errno = EINVAL; return -1; }
void _exit (int n)			{ (void) n; for (;;) __asm__ volatile ("wfi"); }
void _init (void)			{}
void _fini (void)			{}

struct timeval;
int _gettimeofday (struct timeval *t, void *z)	{ (void) t; (void) z; errno = ENOSYS; return -1; }

// number parsers: Circle's (newlib's clash)
unsigned long strtoul (const char *s, char **e, int b);
unsigned long long strtoull (const char *s, char **e, int b);
unsigned long _strtoul_r (struct _reent *r, const char *s, char **e, int b)		{ (void) r; return strtoul (s, e, b); }
unsigned long long _strtoull_r (struct _reent *r, const char *s, char **e, int b)	{ (void) r; return strtoull (s, e, b); }
unsigned long strtoul_l (const char *s, char **e, int b, void *l)			{ (void) l; return strtoul (s, e, b); }
unsigned long long strtoull_l (const char *s, char **e, int b, void *l)			{ (void) l; return strtoull (s, e, b); }

// fopen (linked with --wrap=fopen): 32 KB buffers, so the SD reads and writes
// many sectors at once (newlib's default is 1 KB, a command every 2 sectors)
FILE *__real_fopen (const char *pName, const char *pMode);

FILE *__wrap_fopen (const char *pName, const char *pMode)
{
	FILE *f = __real_fopen (pName, pMode);
	if (f) setvbuf (f, 0, _IOFBF, 32768);
	return f;
}
