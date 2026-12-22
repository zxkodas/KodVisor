#include "draw.h"

#include <math.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

#define NORMAL_DPI 96

int draw_scale(const Canvas *canvas, int size)
{
    return MulDiv(size, canvas->dpi, NORMAL_DPI);
}

bool draw_create(Canvas *canvas, int dpi)
{
    static const struct {
        const wchar_t *name;
        int size, weight;
    } fonts[FONT_COUNT] = {
        [FONT_NORMAL] = {L"Segoe UI", 15, FW_NORMAL},
        [FONT_SMALL] = {L"Segoe UI", 12, FW_NORMAL},
        [FONT_BOLD] = {L"Segoe UI", 15, FW_SEMIBOLD},
        [FONT_MAIN] = {L"Segoe UI", 18, FW_SEMIBOLD},
        [FONT_NAME] = {L"Bahnschrift", 19, FW_SEMIBOLD},
        [FONT_TITLE] = {L"Bahnschrift", 22, FW_SEMIBOLD},
        [FONT_LARGE] = {L"Bahnschrift", 38, FW_SEMIBOLD},
        [FONT_ICON] = {L"Segoe MDL2 Assets", 16, FW_NORMAL},
        [FONT_BIG_ICON] = {L"Segoe MDL2 Assets", 52, FW_NORMAL},
    };
    canvas->dpi = dpi;
    canvas->dc = CreateCompatibleDC(NULL);
    if (!canvas->dc) return false;
    SetBkMode(canvas->dc, TRANSPARENT); // letters don't bring their own background
    for (int i = 0; i < FONT_COUNT; i++) {
        // A negative height is the size of the letters without the space between two lines.
        canvas->fonts[i] = CreateFontW(-draw_scale(canvas, fonts[i].size), 0, 0, 0, fonts[i].weight,
                                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                       fonts[i].name);
        if (!canvas->fonts[i]) return false;
    }
    return true;
}

bool draw_resize(Canvas *canvas, int width, int height)
{
    if (width == canvas->width && height == canvas->height) return true;
    const BITMAPINFO format = {.bmiHeader = {
        .biSize = sizeof(BITMAPINFOHEADER), .biPlanes = 1, .biBitCount = 32,
        .biWidth = width, .biHeight = -height // negative: the first row is at the top
    }};
    void *pixels;
    HBITMAP bitmap = CreateDIBSection(canvas->dc, &format, DIB_RGB_COLORS, &pixels, NULL, 0);
    if (!bitmap) return false;
    HGDIOBJ old = SelectObject(canvas->dc, bitmap);
    if (canvas->bitmap) DeleteObject(canvas->bitmap);
    else canvas->old_bitmap = old;
    canvas->bitmap = bitmap;
    canvas->pixels = pixels;
    canvas->width = width;
    canvas->height = height;
    return true;
}

void draw_destroy(Canvas *canvas)
{
    // Windows can't delete things that are still in use, so the first bitmap comes back.
    if (canvas->bitmap) {
        SelectObject(canvas->dc, canvas->old_bitmap);
        DeleteObject(canvas->bitmap);
    }
    if (canvas->dc) DeleteDC(canvas->dc);
    for (int i = 0; i < FONT_COUNT; i++) {
        if (canvas->fonts[i]) DeleteObject(canvas->fonts[i]);
    }
    *canvas = (Canvas){0};
}

// Mixes two colors. "amount" is how much of the new one: from 0 to 256.
static uint32_t mix(uint32_t old, uint32_t new, uint32_t amount)
{
    // Red and blue are far enough from each other to be calculated together.
    uint32_t red_blue = ((old & 0xFF00FF) * (256 - amount) + (new & 0xFF00FF) * amount) >> 8;
    uint32_t green = ((old & 0x00FF00) * (256 - amount) + (new & 0x00FF00) * amount) >> 8;
    return (red_blue & 0xFF00FF) | (green & 0x00FF00);
}

// How much of this pixel is inside the box: from 0 to 256. Pixels on the edge of a round corner
// get a mix of both colors, because otherwise the corner would look like stairs. This is called
// antialiasing.
static uint32_t amount_inside(const RECT *box, int radius, int x, int y)
{
    if (x < box->left || x >= box->right || y < box->top || y >= box->bottom) return 0;
    // How far the pixel's middle is outside the straight part. Not positive: it's in it.
    float middle_x = x + 0.5f, middle_y = y + 0.5f;
    float out_x = max(box->left + radius - middle_x, middle_x - (box->right - radius));
    float out_y = max(box->top + radius - middle_y, middle_y - (box->bottom - radius));
    if (out_x <= 0 || out_y <= 0) return 256;
    // Otherwise the distance to the center of the corner's circle decides.
    float inside = radius - sqrtf(out_x * out_x + out_y * out_y) + 0.5f;
    return inside <= 0 ? 0 : inside >= 1 ? 256 : (uint32_t)(inside * 256);
}

