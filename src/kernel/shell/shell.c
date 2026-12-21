#include <fb.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <tty.h>
#include <keyboard.h>
#include <vfs.h>
#include <devfs.h>
#include <kprint.h>
#include <string.h>
#include <config_kernel.h>
#include <colors.h>

#define BYTES_PER_LINE 8
#define READRAM_MAX 4096

#define READ_SEG(name) ({ uint16_t v; __asm__ volatile("mov %%" #name ", %0" : "=r"(v)); v; })
#define READ_CR(n)     ({ uint64_t v; __asm__ volatile("mov %%cr" #n ", %0" : "=r"(v)); v; })
#define REG_COUNT 29

#define DISASM_MAX 4096

typedef struct {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rip, rflags;
} regs_t;

typedef struct {
    const char *name;
    uint64_t value;
} reg_entry_t;

static const char *regs64[16] = {
    "rax", "rcx", "rdx", "rbx",
    "rsp", "rbp", "rsi", "rdi",
    "r8", "r9", "r10", "r11",
    "r12", "r13", "r14", "r15"
};

static const char *regs32[16] = {
    "eax", "ecx", "edx", "ebx",
    "esp", "ebp", "esi", "edi",
    "r8d", "r9d", "r10d", "r11d",
    "r12d", "r13d", "r14d", "r15d"
};

static const char *regs16[16] = {
    "ax", "cx", "dx", "bx",
    "sp", "bp", "si", "di",
    "r8w", "r9w", "r10w", "r11w",
    "r12w", "r13w", "r14w", "r15w"
};

static const char *regs8[16] = {
    "al", "cl", "dl", "bl",
    "spl", "bpl", "sil", "dil",
    "r8b", "r9b", "r10b", "r11b",
    "r12b", "r13b", "r14b", "r15b"
};

__asm__(
    ".text\n"
    ".global regs_capture\n"
    "regs_capture:\n"
    "    mov %rax, 0(%rdi)\n"
    "    mov %rbx, 8(%rdi)\n"
    "    mov %rcx, 16(%rdi)\n"
    "    mov %rdx, 24(%rdi)\n"
    "    mov %rsi, 32(%rdi)\n"
    "    mov %rdi, 40(%rdi)\n"
    "    mov %rbp, 48(%rdi)\n"
    "    lea 8(%rsp), %rax\n"
    "    mov %rax, 56(%rdi)\n"
    "    mov %r8, 64(%rdi)\n"
    "    mov %r9, 72(%rdi)\n"
    "    mov %r10, 80(%rdi)\n"
    "    mov %r11, 88(%rdi)\n"
    "    mov %r12, 96(%rdi)\n"
    "    mov %r13, 104(%rdi)\n"
    "    mov %r14, 112(%rdi)\n"
    "    mov %r15, 120(%rdi)\n"
    "    mov (%rsp), %rax\n"
    "    mov %rax, 128(%rdi)\n"
    "    pushfq\n"
    "    pop %rax\n"
    "    mov %rax, 136(%rdi)\n"
    "    ret\n"
);

extern void regs_capture(regs_t *out);

char prompt[15] = "Kernel@Shell-> ";

static const char HEX[] = "0123456789ABCDEF";

static void shell_print(vfs_node_t *tty, const char *s) {
    vfs_write(tty, s, strlen(s));
}

static uint64_t read_efer(void) {
    uint32_t lo, hi;

    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080));

    return ((uint64_t)hi << 32) | lo;
}

