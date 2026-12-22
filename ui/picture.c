// WIC is made of "objects": each one has functions of its own, and we give it back with Release.
// This way of offering functions is called COM. Every function returns a code, which says whether
// it worked. So each step here only happens if the one before did.
#define COBJMACROS // makes COM's functions easier to use from C
#include "picture.h"

#include <stdlib.h>
#include <windows.h>
#include <wincodec.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

#define MAX_SIZE 4096 // of a file that we load. A damaged one could ask for any amount of memory

void picture_fit(int width, int height, int max_width, int max_height, int *new_width, int *new_height)
{
    *new_width = max_width;
    *new_height = MulDiv(height, max_width, width);
    if (*new_height > max_height) {
        *new_height = max_height;
        *new_width = MulDiv(width, max_height, height);
    }
    *new_width = max(1, *new_width);
    *new_height = max(1, *new_height);
}

static HRESULT make_factory(IWICImagingFactory **factory)
{
    return CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                            &IID_IWICImagingFactory, (void **)factory);
}

// Writes the picture to the file, in this size.
static HRESULT write_png(IWICImagingFactory *factory, const wchar_t *path, IWICBitmapSource *source,
                         int width, int height)
{
    IWICStream *stream = NULL;
    IWICBitmapEncoder *encoder = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR; // no byte for transparency
    HRESULT result = IWICImagingFactory_CreateStream(factory, &stream);
    if (SUCCEEDED(result)) result = IWICStream_InitializeFromFilename(stream, path, GENERIC_WRITE);
    if (SUCCEEDED(result)) result = IWICImagingFactory_CreateEncoder(factory, &GUID_ContainerFormatPng, NULL, &encoder);
    if (SUCCEEDED(result)) result = IWICBitmapEncoder_Initialize(encoder, (IStream *)stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(result)) result = IWICBitmapEncoder_CreateNewFrame(encoder, &frame, NULL);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_Initialize(frame, NULL);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_SetSize(frame, width, height);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_SetPixelFormat(frame, &format);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_WriteSource(frame, source, NULL);
    if (SUCCEEDED(result)) result = IWICBitmapFrameEncode_Commit(frame);
    if (SUCCEEDED(result)) result = IWICBitmapEncoder_Commit(encoder);
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (encoder) IWICBitmapEncoder_Release(encoder);
    if (stream) IWICStream_Release(stream); // this closes the file
    return result;
}

bool picture_save(const wchar_t *path, const uint32_t *pixels, int width, int height,
                  int max_width, int max_height)
{
    if (width <= 0 || height <= 0) return false;
    HRESULT started = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); // COM, for this thread
    IWICImagingFactory *factory = NULL;
    IWICBitmap *bitmap = NULL;
    IWICBitmapScaler *scaler = NULL;
    int new_width = width, new_height = height;
    if (max_width && (width > max_width || height > max_height)) {
        picture_fit(width, height, max_width, max_height, &new_width, &new_height);
    }

    HRESULT result = make_factory(&factory);
    if (SUCCEEDED(result)) {
        result = IWICImagingFactory_CreateBitmapFromMemory(factory, width, height, &GUID_WICPixelFormat32bppBGR,
                                                           width * 4, width * height * 4, (BYTE *)pixels, &bitmap);
    }
    if (SUCCEEDED(result)) result = IWICImagingFactory_CreateBitmapScaler(factory, &scaler);
    // "Fant" mixes all the pixels that become one, so thin lines don't disappear.
    if (SUCCEEDED(result)) {
        result = IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource *)bitmap, new_width, new_height,
                                             WICBitmapInterpolationModeFant);
    }
    if (SUCCEEDED(result)) {
        bool is_same = new_width == width && new_height == height;
        result = write_png(factory, path, is_same ? (IWICBitmapSource *)bitmap : (IWICBitmapSource *)scaler,
                           new_width, new_height);
        if (FAILED(result)) DeleteFileW(path); // only half of it is there
    }
    if (scaler) IWICBitmapScaler_Release(scaler);
    if (bitmap) IWICBitmap_Release(bitmap);
    if (factory) IWICImagingFactory_Release(factory);
    if (SUCCEEDED(started)) CoUninitialize();
    return SUCCEEDED(result);
}

static HRESULT copy_pixels(IWICBitmapSource *source, Picture *picture)
{
    UINT width, height;
    HRESULT result = IWICBitmapSource_GetSize(source, &width, &height);
    if (FAILED(result)) return result;
    if (!width || !height || width > MAX_SIZE || height > MAX_SIZE) return E_FAIL;
    picture->pixels = malloc((size_t)width * height * 4);
    if (!picture->pixels) return E_OUTOFMEMORY;
    picture->width = width;
    picture->height = height;
    return IWICBitmapSource_CopyPixels(source, NULL, width * 4, width * height * 4, (BYTE *)picture->pixels);
}

bool picture_load(const wchar_t *path, Picture *picture)
{
    *picture = (Picture){0};
    HRESULT started = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IWICImagingFactory *factory = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapSource *converted = NULL;
    HRESULT result = make_factory(&factory);
    if (SUCCEEDED(result)) {
        result = IWICImagingFactory_CreateDecoderFromFilename(factory, path, NULL, GENERIC_READ,
                                                              WICDecodeMetadataCacheOnDemand, &decoder);
    }
    if (SUCCEEDED(result)) result = IWICBitmapDecoder_GetFrame(decoder, 0, &frame);
    if (SUCCEEDED(result)) {
        result = WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGR, (IWICBitmapSource *)frame, &converted);
    }
    if (SUCCEEDED(result)) result = copy_pixels(converted, picture);
    if (FAILED(result)) picture_free(picture);
    if (converted) IWICBitmapSource_Release(converted);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (factory) IWICImagingFactory_Release(factory);
    if (SUCCEEDED(started)) CoUninitialize();
    return SUCCEEDED(result);
}

void picture_free(Picture *picture)
{
    free(picture->pixels);
    *picture = (Picture){0};
}
