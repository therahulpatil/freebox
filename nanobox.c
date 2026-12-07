/*
 * NanoBox - Ultra-lightweight x86_64 Linux multi-call binary for Docker
 * Zero-libc, direct Linux syscalls (~15-25 KB static binary).
 * Build: gcc -nostdlib -static -Os -s -fno-stack-protector -o nanobox nanobox.c
 */

#include <stdint.h>
#include <stddef.h>

/* --- Linux x86_64 Syscall Numbers --- */
#define SYS_READ       0
#define SYS_WRITE      1
#define SYS_CLOSE      3
#define SYS_NANOSLEEP  35
#define SYS_EXIT       60
#define SYS_GETCWD     79
#define SYS_CHDIR      80
#define SYS_GETDENTS64 217
#define SYS_OPENAT     257
#define SYS_MKDIRAT    258
#define SYS_UNLINKAT   263

#define AT_FDCWD       -100
#define O_RDONLY       0
#define O_WRONLY       1
#define O_CREAT        0100
#define O_TRUNC        01000

struct timespec {
    long tv_sec;
    long tv_nsec;
};

struct linux_dirent64 {
    uint64_t d_ino;
    int64_t  d_off;
    uint16_t d_reclen;
    uint8_t  d_type;
    char     d_name[];
};

/* --- Raw Syscall Wrappers --- */
static inline long syscall1(long n, long a1) {
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1) : "rcx", "r11", "memory");
    return ret;
}

static inline long syscall2(long n, long a1, long a2) {
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2) : "rcx", "r11", "memory");
    return ret;
}

static inline long syscall3(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3) : "rcx", "r11", "memory");
    return ret;
}

static inline long syscall4(long n, long a1, long a2, long a3, long a4) {
    long ret;
    register long r10 __asm__("r10") = a4;
    __asm__ volatile ("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10) : "rcx", "r11", "memory");
    return ret;
}

/* --- String & I/O Helpers --- */
static size_t slen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static int scmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static const char *sstr(const char *hay, const char *needle) {
    if (!*needle) return hay;
    for (; *hay; hay++) {
        const char *h = hay, *n = needle;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return hay;
    }
    return 0;
}

static void writes(int fd, const char *s) {
    syscall3(SYS_WRITE, fd, (long)s, (long)slen(s));
}

static void write_uint(int fd, uint64_t n) {
    char buf[24];
    int i = 0;
    if (n == 0) { writes(fd, "0"); return; }
    while (n > 0) { buf[i++] = (char)('0' + (n % 10)); n /= 10; }
    while (i > 0) syscall3(SYS_WRITE, fd, (long)&buf[--i], 1);
}

static long atoi_u(const char *s) {
    long v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

/* --- Applets --- */
static int app_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (i > 1) writes(1, " ");
        writes(1, argv[i]);
    }
    writes(1, "\n");
    return 0;
}

static int app_pwd(void) {
    char buf[512];
    if (syscall2(SYS_GETCWD, (long)buf, sizeof(buf)) > 0) {
        writes(1, buf);
        writes(1, "\n");
        return 0;
    }
    return 1;
}

static int app_ls(int argc, char **argv) {
    const char *path = (argc > 1) ? argv[1] : ".";
    long fd = syscall4(SYS_OPENAT, AT_FDCWD, (long)path, O_RDONLY, 0);
    if (fd < 0) { writes(2, "ls: cannot open\n"); return 1; }
    char buf[2048];
    long nread;
    while ((nread = syscall3(SYS_GETDENTS64, fd, (long)buf, sizeof(buf))) > 0) {
        long pos = 0;
        while (pos < nread) {
            struct linux_dirent64 *d = (struct linux_dirent64 *)(buf + pos);
            if (scmp(d->d_name, ".") != 0 && scmp(d->d_name, "..") != 0) {
                writes(1, d->d_name);
                writes(1, "\n");
            }
            pos += d->d_reclen;
        }
    }
    syscall1(SYS_CLOSE, fd);
    return 0;
}

