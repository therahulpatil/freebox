/*
 * NanoOS v0.2 - Ultra-lightweight bare-metal x86 OS (< 16 KB total)
 * Features:
 *   - Dual output: VGA text mode (0xB8000) + Serial COM1 (0x3F8) for headless/DevOps
 *   - Dual input: PS/2 keyboard + Serial COM1 RX
 *   - In-memory filesystem (RAMFS): ls, touch, write, cat, rm
 *   - Environment store: set, get, env
 *   - System utilities: help, clear, echo, uname, mem, halt, reboot
 */

#include <stdint.h>
#include <stddef.h>

/* --- Hardware I/O --- */
static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

/* --- Serial COM1 (0x3F8) for headless / DevOps / CI --- */
#define COM1 0x3F8

static void serial_init(void) {
    outb(COM1 + 1, 0x00); /* Disable interrupts */
    outb(COM1 + 3, 0x80); /* Enable DLAB */
    outb(COM1 + 0, 0x03); /* 38400 baud */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); /* 8N1 */
    outb(COM1 + 2, 0xC7); /* Enable FIFO */
    outb(COM1 + 4, 0x0B); /* IRQs enabled, RTS/DSR set */
}

static void serial_putchar(char c) {
    if (c == '\n') {
        while (!(inb(COM1 + 5) & 0x20));
        outb(COM1, '\r');
    }
    while (!(inb(COM1 + 5) & 0x20));
    outb(COM1, (uint8_t)c);
}

static int serial_has_data(void) {
    return inb(COM1 + 5) & 1;
}

static char serial_getchar(void) {
    char c = (char)inb(COM1);
    return (c == '\r') ? '\n' : c;
}

/* --- VGA Text Mode --- */
#define VGA_MEM ((volatile uint16_t *)0xB8000)
#define VGA_COLS 80
#define VGA_ROWS 25
#define COLOR_DEFAULT 0x0F
#define COLOR_PROMPT  0x0A
#define COLOR_INFO    0x0B
#define COLOR_ERR     0x0C

static int cursor_x = 0;
static int cursor_y = 0;
static uint8_t current_color = COLOR_DEFAULT;

static void update_cursor(void) {
    uint16_t pos = (uint16_t)(cursor_y * VGA_COLS + cursor_x);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

static void scroll(void) {
    if (cursor_y < VGA_ROWS) return;
    for (int y = 0; y < VGA_ROWS - 1; y++) {
        for (int x = 0; x < VGA_COLS; x++) {
            VGA_MEM[y * VGA_COLS + x] = VGA_MEM[(y + 1) * VGA_COLS + x];
        }
    }
    for (int x = 0; x < VGA_COLS; x++) {
        VGA_MEM[(VGA_ROWS - 1) * VGA_COLS + x] = (uint16_t)' ' | ((uint16_t)current_color << 8);
    }
    cursor_y = VGA_ROWS - 1;
}

static void clear_screen(void) {
    for (int i = 0; i < VGA_COLS * VGA_ROWS; i++) {
        VGA_MEM[i] = (uint16_t)' ' | ((uint16_t)current_color << 8);
    }
    cursor_x = 0;
    cursor_y = 0;
    update_cursor();
}

static void putchar(char c) {
    serial_putchar(c);
    if (c == '\n') {
        cursor_x = 0;
        cursor_y++;
    } else if (c == '\b') {
        if (cursor_x > 0) {
            cursor_x--;
            VGA_MEM[cursor_y * VGA_COLS + cursor_x] = (uint16_t)' ' | ((uint16_t)current_color << 8);
        }
    } else {
        VGA_MEM[cursor_y * VGA_COLS + cursor_x] = (uint16_t)c | ((uint16_t)current_color << 8);
        cursor_x++;
        if (cursor_x >= VGA_COLS) {
            cursor_x = 0;
            cursor_y++;
        }
    }
    scroll();
    update_cursor();
}

static void print(const char *s) {
    while (*s) putchar(*s++);
}

static void print_uint(uint32_t n) {
    char buf[12];
    int i = 0;
    if (n == 0) { putchar('0'); return; }
    while (n > 0) {
        buf[i++] = (char)('0' + (n % 10));
        n /= 10;
    }
    while (i > 0) putchar(buf[--i]);
}

/* --- Minimal String Helpers --- */
static size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return *(const unsigned char *)a - *(const unsigned char *)b;
}

