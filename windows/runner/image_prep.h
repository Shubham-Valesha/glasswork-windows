#ifndef RUNNER_IMAGE_PREP_H_
#define RUNNER_IMAGE_PREP_H_

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

// An image made ready for a note: turned the way it was taken, no longer than
// kImagePrepLongestSide on its longest side, and encoded as JPEG, or as PNG where it has
// transparency to keep. A phone's photo is several megabytes; this is a few hundred
// kilobytes, which is what every device downloads.
struct PreparedImage {
  std::vector<uint8_t> bytes;
  int width = 0;
  int height = 0;
  std::string mime;  // "image/jpeg" or "image/png".
};

extern const int kImagePrepLongestSide;

// False, with a line in *error, when the file is not an image Windows can read.
bool image_prep_from_file(const std::wstring& path, PreparedImage* out, std::wstring* error);

// The same, from a bitmap on the clipboard. Its alpha is trusted only when some pixel
// actually uses it, since most copied bitmaps carry an alpha channel of zeroes.
bool image_prep_from_hbitmap(HBITMAP bitmap, PreparedImage* out, std::wstring* error);

// The same, from a picture the clipboard holds as encoded bytes, such as the PNG most of
// the desktop copies. Its orientation is read, as a file's is.
bool image_prep_from_memory(const void* data, size_t size, PreparedImage* out,
                            std::wstring* error);

// The same, from a packed DIB: 24 or 32 bits a pixel, uncompressed, which is what a paint
// program leaves when its picture is copied.
bool image_prep_from_dib(const void* data, size_t size, PreparedImage* out,
                         std::wstring* error);

void image_prep_clear(PreparedImage* image);

#endif  // RUNNER_IMAGE_PREP_H_