static void collect_regs(reg_entry_t *e) {
    regs_t r;

    regs_capture(&r);

    int i = 0;

    e[i++] = (reg_entry_t){"rax", r.rax};
    e[i++] = (reg_entry_t){"rbx", r.rbx};
    e[i++] = (reg_entry_t){"rcx", r.rcx};
    e[i++] = (reg_entry_t){"rdx", r.rdx};
    e[i++] = (reg_entry_t){"rsi", r.rsi};
    e[i++] = (reg_entry_t){"rdi", r.rdi};
    e[i++] = (reg_entry_t){"rbp", r.rbp};
    e[i++] = (reg_entry_t){"rsp", r.rsp};
    e[i++] = (reg_entry_t){"r8",  r.r8};
    e[i++] = (reg_entry_t){"r9",  r.r9};
    e[i++] = (reg_entry_t){"r10", r.r10};
    e[i++] = (reg_entry_t){"r11", r.r11};
    e[i++] = (reg_entry_t){"r12", r.r12};
    e[i++] = (reg_entry_t){"r13", r.r13};
    e[i++] = (reg_entry_t){"r14", r.r14};
    e[i++] = (reg_entry_t){"r15", r.r15};
    e[i++] = (reg_entry_t){"rip", r.rip};
    e[i++] = (reg_entry_t){"rflags", r.rflags};
    e[i++] = (reg_entry_t){"cs", READ_SEG(cs)};
    e[i++] = (reg_entry_t){"ds", READ_SEG(ds)};
    e[i++] = (reg_entry_t){"es", READ_SEG(es)};
    e[i++] = (reg_entry_t){"fs", READ_SEG(fs)};
    e[i++] = (reg_entry_t){"gs", READ_SEG(gs)};
    e[i++] = (reg_entry_t){"ss", READ_SEG(ss)};
    e[i++] = (reg_entry_t){"cr0", READ_CR(0)};
    e[i++] = (reg_entry_t){"cr2", READ_CR(2)};
    e[i++] = (reg_entry_t){"cr3", READ_CR(3)};
    e[i++] = (reg_entry_t){"cr4", READ_CR(4)};
    e[i++] = (reg_entry_t){"efer", read_efer()};
}

static int u64_to_dec(uint64_t v, char *out) {
    char tmp[21];
    int n = 0;

    do {
        tmp[n++] = '0' + (v % 10);
        v /= 10;
    } while (v);

    for (int i = 0; i < n; i++) {
        out[i] = tmp[n - 1 - i];
    }

    return n;
}

static void print_reg(vfs_node_t *tty, const reg_entry_t *e) {
    char line[64];
    int p = 0;

    for (int i = 0; e->name[i]; i++) {
        line[p++] = e->name[i];
    }

    while (p < 8) {
        line[p++] = ' ';
    }

    line[p++] = '0';
    line[p++] = 'x';

    for (int s = 15; s >= 0; s--) {
        line[p++] = HEX[(e->value >> (s * 4)) & 0xF];
    }

    line[p++] = ' ';
    line[p++] = ' ';

    p += u64_to_dec(e->value, line + p);

    line[p++] = '\n';

    vfs_write(tty, line, p);
}

static bool name_eq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a;

        if (ca >= 'A' && ca <= 'Z') {
            ca += 32;
        }

        if (ca != *b) {
            return false;
        }

        a++;
        b++;
    }

    return *a == *b;
}

static char *next_token(char **p) {
    char *s = *p;

    while (*s == ' ') {
        s++;
    }

    if (!*s) {
        *p = s;
        return NULL;
    }

    char *start = s;

    while (*s && *s != ' ') {
        s++;
    }

    if (*s) {
        *s++ = '\0';
    }

    *p = s;

    return start;
}

void shell_info(vfs_node_t *tty, char *args) {
    char *sub = next_token(&args);

    if (!sub || strcmp(sub, "registers") != 0) {
        vfs_write(tty, "Usage: info registers [-r <reg>]\n", 33);
        return;
    }

    const char *only = NULL;
    char *tok;

    while ((tok = next_token(&args)) != NULL) {
        if (strcmp(tok, "-r") == 0) {
            only = next_token(&args);

            if (!only) {
                vfs_write(tty, "info: missing register name\n", 28);
                return;
            }
        } else {
            vfs_write(tty, "info: unknown option\n", 21);
            return;
        }
    }

    reg_entry_t regs[REG_COUNT];

    collect_regs(regs);

    if (!only) {
        for (int i = 0; i < REG_COUNT; i++) {
            print_reg(tty, &regs[i]);
        }

        return;
    }

    for (int i = 0; i < REG_COUNT; i++) {
        if (name_eq(only, regs[i].name)) {
            print_reg(tty, &regs[i]);
            return;
        }
    }

    vfs_write(tty, "info: unknown register\n", 23);
}