static int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == '\0') return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}

static void strcpy_s(char *dst, const char *src, size_t max) {
    size_t i = 0;
    while (i + 1 < max && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* --- PS/2 Keyboard + Serial Input --- */
static const char scancode_map[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=','\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0,'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,'\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' '
};

static char read_key(void) {
    while (1) {
        if (serial_has_data()) {
            return serial_getchar();
        }
        if (inb(0x64) & 1) {
            uint8_t sc = inb(0x60);
            if (sc < 128 && scancode_map[sc]) {
                return scancode_map[sc];
            }
        }
    }
}

static void read_line(char *buf, int max_len) {
    int i = 0;
    while (1) {
        char c = read_key();
        if (c == '\n') {
            putchar('\n');
            buf[i] = '\0';
            return;
        } else if (c == '\b' || c == 127) {
            if (i > 0) {
                i--;
                putchar('\b');
            }
        } else if (c >= 32 && c < 127 && i < max_len - 1) {
            buf[i++] = c;
            putchar(c);
        }
    }
}

/* --- In-Memory Filesystem (RAMFS) --- */
#define MAX_FILES 16
#define MAX_FILENAME 24
#define MAX_FILESIZE 256

typedef struct {
    int used;
    char name[MAX_FILENAME];
    char data[MAX_FILESIZE];
    uint32_t size;
} ramfile_t;

static ramfile_t ramfs[MAX_FILES];

static int fs_find(const char *name) {
    for (int i = 0; i < MAX_FILES; i++) {
        if (ramfs[i].used && strcmp(ramfs[i].name, name) == 0) return i;
    }
    return -1;
}

static void fs_ls(void) {
    int count = 0;
    for (int i = 0; i < MAX_FILES; i++) {
        if (ramfs[i].used) {
            print(ramfs[i].name);
            print("  (");
            print_uint(ramfs[i].size);
            print(" bytes)\n");
            count++;
        }
    }
    if (count == 0) print("(empty)\n");
}

static void fs_touch(const char *name) {
    if (!name[0]) { print("Usage: touch <file>\n"); return; }
    if (fs_find(name) >= 0) return;
    for (int i = 0; i < MAX_FILES; i++) {
        if (!ramfs[i].used) {
            ramfs[i].used = 1;
            strcpy_s(ramfs[i].name, name, MAX_FILENAME);
            ramfs[i].data[0] = '\0';
            ramfs[i].size = 0;
            return;
        }
    }
    print("RAMFS full.\n");
}

static void fs_write(const char *args) {
    char name[MAX_FILENAME];
    int i = 0;
    while (args[i] && args[i] != ' ' && i < MAX_FILENAME - 1) {
        name[i] = args[i];
        i++;
    }
    name[i] = '\0';
    if (!name[0] || args[i] != ' ') {
        print("Usage: write <file> <text>\n");
        return;
    }
    const char *text = args + i + 1;
    int idx = fs_find(name);
    if (idx < 0) {
        fs_touch(name);
        idx = fs_find(name);
        if (idx < 0) return;
    }
    strcpy_s(ramfs[idx].data, text, MAX_FILESIZE);
    ramfs[idx].size = (uint32_t)strlen(ramfs[idx].data);
}

static void fs_cat(const char *name) {
    int idx = fs_find(name);
    if (idx < 0) { print("File not found.\n"); return; }
    print(ramfs[idx].data);
    putchar('\n');
}

static void fs_rm(const char *name) {
    int idx = fs_find(name);
    if (idx < 0) { print("File not found.\n"); return; }
    ramfs[idx].used = 0;
}

/* --- Environment Store --- */
#define MAX_ENVS 16
#define MAX_KEY 24
#define MAX_VAL 64

typedef struct {
    int used;
    char key[MAX_KEY];
    char val[MAX_VAL];
} env_t;

static env_t envs[MAX_ENVS];

static void env_set(const char *args) {
    char key[MAX_KEY];
    int i = 0;
    while (args[i] && args[i] != '=' && i < MAX_KEY - 1) {
        key[i] = args[i];
        i++;
    }
    key[i] = '\0';
    if (!key[0] || args[i] != '=') {
        print("Usage: set <KEY>=<VALUE>\n");
        return;
    }
    const char *val = args + i + 1;
    for (int j = 0; j < MAX_ENVS; j++) {
        if (envs[j].used && strcmp(envs[j].key, key) == 0) {
            strcpy_s(envs[j].val, val, MAX_VAL);
            return;
        }
    }
    for (int j = 0; j < MAX_ENVS; j++) {
        if (!envs[j].used) {
            envs[j].used = 1;
            strcpy_s(envs[j].key, key, MAX_KEY);
            strcpy_s(envs[j].val, val, MAX_VAL);
            return;
        }
    }
    print("Env store full.\n");
}

static void env_get(const char *key) {
    for (int j = 0; j < MAX_ENVS; j++) {
        if (envs[j].used && strcmp(envs[j].key, key) == 0) {
            print(envs[j].val);
            putchar('\n');
            return;
        }
    }
    print("(unset)\n");
}

static void env_list(void) {
    for (int j = 0; j < MAX_ENVS; j++) {
        if (envs[j].used) {
            print(envs[j].key);
            putchar('=');
            print(envs[j].val);
            putchar('\n');
        }
    }
}

/* --- Command Dispatcher --- */
static void execute(const char *cmd) {
    if (cmd[0] == '\0') return;
    if (strcmp(cmd, "help") == 0) {
        print("System : help, clear, uname, mem, echo <msg>, halt, reboot\n");
        print("RAMFS  : ls, touch <f>, write <f> <txt>, cat <f>, rm <f>\n");
        print("Env    : env, set <K>=<V>, get <K>\n");
    } else if (strcmp(cmd, "clear") == 0) {
        clear_screen();
    } else if (strncmp(cmd, "echo ", 5) == 0) {
        print(cmd + 5);
        putchar('\n');
    } else if (strcmp(cmd, "uname") == 0) {
        print("NanoOS v0.2 (x86 32-bit bare-metal, <16KB, VGA+COM1)\n");
    } else if (strcmp(cmd, "mem") == 0) {
        int used_f = 0;
        for (int i = 0; i < MAX_FILES; i++) if (ramfs[i].used) used_f++;
        print("RAMFS files: "); print_uint((uint32_t)used_f);
        print("/"); print_uint(MAX_FILES); putchar('\n');
    } else if (strcmp(cmd, "ls") == 0) {
        fs_ls();
    } else if (strncmp(cmd, "touch ", 6) == 0) {
        fs_touch(cmd + 6);
    } else if (strncmp(cmd, "write ", 6) == 0) {
        fs_write(cmd + 6);
    } else if (strncmp(cmd, "cat ", 4) == 0) {
        fs_cat(cmd + 4);
    } else if (strncmp(cmd, "rm ", 3) == 0) {
        fs_rm(cmd + 3);
    } else if (strcmp(cmd, "env") == 0) {
        env_list();
    } else if (strncmp(cmd, "set ", 4) == 0) {
        env_set(cmd + 4);
    } else if (strncmp(cmd, "get ", 4) == 0) {
        env_get(cmd + 4);
    } else if (strcmp(cmd, "halt") == 0) {
        print("System halted.\n");
        __asm__ volatile ("cli; hlt");
    } else if (strcmp(cmd, "reboot") == 0) {
        outb(0x64, 0xFE);
    } else {
        current_color = COLOR_ERR;
        print("Unknown command. Type 'help'.\n");
        current_color = COLOR_DEFAULT;
    }
}

void kernel_main(void) {
    serial_init();
    clear_screen();
    current_color = COLOR_INFO;
    print("========================================\n");
    print("  NanoOS v0.2 - Lighter than BusyBox!   \n");
    print("========================================\n");
    current_color = COLOR_DEFAULT;
    print("Type 'help' for commands.\n\n");

    char buf[128];
    while (1) {
        current_color = COLOR_PROMPT;
        print("nano> ");
        current_color = COLOR_DEFAULT;
        read_line(buf, sizeof(buf));
        execute(buf);
    }
}
