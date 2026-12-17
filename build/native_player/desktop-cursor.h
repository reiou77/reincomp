#pragma once
// The last line in controller.conf holds a square of unassociated RGBA.
// Only the window reads it. The game keeps reading the small settings prefix.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { POINTER_SIDE = 96, POINTER_BYTES = POINTER_SIDE * POINTER_SIDE * 4 };
typedef struct {
    int size, x, y;  // size in logical pixels, hotspot in the source square
    uint8_t rgba[POINTER_BYTES];
} DesktopPointer;

static inline int pointer_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

// A missing or malformed pointer always means the system cursor.
static inline int pointer_parse(DesktopPointer *out, const char *value) {
    if (strncmp(value, "custom,", 7)) return 0;
    int size, x, y, n = 0;
    if (sscanf(value + 7, "%2d,%2d,%2d,%n", &size, &x, &y, &n) != 3 || !n ||
        size < 16 || size > 96 || x < 0 || x >= POINTER_SIDE || y < 0 || y >= POINTER_SIDE) return 0;
    const char *pixels = value + 7 + n;
    if (strcspn(pixels, "\r\n") != POINTER_BYTES * 2) return 0;
    int visible = 0;
    for (int i = 0; i < POINTER_BYTES; i++) {
        const int a = pointer_digit(pixels[2*i]), b = pointer_digit(pixels[2*i + 1]);
        if (a < 0 || b < 0) return 0;
        out->rgba[i] = (uint8_t)(a * 16 + b);
        if (i % 4 == 3 && out->rgba[i]) visible = 1;
    }
    out->size = size;
    out->x = x;
    out->y = y;
    return visible;
}

static inline int pointer_read(FILE *file, DesktopPointer *out) {
    const int limit = POINTER_BYTES * 2 + 4096;
    char *text = (char *)malloc(limit + 1);
    if (!text) return 0;
    size_t length = fread(text, 1, limit + 1, file);
    int ok = 0;
    if (length <= (size_t)limit && !ferror(file)) {
        text[length] = 0;
        const char *line = !strncmp(text, "pointer=", 8) ? text : strstr(text, "\npointer=");
        if (line) ok = pointer_parse(out, line + (*line == '\n' ? 9 : 8));
    }
    free(text);
    return ok;
}