static bool parse_u64(const char *s, int base, uint64_t *out) {
    if (!s || !*s) {
        return false;
    }

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    }

    if (!*s) {
        return false;
    }

    uint64_t v = 0;

    for (; *s; s++) {
        int d;

        if (*s >= '0' && *s <= '9') {
            d = *s - '0';
        } else if (*s >= 'a' && *s <= 'f') {
            d = *s - 'a' + 10;
        } else if (*s >= 'A' && *s <= 'F') {
            d = *s - 'A' + 10;
        } else return false;

        if (d >= base) {
            return false;
        }

        v = v * base + d;
    }

    *out = v;

    return true;
}

static void dump_line(vfs_node_t *tty, uint64_t addr, size_t n) {
    char line[96];
    int p = 0;

    for (int i = 15; i >= 0; i--) {
        line[p++] = HEX[(addr >> (i * 4)) & 0xF];
    }

    line[p++] = ':';
    line[p++] = ' ';

    const volatile uint8_t *mem = (const volatile uint8_t *)addr;
    uint8_t b[BYTES_PER_LINE];

    for (size_t i = 0; i < n; i++) {
        b[i] = mem[i];
    }

    for (size_t i = 0; i < BYTES_PER_LINE; i++) {
        if (i < n) {
            line[p++] = HEX[b[i] >> 4];
            line[p++] = HEX[b[i] & 0xF];
        } else {
            line[p++] = ' ';
            line[p++] = ' ';
        }

        line[p++] = ' ';
    }

    line[p++] = '|';

    for (size_t i = 0; i < n; i++) {
        line[p++] = (b[i] >= 32 && b[i] < 127) ? (char)b[i] : '.';
    }

    line[p++] = '|';
    line[p++] = '\n';

    vfs_write(tty, line, p);
}

static void dump_file_line(vfs_node_t *tty, size_t offset, const uint8_t *data, size_t n) {
    char line[96];
    int p = 0;

    for (int i = 7; i >= 0; i--) {
        line[p++] = HEX[(offset >> (i * 4)) & 0xF];
    }

    line[p++] = ':';
    line[p++] = ' ';

    for (size_t i = 0; i < BYTES_PER_LINE; i++) {
        if (i < n) {
            line[p++] = HEX[data[i] >> 4];
            line[p++] = HEX[data[i] & 0xF];
        } else {
            line[p++] = ' ';
            line[p++] = ' ';
        }

        line[p++] = ' ';
    }

    line[p++] = '|';

    for (size_t i = 0; i < n; i++) {
        line[p++] = (data[i] >= 32 && data[i] < 127) ? (char)data[i] : '.';
    }

    line[p++] = '|';
    line[p++] = '\n';

    vfs_write(tty, line, p);
}

static const char *reg_name(unsigned r, unsigned size) {
    r &= 15;

    if (size == 8) {
        return regs64[r];
    }

    if (size == 4) {
        return regs32[r];
    }

    if (size == 2) {
        return regs16[r];
    }

    return regs8[r];
}

static void put_hex(char *out, uint64_t value) {
    static const char hex[] = "0123456789ABCDEF";

    char tmp[16];
    int n = 0;

    do {
        tmp[n++] = hex[value & 15];
        value >>= 4;
    } while (value);

    while (n > 0) {
        *out++ = tmp[--n];
    }
    
    *out = '\0';
}