static int app_cat(int argc, char **argv) {
    char buf[4096];
    if (argc < 2) {
        long n;
        while ((n = syscall3(SYS_READ, 0, (long)buf, sizeof(buf))) > 0)
            syscall3(SYS_WRITE, 1, (long)buf, n);
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        long fd = syscall4(SYS_OPENAT, AT_FDCWD, (long)argv[i], O_RDONLY, 0);
        if (fd < 0) { writes(2, "cat: cannot open\n"); return 1; }
        long n;
        while ((n = syscall3(SYS_READ, fd, (long)buf, sizeof(buf))) > 0)
            syscall3(SYS_WRITE, 1, (long)buf, n);
        syscall1(SYS_CLOSE, fd);
    }
    return 0;
}

static int app_mkdir(int argc, char **argv) {
    if (argc < 2) { writes(2, "Usage: mkdir <dir>\n"); return 1; }
    return syscall3(SYS_MKDIRAT, AT_FDCWD, (long)argv[1], 0755) < 0 ? 1 : 0;
}

static int app_rm(int argc, char **argv) {
    if (argc < 2) { writes(2, "Usage: rm <file>\n"); return 1; }
    return syscall3(SYS_UNLINKAT, AT_FDCWD, (long)argv[1], 0) < 0 ? 1 : 0;
}

