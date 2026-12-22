// Made by tools/make-images.ps1. Change the drawing there.
#ifndef LOGO_H
#define LOGO_H

// Where the logo is on the start screen, and how big each square of the drawing is.
#define LOGO_SCALE 6
#define LOGO_LEFT 264
#define LOGO_TOP 52

typedef struct {
    int left, top, width, height, color;
} LogoPiece;

// Later rectangles cover earlier ones.
static const LogoPiece logo[] = {
    {1, 1, 30, 24, 0x000000},
    {2, 2, 28, 22, 0xAAAAAA},
    {2, 2, 28, 1, 0xFFFFFF},
    {2, 2, 1, 22, 0xFFFFFF},
    {3, 23, 27, 1, 0x555555},
    {29, 3, 1, 21, 0x555555},
    {4, 4, 24, 17, 0x000000},
    {5, 5, 22, 15, 0x0000AA},
    {9, 7, 14, 9, 0x000000},
    {10, 8, 12, 7, 0xAAAAAA},
    {10, 8, 12, 1, 0xFFFFFF},
    {11, 9, 10, 5, 0x000000},
    {12, 10, 1, 1, 0xFFFF55},
    {13, 11, 1, 1, 0xFFFF55},
    {12, 12, 1, 1, 0xFFFF55},
    {15, 12, 3, 1, 0xFFFFFF},
    {14, 16, 4, 1, 0x000000},
    {11, 17, 10, 1, 0xAAAAAA},
    {25, 22, 2, 1, 0x55FF55},
    {11, 25, 10, 2, 0x000000},
    {12, 25, 8, 2, 0x555555},
    {5, 27, 22, 4, 0x000000},
    {6, 28, 20, 2, 0xAAAAAA},
    {6, 28, 20, 1, 0xFFFFFF},
    {8, 29, 16, 1, 0x555555},
};

#endif