static void print_instruction(vfs_node_t *tty, size_t offset, const char *mnemonic, const char *operand) {
    char line[128];
    int p = 0;

    static const char hex[] = "0123456789ABCDEF";

    for (int i = 7; i >= 0; i--) {
        line[p++] = hex[(offset >> (i * 4)) & 15];
    }

    line[p++] = ':';
    line[p++] = ' ';

    while (*mnemonic) {
        line[p++] = *mnemonic++;
    }

    while (p < 20) {
        line[p++] = ' ';
    }

    while (*operand && p < 120) {
        line[p++] = *operand++;
    }

    line[p++] = '\n';

    vfs_write(tty, line, p);
}

static void disasm_bytes(vfs_node_t *tty, const uint8_t *code, size_t length, uint64_t base) {
    size_t i = 0;

    while (i < length) {
        size_t start = i;

        uint8_t op = code[i++];
        uint8_t rex = 0;
        bool op16 = false;

        if (op == 0x66 && i < length) {
            op16 = true;
            op = code[i++];
        }

        if (op >= 0x40 && op <= 0x4F && i < length) {
            rex = op;
            op = code[i++];
        }

        unsigned size = (rex & 8) ? 8 : (op16 ? 2 : 4);

        char mnemonic[16] = {0};
        char operand[80] = {0};
        char hex[17];

        if (op == 0xFA) {
            strcpy(mnemonic, "cli");

        } else if (op == 0xFC) {
            strcpy(mnemonic, "cld");

        } else if (op == 0x90) {
            strcpy(mnemonic, "nop");

        } else if (op == 0xC3) {
            strcpy(mnemonic, "ret");

        } else if (op == 0xCC) {
            strcpy(mnemonic, "int3");

        } else if (op >= 0x50 && op <= 0x5F) {
            unsigned r = (op & 7) | ((rex & 1) ? 8 : 0);

            strcpy(mnemonic, op < 0x58 ? "push" : "pop");
            strcpy(operand, reg_name(r, op16 ? 2 : 8));

        } else if (op >= 0xB8 && op <= 0xBF) {
            unsigned r = (op & 7) | ((rex & 1) ? 8 : 0);
            unsigned bytes = size;

            if (i + bytes > length)
                goto invalid;

            uint64_t value = 0;

            for (unsigned j = 0; j < bytes; j++) {
                value |= (uint64_t)code[i++] << (j * 8);
            }

            strcpy(mnemonic, "mov");
            strcpy(operand, reg_name(r, size));
            strcat(operand, ", 0x");

            put_hex(hex, value);
            strcat(operand, hex);

        } else if (op == 0xEB) {
            if (i >= length) {
                goto invalid;
            }

            int8_t rel = (int8_t)code[i++];

            strcpy(mnemonic, "jmp");

            uint64_t target = base + i + rel;

            put_hex(hex, target);
            strcpy(operand, "0x");
            strcat(operand, hex);

        } else if (op == 0xE8 || op == 0xE9) {
            if (i + 4 > length) {
                goto invalid;
            }

            int32_t rel = (int32_t)((uint32_t)code[i] | ((uint32_t)code[i + 1] << 8) | ((uint32_t)code[i + 2] << 16) | ((uint32_t)code[i + 3] << 24));

            i += 4;

            strcpy(mnemonic, op == 0xE8 ? "call" : "jmp");

            uint64_t target = base + i + rel;

            put_hex(hex, target);
            strcpy(operand, "0x");
            strcat(operand, hex);

        } else if (op == 0x0F) {
            if (i + 2 > length) {
                goto invalid;
            }

            uint8_t op2 = code[i++];
            uint8_t modrm = code[i++];

            unsigned mod = modrm >> 6;
            unsigned cr = ((modrm >> 3) & 7) | ((rex & 4) ? 8 : 0);
            unsigned rm = (modrm & 7) | ((rex & 1) ? 8 : 0);

            if (mod != 3 || (op2 != 0x20 && op2 != 0x22)) {
                goto invalid;
            }

            strcpy(mnemonic, "mov");

            char crname[8] = "cr0";
            crname[2] = '0' + cr;

            if (op2 == 0x20) {
                strcpy(operand, regs64[rm]);
                strcat(operand, ", ");
                strcat(operand, crname);
            } else {
                strcpy(operand, crname);
                strcat(operand, ", ");
                strcat(operand, regs64[rm]);
            }

        } else if (
            op == 0x89 || op == 0x8B || op == 0x31 || op == 0x33 || op == 0x01 || op == 0x03 || op == 0x29 || op == 0x2B || op == 0x39 || op == 0x3B || op == 0x85) {
            if (i >= length) {
                goto invalid;
            }

            uint8_t modrm = code[i++];

            unsigned mod = modrm >> 6;
            unsigned reg = ((modrm >> 3) & 7) | ((rex & 4) ? 8 : 0);
            unsigned rm = (modrm & 7) | ((rex & 1) ? 8 : 0);

            if (mod != 3) {
                goto invalid;
            }

            const char *a = reg_name(reg, size);
            const char *b = reg_name(rm, size);

            switch (op) {
                case 0x89:
                    strcpy(mnemonic, "mov");
                    strcpy(operand, b);
                    strcat(operand, ", ");
                    strcat(operand, a);
                    break;

                case 0x8B:
                    strcpy(mnemonic, "mov");
                    strcpy(operand, a);
                    strcat(operand, ", ");
                    strcat(operand, b);
                    break;

                case 0x31:
                case 0x33:
                    strcpy(mnemonic, "xor");
                    break;

                case 0x01:
                case 0x03:
                    strcpy(mnemonic, "add");
                    break;

                case 0x29:
                case 0x2B:
                    strcpy(mnemonic, "sub");
                    break;

                case 0x39:
                case 0x3B:
                    strcpy(mnemonic, "cmp");
                    break;

                case 0x85:
                    strcpy(mnemonic, "test");
                    break;
            }

            if (op != 0x89 && op != 0x8B) {
                bool reverse = op == 0x33 || op == 0x03 || op == 0x2B || op == 0x3B;

                strcpy(operand, reverse ? a : b);
                strcat(operand, ", ");
                strcat(operand, reverse ? b : a);
            }

        } else {
            goto invalid;
        }

        print_instruction(tty, base + start, mnemonic, operand);
        continue;

    invalid:
        i = start + 1;

        strcpy(mnemonic, "db");
        put_hex(hex, code[start]);

        strcpy(operand, "0x");
        strcat(operand, hex);

        print_instruction(tty, base + start, mnemonic, operand);
    }
}