static int app_cp(int argc, char **argv) {
    if (argc < 3) { writes(2, "Usage: cp <src> <dst>\n"); return 1; }
    long in = syscall4(SYS_OPENAT, AT_FDCWD, (long)argv[1], O_RDONLY, 0);
    if (in < 0) { writes(2, "cp: cannot open src\n"); return 1; }
    long out = syscall4(SYS_OPENAT, AT_FDCWD, (long)argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { syscall1(SYS_CLOSE, in); writes(2, "cp: cannot open dst\n"); return 1; }
    char buf[4096];
    long n;
    while ((n = syscall3(SYS_READ, in, (long)buf, sizeof(buf))) > 0)
        syscall3(SYS_WRITE, out, (long)buf, n);
    syscall1(SYS_CLOSE, in);
    syscall1(SYS_CLOSE, out);
    return 0;
}

static int app_grep(int argc, char **argv) {
    if (argc < 2) { writes(2, "Usage: grep <pattern> [file]\n"); return 1; }
    const char *pat = argv[1];
    long fd = 0;
    if (argc >= 3) {
        fd = syscall4(SYS_OPENAT, AT_FDCWD, (long)argv[2], O_RDONLY, 0);
        if (fd < 0) { writes(2, "grep: cannot open\n"); return 1; }
    }
    char line[1024];
    int pos = 0;
    char c;
    while (syscall3(SYS_READ, fd, (long)&c, 1) == 1) {
        if (c == '\n' || pos >= 1022) {
            line[pos] = '\0';
            if (sstr(line, pat)) { writes(1, line); writes(1, "\n"); }
            pos = 0;
        } else {
            line[pos++] = c;
        }
    }
    if (pos > 0) {
        line[pos] = '\0';
        if (sstr(line, pat)) { writes(1, line); writes(1, "\n"); }
    }
    if (fd > 0) syscall1(SYS_CLOSE, fd);
    return 0;
}

static int app_wc(int argc, char **argv) {
    long fd = 0;
    if (argc >= 2) {
        fd = syscall4(SYS_OPENAT, AT_FDCWD, (long)argv[1], O_RDONLY, 0);
        if (fd < 0) { writes(2, "wc: cannot open\n"); return 1; }
    }
    uint64_t lines = 0, words = 0, bytes = 0;
    int in_word = 0;
    char buf[1024];
    long n;
    while ((n = syscall3(SYS_READ, fd, (long)buf, sizeof(buf))) > 0) {
        bytes += (uint64_t)n;
        for (long i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\n') lines++;
            if (c == ' ' || c == '\n' || c == '\t' || c == '\r') in_word = 0;
            else if (!in_word) { in_word = 1; words++; }
        }
    }
    write_uint(1, lines); writes(1, " ");
    write_uint(1, words); writes(1, " ");
    write_uint(1, bytes); writes(1, "\n");
    if (fd > 0) syscall1(SYS_CLOSE, fd);
    return 0;
}

static int app_sleep(int argc, char **argv) {
    if (argc < 2) return 1;
    struct timespec ts = { atoi_u(argv[1]), 0 };
    syscall2(SYS_NANOSLEEP, (long)&ts, 0);
    return 0;
}

static int app_env(char **envp) {
    for (int i = 0; envp[i]; i++) {
        writes(1, envp[i]);
        writes(1, "\n");
    }
    return 0;
}

static int dispatch(int argc, char **argv, char **envp) {
    if (argc == 0) return 0;
    const char *cmd = argv[0];
    if (scmp(cmd, "echo") == 0)  return app_echo(argc, argv);
    if (scmp(cmd, "pwd") == 0)   return app_pwd();
    if (scmp(cmd, "ls") == 0)    return app_ls(argc, argv);
    if (scmp(cmd, "cat") == 0)   return app_cat(argc, argv);
    if (scmp(cmd, "mkdir") == 0) return app_mkdir(argc, argv);
    if (scmp(cmd, "rm") == 0)    return app_rm(argc, argv);
    if (scmp(cmd, "cp") == 0)    return app_cp(argc, argv);
    if (scmp(cmd, "grep") == 0)  return app_grep(argc, argv);
    if (scmp(cmd, "wc") == 0)    return app_wc(argc, argv);
    if (scmp(cmd, "sleep") == 0) return app_sleep(argc, argv);
    if (scmp(cmd, "env") == 0)   return app_env(envp);
    if (scmp(cmd, "true") == 0)  return 0;
    if (scmp(cmd, "false") == 0) return 1;
    if (scmp(cmd, "cd") == 0)    return (argc > 1 && syscall1(SYS_CHDIR, (long)argv[1]) == 0) ? 0 : 1;
    if (scmp(cmd, "help") == 0) {
        writes(1, "NanoBox applets: sh, ls, cat, echo, pwd, cd, mkdir, rm, cp, grep, wc, env, sleep, true, false, exit\n");
        return 0;
    }
    writes(2, "nanobox: command not found\n");
    return 127;
}

static int app_sh(char **envp) {
    char line[512];
    char *argv[32];
    while (1) {
        writes(1, "nanobox# ");
        int pos = 0;
        char c;
        long r;
        while ((r = syscall3(SYS_READ, 0, (long)&c, 1)) == 1) {
            if (c == '\n') break;
            if (pos < 510) line[pos++] = c;
        }
        if (r <= 0 && pos == 0) break;
        line[pos] = '\0';
        int argc = 0;
        char *p = line;
        while (*p && argc < 31) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = '\0';
        }
        argv[argc] = 0;
        if (argc > 0 && scmp(argv[0], "exit") == 0) break;
        dispatch(argc, argv, envp);
    }
    return 0;
}

int main(int argc, char **argv, char **envp) {
    if (argc <= 1) return app_sh(envp);
    if (scmp(argv[1], "sh") == 0) return app_sh(envp);
    return dispatch(argc - 1, argv + 1, envp);
}

/* --- Entry Point (_start) --- */
__attribute__((naked)) void _start(void) {
    __asm__ volatile (
        "mov (%rsp), %rdi\n"          /* argc */
        "lea 8(%rsp), %rsi\n"         /* argv */
        "lea 16(%rsp,%rdi,8), %rdx\n" /* envp */
        "and $-16, %rsp\n"
        "call main\n"
        "mov %rax, %rdi\n"
        "mov $60, %rax\n"             /* SYS_EXIT */
        "syscall\n"
    );
}