static int fitting_radius(const RECT *box, int radius)
{
    return max(0, min(radius, min(box->right - box->left, box->bottom - box->top) / 2));
}

void draw_box(Canvas *canvas, RECT box, int radius, uint32_t color)
{
    GdiFlush(); // Windows may still have letters to draw, which must come first
    radius = fitting_radius(&box, radius);
    for (int y = max(box.top, 0); y < min(box.bottom, canvas->height); y++) {
        uint32_t *row = canvas->pixels + (size_t)y * canvas->width;
        for (int x = max(box.left, 0); x < min(box.right, canvas->width); x++) {
            row[x] = mix(row[x], color, amount_inside(&box, radius, x, y));
        }
    }
}

void draw_ring(Canvas *canvas, RECT box, int radius, int line, uint32_t color)
{
    GdiFlush();
    RECT hole = box;
    InflateRect(&hole, -line, -line);
    radius = fitting_radius(&box, radius);
    int hole_radius = fitting_radius(&hole, radius - line);
    for (int y = max(box.top, 0); y < min(box.bottom, canvas->height); y++) {
        uint32_t *row = canvas->pixels + (size_t)y * canvas->width;
        for (int x = max(box.left, 0); x < min(box.right, canvas->width); x++) {
            uint32_t outside = amount_inside(&box, radius, x, y);
            uint32_t inside = amount_inside(&hole, hole_radius, x, y);
            if (outside > inside) row[x] = mix(row[x], color, outside - inside);
        }
    }
}

void draw_panel(Canvas *canvas, RECT box, int radius, int line, uint32_t color, uint32_t border)
{
    draw_box(canvas, box, radius, border);
    InflateRect(&box, -line, -line);
    draw_box(canvas, box, radius - line, color);
}

void draw_darken(Canvas *canvas)
{
    GdiFlush();
    size_t count = (size_t)canvas->width * canvas->height;
    for (size_t i = 0; i < count; i++) canvas->pixels[i] = mix(canvas->pixels[i], 0, 160);
}

void draw_picture(Canvas *canvas, RECT box, const Picture *picture)
{
    int width, height;
    picture_fit(picture->width, picture->height, box.right - box.left, box.bottom - box.top, &width, &height);
    const BITMAPINFO format = {.bmiHeader = {
        .biSize = sizeof(BITMAPINFOHEADER), .biPlanes = 1, .biBitCount = 32,
        .biWidth = picture->width, .biHeight = -picture->height
    }};
    SetStretchBltMode(canvas->dc, HALFTONE); // mixes pixels, so small pictures stay readable
    SetBrushOrgEx(canvas->dc, 0, 0, NULL);   // Windows wants this after HALFTONE
    StretchDIBits(canvas->dc, (box.left + box.right - width) / 2, (box.top + box.bottom - height) / 2,
                  width, height, 0, 0, picture->width, picture->height, picture->pixels, &format,
                  DIB_RGB_COLORS, SRCCOPY);
}

static int use_text(Canvas *canvas, RECT *box, const wchar_t *text, Font font, uint32_t color,
                    UINT format)
{
    SelectObject(canvas->dc, canvas->fonts[font]);
    // Windows wants the color in the other order: blue, green, red.
    SetTextColor(canvas->dc, RGB(color >> 16 & 0xFF, color >> 8 & 0xFF, color & 0xFF));
    // Without DT_NOPREFIX, a "&" in a name would underline the next letter.
    return DrawTextW(canvas->dc, text, -1, box, format | DT_NOPREFIX);
}

void draw_text(Canvas *canvas, RECT box, const wchar_t *text, Font font, uint32_t color, UINT format)
{
    use_text(canvas, &box, text, font, color, format | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
}

int draw_text_width(Canvas *canvas, const wchar_t *text, Font font)
{
    RECT box = {0};
    use_text(canvas, &box, text, font, 0, DT_SINGLELINE | DT_CALCRECT); // only measures
    return box.right;
}

// DT_EDITCONTROL also breaks words that are longer than a line, such as paths.
#define LINES (DT_WORDBREAK | DT_EDITCONTROL)

void draw_lines(Canvas *canvas, RECT box, const wchar_t *text, Font font, uint32_t color, UINT format)
{
    use_text(canvas, &box, text, font, color, format | LINES);
}

int draw_lines_height(Canvas *canvas, int width, const wchar_t *text, Font font)
{
    RECT box = {0, 0, width, 0};
    use_text(canvas, &box, text, font, 0, LINES | DT_CALCRECT); // only measures
    return box.bottom;
}