void shell_disasmram(vfs_node_t *tty, char *args) {
    uint64_t addr = 0;
    uint64_t count = 0;

    bool have_addr = false;
    bool have_count = false;

    char *tok;

    while ((tok = next_token(&args)) != NULL) {
        if (strcmp(tok, "-addr") == 0) {
            char *v = next_token(&args);

            if (!v || !parse_u64(v, 16, &addr)) {
                shell_print(tty, "disasmram: invalid address\n");
                return;
            }

            have_addr = true;
        } else if (strcmp(tok, "-c") == 0) {
            char *v = next_token(&args);

            if (!v || !parse_u64(v, 10, &count)) {
                shell_print(tty, "disasmram: invalid count\n");
                return;
            }

            have_count = true;
        } else {
            shell_print(tty, "disasmram: unknown option\n");
            return;
        }
    }

    if (!have_addr || !have_count || count == 0) {
        shell_print(tty, "Usage: disasmram -addr <HEX> -c <count>\n");
        return;
    }

    if (count > DISASM_MAX)
        count = DISASM_MAX;

    if (addr + count < addr) {
        shell_print(tty, "disasmram: address overflow\n");
        return;
    }

    uint8_t code[DISASM_MAX];

    const volatile uint8_t *mem =
        (const volatile uint8_t *)addr;

    for (size_t i = 0; i < (size_t)count; i++) {
        code[i] = mem[i];
    }

    shell_print(tty, "Disassembly:\n");

    disasm_bytes(tty, code, (size_t)count, addr);
}

