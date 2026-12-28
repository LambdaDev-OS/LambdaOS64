#ifndef STRING_H
#define STRING_H

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

#define BUF_SIZE 4096

int memcmp(const void* s1, const void* s2, size_t n);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, int n);
int strlen(const char *s);
int strcasecmp(const char* a, const char* b);
int snprintf(char *buffer, size_t size, const char *fmt, ...);
int sprintf(char *out, const char *fmt, ...);

char *strdup(const char* s);
char *strtok(char* str, const char* delimiters);
char *strncpy(char *dest, const char *src, size_t n);
char *fmt_func(const char *fmt, va_list args);
char *strcpy(char* dest, const char* src);
char *strcat(char* dest, const char* src);
char *strchr(const char *str, int c);

void itoa(int value, char* str, int base);
void ftoa(double value, char* buffer, int precision);
void u64toa(uint64_t value, char *str, int base);
void append_string(char *out, size_t *i, const char *s);
void *memcpy(void* dest, const void* src, size_t n);
void *memset(void* dest, int c, size_t n);
void *memmove(void *dest, const void *src, size_t n);
char *rm_quote(const char *str);

#endif
