// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial
//
// The newlib system calls printf reaches that the api_ns platform does not
// retarget (it retargets _write to the UART). newlib's nosys stubs carry a
// link warning each, and the api_ns toolchain links with -fatal-warnings:
// the smoke image has no files, no processes and no input, so each fails.

#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>

int _close(int fd);
int _fstat(int fd, struct stat *st);
int _getpid(void);
int _isatty(int fd);
int _kill(int pid, int sig);
off_t _lseek(int fd, off_t off, int whence);
int _read(int fd, char *buf, int len);

int _close(int fd)
{
    (void)fd;
    errno = EBADF;
    return -1;
}

int _fstat(int fd, struct stat *st)
{
    (void)fd;
    st->st_mode = S_IFCHR;
    return 0;
}

int _getpid(void)
{
    return 1;
}

int _isatty(int fd)
{
    (void)fd;
    return 1;
}

int _kill(int pid, int sig)
{
    (void)pid;
    (void)sig;
    errno = EINVAL;
    return -1;
}

off_t _lseek(int fd, off_t off, int whence)
{
    (void)fd;
    (void)off;
    (void)whence;
    errno = ESPIPE;
    return -1;
}

int _read(int fd, char *buf, int len)
{
    (void)fd;
    (void)buf;
    (void)len;
    errno = EBADF;
    return -1;
}