void shell_readfile(vfs_node_t *tty, char *args) {
    char *path = NULL;
    uint64_t count = 0;
    bool have_count = false;

    char *tok;

    while ((tok = next_token(&args)) != NULL) {
        if (strcmp(tok, "-path") == 0) {
            path = next_token(&args);

            if (!path) {
                shell_print(tty, "readfile: missing path\n");
                return;
            }
        }
        else if (strcmp(tok, "-c") == 0) {
            char *v = next_token(&args);

            if (!v || !parse_u64(v, 10, &count)) {
                shell_print(tty, "readfile: invalid count\n");
                return;
            }

            have_count = true;
        } else {
            shell_print(tty, "readfile: unknown option\n");
            return;
        }
    }

    if (!path) {
        shell_print(tty, "Usage: readfile -path <file> [-c <count>]\n");
        return;
    }

    vfs_node_t *file = vfs_resolve(path);

    if (!file) {
        shell_print(tty, "readfile: file not found\n");
        return;
    }

    if (file->is_dir) {
        shell_print(tty, "readfile: is a directory\n");
        return;
    }

    size_t max = have_count ? (count < READRAM_MAX ? (size_t)count : READRAM_MAX) : READRAM_MAX;

    file->read_offset = 0;

    uint8_t buffer[BYTES_PER_LINE];
    size_t offset = 0;

    while (offset < max) {
        size_t remaining = max - offset;
        size_t wanted = remaining < sizeof(buffer) ? remaining : sizeof(buffer);

        size_t bytes = vfs_read(file, buffer, wanted);

        if (bytes == 0) {
            break;
        }

        dump_file_line(tty, offset, buffer, bytes);
        offset += bytes;
    }
}

void shell_readram(vfs_node_t *tty, char *args) {
    uint64_t addr = 0, count = 0;
    bool have_addr = false, have_count = false;

    char *tok;

    while ((tok = next_token(&args)) != NULL) {
        if (strcmp(tok, "-addr") == 0) {
            char *v = next_token(&args);

            if (!v || !parse_u64(v, 16, &addr)) {
                vfs_write(tty, "readram: invalid address\n", 25);
                return;
            }

            have_addr = true;
        } else if (strcmp(tok, "-c") == 0) {
            char *v = next_token(&args);

            if (!v || !parse_u64(v, 10, &count)) {
                vfs_write(tty, "readram: invalid count\n", 23);
                return;
            }

            have_count = true;
        } else {
            vfs_write(tty, "readram: unknown option\n", 24);
            return;
        }
    }

    if (!have_addr || !have_count || count == 0) {
        vfs_write(tty, "Usage: readram -addr <HEX> -c <count>\n", 38);
        return;
    }

    if (count > READRAM_MAX) {
        count = READRAM_MAX;
    }

    if (addr + count < addr) {
        vfs_write(tty, "readram: range overflow\n", 24);
        return;
    }

    for (uint64_t off = 0; off < count; off += BYTES_PER_LINE) {
        size_t n = count - off;

        if (n > BYTES_PER_LINE) {
            n = BYTES_PER_LINE;
        }

        dump_line(tty, addr + off, n);
    }
}

void shell_view(vfs_node_t *tty, const char *path) {
    if (!tty || !path || !path[0]) {
        vfs_write(tty, "Usage: view <file>\n", 18);
        return;
    }

    vfs_node_t *file = vfs_resolve(path);

    if (!file) {
        vfs_write(tty, "view: file not found\n", 20);
        return;
    }

    if (file->is_dir) {
        vfs_write(tty, "view: is a directory\n", 20);
        return;
    }

    file->read_offset = 0;

    char buffer[128];
    size_t bytes;

    while ((bytes = vfs_read(file, buffer, sizeof(buffer))) > 0) {
        vfs_write(tty, buffer, bytes);
    }
}

