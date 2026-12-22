// Pictures in PNG files. Windows reads and writes them, with its part called WIC (Windows Imaging
// Component), so we don't need a library.
#ifndef PICTURE_H
#define PICTURE_H

#include <stdbool.h>
#include <stdint.h>
#include <wchar.h>

typedef struct {
    uint32_t *pixels; // 0xRRGGBB, row after row, or NULL if there is no picture
    int width, height;
} Picture;

// Replaces the file if it exists. A picture that is bigger than this becomes smaller and keeps its
// shape. 0 means that it can have any size. If it returns false, there is no file.
bool picture_save(const wchar_t *path, const uint32_t *pixels, int width, int height,
                  int max_width, int max_height);

// Returns false if there is no such file, or if it isn't a picture. Use picture_free afterwards.
bool picture_load(const wchar_t *path, Picture *picture);
void picture_free(Picture *picture); // also works if it's empty

// The biggest size with the picture's shape that fits in this one.
void picture_fit(int width, int height, int max_width, int max_height, int *new_width, int *new_height);

#endif