void shell_create_file(vfs_node_t *tty, char *path, char *text) {
    if (!tty || !path || !path[0]) {
        return;
    }

    char copy[256];
    size_t len = strlen(path);

    if (len >= sizeof(copy)) {
        vfs_write(tty, "createfile: path too long\n", 27);
        return;
    }

    memcpy(copy, path, len + 1);

    char *slash = NULL;

    for (char *p = copy; *p; p++) {
        if (*p == '/') {
            slash = p;
        }
    }

    char *filename;
    vfs_node_t *parent;

    if (slash) {
        filename = slash + 1;

        if (filename[0] == '\0') {
            vfs_write(tty, "createfile: invalid filename\n", 30);
            return;
        }

        if (slash == copy) {
            parent = vfs_get_root();
        } else {
            *slash = '\0';
            parent = vfs_resolve(copy);
        }
    } else {
        filename = copy;
        parent = vfs_get_cwd();
    }

    if (!parent || !parent->is_dir) {
        vfs_write(tty, "createfile: directory not found\n", 34);
        return;
    }

    vfs_node_t *file = vfs_create_file(parent, filename);

    if (!file) {
        vfs_write(tty, "createfile: creation failed\n", 29);
        return;
    }

    if (text && text[0]) {
        vfs_write(file, text, strlen(text));
    }
}

void shell_rm(vfs_node_t *tty, char *path) {
    while (*path == ' ') {
        path++;
    }

    size_t len = strlen(path);

    while (len > 0 && path[len - 1] == ' ') {
        path[--len] = '\0';
    }

    if (len == 0) {
        shell_print(tty, "Usage: rm <file>\n");
        return;
    }

    vfs_node_t *file = vfs_resolve(path);

    if (!file) {
        shell_print(tty, "rm: file not found\n");
        return;
    }

    if (file->is_dir) {
        shell_print(tty, "rm: is a directory\n");
        return;
    }

    if (!vfs_delete(file)) {
        shell_print(tty, "rm: cannot remove file\n");
        return;
    }
}

static void shell_print_padded(vfs_node_t *tty, const char *left, size_t width, const char *right) {
    shell_print(tty, left);

    size_t len = strlen(left);

    while (len < width) {
        shell_print(tty, " ");
        len++;
    }

    shell_print(tty, "  ");
    shell_print(tty, right);
    shell_print(tty, "\n");
}

static void shell_os(vfs_node_t *tty) {
    const char *logo[] = {
    BLUE "        @@@@@\n"       WHITE
        BLUE "           @@@\n"      WHITE
        BLUE "           @@@@\n"     WHITE
        BLUE "          @@@@@@\n"    WHITE
        BLUE "         @@@@@@@\n"    WHITE
        BLUE "        @@@@  @@@\n"   WHITE
        BLUE "       @@@     @@@\n"  WHITE
        BLUE "      @@@       @@@\n" WHITE
        BLUE "     @@@        @@\n"  WHITE
    };

    const char *info[] = {
        "LambdaOS64 System Information",
        "------------------------------",
        "",
        "CPU: QEMU Virtual CPU",
        "Vendor: AuthenticAMD",
        "",
        "Uptime: 1.79 seconds",
        "",
        "Memory: 510976 kB",
        "Free: 0 kB",
    };

    shell_print(tty, "\n");

    for (size_t i = 0; i < 10; i++) {
        shell_print_padded(tty, logo[i], 20, info[i]);
    }

    shell_print(tty, "\n");
}

void shell_run(void) {
    // while (1) {}
    kclear_screen();
    tty_t *t0 = create_tty("/dev/tty1");
    flush_keyboard_buffer();
    keyboard_debug_count = 0;

    vfs_node_t *tty1 = vfs_resolve_path("/dev/tty1");

    if (!tty1) {
        log_error("TTY1 Not Found!\n");
        return;
    }

    devfs_device_t *dev = (devfs_device_t *)tty1->internal;
    tty_t *terminal = (tty_t *)dev->private_data;

    if (!terminal) {
        log_error("TTY0 has no terminal!\n");
        return;
    }

    char input[256];

    tty_clear(terminal);
    keyboard_enabled = true;

    vfs_write(tty1, "Welcome to LambdaOS64!\n", 23);

    shell_ready = true;

    while (1) {
        vfs_write(tty1, prompt, 15);

        shell_readline(tty1, input, sizeof(input));

        if (shell_clear_requested) {
            shell_clear_requested = false;
            tty_clear(terminal);
        }

        if (strcmp(input, "help") == 0) {
            const char *h = "Commands: help, clear, echo, ls, cd <dir>\n"
                "view <files>, readram -addr <addr> -c <count>\n" 
                "info registers, info registers -r <reg>\n"
                "createfile <name> <text>, rm <file>\n" 
                "readfile -path <file> -c <count> mkdir <dir>\n";
            vfs_write(tty1, h, strlen(h));
        } else if (strcmp(input, "clear") == 0) {
            tty_clear(terminal);
        } else if (strncmp(input, "echo ", 5) == 0) {
            vfs_write(tty1, input + 5, strlen(input + 5));
            vfs_write(tty1, "\n", 1);
        } else if (strcmp(input, "ls") == 0) {
            vfs_node_t *cwd = vfs_get_cwd();

            if (cwd) {
                vfs_ls(cwd, tty1);
            }
        } else if (strcmp(input, "cd") == 0) {
            vfs_cd("/");
        } else if (strncmp(input, "cd ", 3) == 0) {
            const char *path = input + 3;

            if (!vfs_cd(path)) {
                vfs_write(tty1, "cd: Directory not found\n", 25);
            }
        } else if (strncmp(input, "view ", 5) == 0) {
            shell_view(tty1, input + 5);
        } else if (strncmp(input, "readram", 7) == 0 && (input[7] == ' ' || input[7] == '\0')) {
            shell_readram(tty1, input + (input[7] ? 8 : 7));
        } else if (strncmp(input, "info", 4) == 0 && (input[4] == ' ' || input[4] == '\0')) {
            shell_info(tty1, input + (input[4] ? 5 : 4));
        } else if (strncmp(input, "createfile ", 11) == 0) {
            char *args = input + 11;
            char *path = next_token(&args);

            if (!path) {
                vfs_write(tty1, "Usage: createfile <name> <text>\n", 33);
                continue;
            }

            while (*args == ' ') {
                args++;
            } 

            shell_create_file(tty1, path, args);
        } else if (strncmp(input, "rm", 2) == 0 && (input[2] == ' ' || input[2] == '\0')) {
            shell_rm(tty1, input + (input[2] ? 3 : 2));
        } else if (strncmp(input, "readfile", 8) == 0 && (input[8] == ' ' || input[8] == '\0')) {
            shell_readfile(tty1, input + (input[8] ? 9 : 8));
        } else if (strncmp(input, "disasmram", 9) == 0 && (input[9] == ' ' || input[9] == '\0')) {
            shell_disasmram(tty1, input + (input[9] ? 10 : 9));
        } else if (strncmp(input, "mkdir ", 6) == 0) {
            vfs_node_t *cwd = vfs_get_cwd();

            if (cwd) {
                vfs_mkdir(cwd, input + 6);
            }
        } else if (strcmp(input, "os") == 0) {
            shell_os(tty1);
        }
        
        else if (input[0] != '\0') {
            vfs_write(tty1, "Unknown command\n", 16);
        }
    }
}