#include "image_prep.h"

#include <oleauto.h>
#include <propidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

const int kImagePrepLongestSide = 2048;

namespace {

using Microsoft::WRL::ComPtr;

// What JPEG is written at, matching the Linux runner's 85.
const float kJpegQuality = 0.85f;

bool Fail(std::wstring* error, const wchar_t* what, HRESULT hr) {
  if (error != nullptr) {
    wchar_t code[16];
    swprintf_s(code, L"0x%08lX", static_cast<unsigned long>(hr));
    *error = std::wstring(what) + L" (" + code + L")";
  }
  return false;
}

// The way up, from the camera's EXIF tag: the transforms that put it right.
bool OrientationTransform(IWICBitmapFrameDecode* frame, WICBitmapTransformOptions* out) {
  *out = WICBitmapTransformRotate0;
  ComPtr<IWICMetadataQueryReader> reader;
  if (FAILED(frame->GetMetadataQueryReader(&reader))) return false;

  PROPVARIANT value;
  PropVariantInit(&value);
  HRESULT hr = reader->GetMetadataByName(L"/app1/ifd/{ushort=274}", &value);
  if (FAILED(hr)) {
    hr = reader->GetMetadataByName(L"/ifd/{ushort=274}", &value);
  }
  if (FAILED(hr)) {
    PropVariantClear(&value);
    return false;
  }

  unsigned short orientation = 1;
  if (value.vt == VT_UI2) {
    orientation = value.uiVal;
  } else if (value.vt == VT_UI4) {
    orientation = static_cast<unsigned short>(value.ulVal);
  }
  PropVariantClear(&value);

  switch (orientation) {
    case 2:
      *out = WICBitmapTransformFlipHorizontal;
      break;
    case 3:
      *out = WICBitmapTransformRotate180;
      break;
    case 4:
      *out = WICBitmapTransformFlipVertical;
      break;
    case 5:
      *out = static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate90 |
                                                    WICBitmapTransformFlipHorizontal);
      break;
    case 6:
      *out = WICBitmapTransformRotate90;
      break;
    case 7:
      *out = static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate270 |
                                                    WICBitmapTransformFlipHorizontal);
      break;
    case 8:
      *out = WICBitmapTransformRotate270;
      break;
    default:
      *out = WICBitmapTransformRotate0;
      break;
  }
  return *out != WICBitmapTransformRotate0;
}

// Writes [source] to [out] in the format named by [container], reading the bytes back out of
// memory rather than a file.
bool Encode(IWICImagingFactory* factory,
            IWICBitmapSource* source,
            REFGUID container,
            REFGUID pixel_format,
            const char* mime,
            PreparedImage* out,
            std::wstring* error) {
  ComPtr<IStream> stream;
  HRESULT hr = CreateStreamOnHGlobal(nullptr, TRUE, &stream);
  if (FAILED(hr)) return Fail(error, L"The picture could not be held in memory", hr);

  ComPtr<IWICBitmapEncoder> encoder;
  hr = factory->CreateEncoder(container, nullptr, &encoder);
  if (FAILED(hr)) return Fail(error, L"No encoder for this picture", hr);
  hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
  if (FAILED(hr)) return Fail(error, L"The picture could not be started", hr);

  ComPtr<IWICBitmapFrameEncode> frame;
  ComPtr<IPropertyBag2> options;
  hr = encoder->CreateNewFrame(&frame, &options);
  if (FAILED(hr)) return Fail(error, L"The picture's frame could not be made", hr);

  if (options != nullptr && IsEqualGUID(container, GUID_ContainerFormatJpeg)) {
    PROPBAG2 option = {};
    option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
    VARIANT quality;
    VariantInit(&quality);
    quality.vt = VT_R4;
    quality.fltVal = kJpegQuality;
    options->Write(1, &option, &quality);
  }

  hr = frame->Initialize(options.Get());
  if (FAILED(hr)) return Fail(error, L"The picture could not be started", hr);

  UINT width = 0;
  UINT height = 0;
  hr = source->GetSize(&width, &height);
  if (FAILED(hr)) return Fail(error, L"The picture has no size", hr);
  frame->SetSize(width, height);
  frame->SetResolution(96, 96);

  WICPixelFormatGUID format = pixel_format;
  hr = frame->SetPixelFormat(&format);
  if (FAILED(hr)) return Fail(error, L"The picture's format could not be kept", hr);

  hr = frame->WriteSource(source, nullptr);
  if (FAILED(hr)) return Fail(error, L"The picture could not be written", hr);
  hr = frame->Commit();
  if (FAILED(hr)) return Fail(error, L"The picture could not be finished", hr);
  hr = encoder->Commit();
  if (FAILED(hr)) return Fail(error, L"The picture could not be finished", hr);

  STATSTG stat = {};
  hr = stream->Stat(&stat, STATFLAG_NONAME);
  if (FAILED(hr)) return Fail(error, L"The picture's size could not be read", hr);
  const ULONGLONG size = stat.cbSize.QuadPart;

  HGLOBAL memory = nullptr;
  hr = GetHGlobalFromStream(stream.Get(), &memory);
  if (FAILED(hr) || memory == nullptr) {
    return Fail(error, L"The picture could not be read back", hr);
  }
  void* data = GlobalLock(memory);
  if (data == nullptr) return Fail(error, L"The picture could not be read back", E_FAIL);
  out->bytes.assign(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
  GlobalUnlock(memory);

  out->width = static_cast<int>(width);
  out->height = static_cast<int>(height);
  out->mime = mime;
  return true;
}

// Whether anything is see-through: a screenshot carries an alpha channel with nothing
// transparent in it, and is far smaller as a JPEG.
bool HasTransparency(const std::vector<uint8_t>& pixels) {
  for (size_t i = 3; i < pixels.size(); i += 4) {
    if (pixels[i] != 255) return true;
  }
  return false;
}

bool Prepare(IWICImagingFactory* factory,
             IWICBitmapSource* source,
             bool trust_alpha,
             PreparedImage* out,
             std::wstring* error) {
  UINT width = 0;
  UINT height = 0;
  HRESULT hr = source->GetSize(&width, &height);
  if (FAILED(hr) || width == 0 || height == 0) {
    return Fail(error, L"The picture has no size", FAILED(hr) ? hr : E_FAIL);
  }

  // Downscaled only; a small picture is left its own size rather than blown up.
  ComPtr<IWICBitmapSource> sized = source;
  const double scale =
      std::min(1.0, static_cast<double>(kImagePrepLongestSide) / std::max(width, height));
  ComPtr<IWICBitmapScaler> scaler;
  if (scale < 1.0) {
    hr = factory->CreateBitmapScaler(&scaler);
    if (FAILED(hr)) return Fail(error, L"The picture could not be scaled", hr);
    const UINT scaled_width =
        std::max<UINT>(1, static_cast<UINT>(std::lround(width * scale)));
    const UINT scaled_height =
        std::max<UINT>(1, static_cast<UINT>(std::lround(height * scale)));
    hr = scaler->Initialize(source, scaled_width, scaled_height, WICBitmapInterpolationModeFant);
    if (FAILED(hr)) return Fail(error, L"The picture could not be scaled", hr);
    sized = scaler;
  }

  // One tidy layout to read back: 32 bits a pixel, blue first, alpha last.
  ComPtr<IWICFormatConverter> converted;
  hr = factory->CreateFormatConverter(&converted);
  if (FAILED(hr)) return Fail(error, L"The picture could not be read", hr);
  hr = converted->Initialize(sized.Get(), GUID_WICPixelFormat32bppBGRA,
                             WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
  if (FAILED(hr)) return Fail(error, L"The picture could not be read", hr);

  UINT read_width = 0;
  UINT read_height = 0;
  hr = converted->GetSize(&read_width, &read_height);
  if (FAILED(hr)) return Fail(error, L"The picture has no size", hr);
  const UINT stride = read_width * 4;
  std::vector<uint8_t> pixels(static_cast<size_t>(stride) * read_height);
  hr = converted->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data());
  if (FAILED(hr)) return Fail(error, L"The picture could not be read", hr);

  bool transparent = !!trust_alpha && HasTransparency(pixels);
  if (transparent) {
    return Encode(factory, converted.Get(), GUID_ContainerFormatPng,
                  GUID_WICPixelFormat32bppBGRA, "image/png", out, error);
  }

  // A JPEG has no alpha, so the same picture without one.
  ComPtr<IWICFormatConverter> opaque;
  hr = factory->CreateFormatConverter(&opaque);
  if (FAILED(hr)) return Fail(error, L"The picture could not be read", hr);
  hr = opaque->Initialize(converted.Get(), GUID_WICPixelFormat24bppBGR,
                          WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
  if (FAILED(hr)) return Fail(error, L"The picture could not be read", hr);
  return Encode(factory, opaque.Get(), GUID_ContainerFormatJpeg, GUID_WICPixelFormat24bppBGR,
                "image/jpeg", out, error);
}

ComPtr<IWICImagingFactory> Factory() {
  ComPtr<IWICImagingFactory> factory;
  CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                   IID_PPV_ARGS(&factory));
  if (factory == nullptr) {
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                     IID_PPV_ARGS(&factory));
  }
  return factory;
}

// Everything after the decoder: turned the way it was taken, then made ready. Shared by
// pictures that come from a file and ones the clipboard holds as bytes.
bool PrepareFrame(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame,
                  PreparedImage* out, std::wstring* error) {
  // A camera stores which way up in EXIF; turned here, so every device shows it upright.
  ComPtr<IWICBitmapSource> upright = frame;
  WICBitmapTransformOptions transform = WICBitmapTransformRotate0;
  if (OrientationTransform(frame, &transform)) {
    ComPtr<IWICBitmapFlipRotator> rotator;
    HRESULT hr = factory->CreateBitmapFlipRotator(&rotator);
    if (SUCCEEDED(hr)) {
      hr = rotator->Initialize(frame, transform);
      if (SUCCEEDED(hr)) upright = rotator;
    }
  }

  // A picture that carries an alpha channel is allowed to use it; one that does not is not
  // tested for it, since every pixel would read as transparent.
  WICPixelFormatGUID source_format = {};
  bool trust_alpha = SUCCEEDED(upright->GetPixelFormat(&source_format));
  if (trust_alpha) {
    ComPtr<IWICFormatConverter> probe;
    if (SUCCEEDED(factory->CreateFormatConverter(&probe)) &&
        SUCCEEDED(probe->Initialize(upright.Get(), GUID_WICPixelFormat32bppBGRA,
                                    WICBitmapDitherTypeNone, nullptr, 0,
                                    WICBitmapPaletteTypeCustom))) {
      // Convertible to 32 bits: whatever alpha it came with, zero or not, is kept as it is.
    } else {
      trust_alpha = false;
    }
  }

  return Prepare(factory, upright.Get(), trust_alpha, out, error);
}

}  // namespace

bool image_prep_from_file(const std::wstring& path, PreparedImage* out, std::wstring* error) {
  ComPtr<IWICImagingFactory> factory = Factory();
  if (factory == nullptr) return Fail(error, L"The picture code could not start", E_FAIL);

  ComPtr<IWICBitmapDecoder> decoder;
  HRESULT hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &decoder);
  if (FAILED(hr)) return Fail(error, L"This file is not a picture Windows can read", hr);

  ComPtr<IWICBitmapFrameDecode> frame;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr)) return Fail(error, L"The picture has no frame", hr);

  return PrepareFrame(factory.Get(), frame.Get(), out, error);
}

bool image_prep_from_hbitmap(HBITMAP bitmap, PreparedImage* out, std::wstring* error) {
  BITMAP info = {};
  if (GetObject(bitmap, sizeof(info), &info) == 0) {
    return Fail(error, L"The copied picture could not be read", E_FAIL);
  }
  const int width = info.bmWidth;
  const int height = info.bmHeight;
  if (width <= 0 || height <= 0) {
    return Fail(error, L"The copied picture has no size", E_FAIL);
  }

  BITMAPINFOHEADER header = {};
  header.biSize = sizeof(header);
  header.biWidth = width;
  header.biHeight = -height;  // Top row first, the way an image is stored.
  header.biPlanes = 1;
  header.biBitCount = 32;
  header.biCompression = BI_RGB;

  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
  HDC screen = GetDC(nullptr);
  if (screen == nullptr) return Fail(error, L"The copied picture could not be read", E_FAIL);
  const int lines =
      GetDIBits(screen, bitmap, 0, height, pixels.data(),
                reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS);
  ReleaseDC(nullptr, screen);
  if (lines == 0) return Fail(error, L"The copied picture could not be read", E_FAIL);

  // Most copied bitmaps carry an alpha channel of zeroes, which would make the picture
  // invisible. Alpha is used only where something on the clipboard actually set it.
  bool has_alpha = false;
  for (size_t i = 3; i < pixels.size(); i += 4) {
    if (pixels[i] != 0) {
      has_alpha = true;
      break;
    }
  }
  if (!has_alpha) {
    for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
  }

  ComPtr<IWICImagingFactory> factory = Factory();
  if (factory == nullptr) return Fail(error, L"The picture code could not start", E_FAIL);

  ComPtr<IWICBitmap> source;
  HRESULT hr = factory->CreateBitmapFromMemory(
      width, height, GUID_WICPixelFormat32bppBGRA, width * 4,
      static_cast<UINT>(pixels.size()), pixels.data(), &source);
  if (FAILED(hr)) return Fail(error, L"The copied picture could not be read", hr);

  return Prepare(factory.Get(), source.Get(), true, out, error);
}

bool image_prep_from_memory(const void* data, size_t size, PreparedImage* out,
                            std::wstring* error) {
  if (data == nullptr || size == 0 || size > MAXDWORD) {
    return Fail(error, L"The copied picture could not be read", E_FAIL);
  }

  ComPtr<IWICImagingFactory> factory = Factory();
  if (factory == nullptr) return Fail(error, L"The picture code could not start", E_FAIL);

  ComPtr<IWICStream> stream;
  HRESULT hr = factory->CreateStream(&stream);
  if (FAILED(hr)) return Fail(error, L"The copied picture could not be read", hr);
  hr = stream->InitializeFromMemory(const_cast<BYTE*>(static_cast<const BYTE*>(data)),
                                    static_cast<DWORD>(size));
  if (FAILED(hr)) return Fail(error, L"The copied picture could not be read", hr);

  ComPtr<IWICBitmapDecoder> decoder;
  hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                        &decoder);
  if (FAILED(hr)) return Fail(error, L"This copied picture is not one Windows can read", hr);

  ComPtr<IWICBitmapFrameDecode> frame;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr)) return Fail(error, L"The picture has no frame", hr);

  return PrepareFrame(factory.Get(), frame.Get(), out, error);
}

bool image_prep_from_dib(const void* data, size_t size, PreparedImage* out,
                         std::wstring* error) {
  if (data == nullptr || size < sizeof(BITMAPINFOHEADER)) {
    return Fail(error, L"The copied picture could not be read", E_FAIL);
  }
  const auto* header = static_cast<const BITMAPINFOHEADER*>(data);
  if (header->biSize < sizeof(BITMAPINFOHEADER) || header->biSize > size ||
      header->biWidth <= 0 || header->biHeight == 0 || header->biPlanes != 1 ||
      header->biCompression != BI_RGB ||
      (header->biBitCount != 24 && header->biBitCount != 32)) {
    return Fail(error, L"This copied picture is in a form that cannot be read", E_FAIL);
  }

  // The pixels follow the header and, on a paletted image, its colours. Copying a picture
  // leaves neither, so the palette is normally zero entries.
  const size_t palette = static_cast<size_t>(header->biClrUsed) * sizeof(RGBQUAD);
  const size_t offset = header->biSize + palette;
  const size_t stride =
      ((static_cast<size_t>(header->biWidth) * header->biBitCount + 31) / 32) * 4;
  const size_t height = static_cast<size_t>(
      header->biHeight < 0 ? -static_cast<LONGLONG>(header->biHeight) : header->biHeight);
  if (offset > size || height > (size - offset) / stride) {
    return Fail(error, L"The copied picture is not all there", E_FAIL);
  }

  BITMAPINFO info = {};
  info.bmiHeader = *header;
  HDC screen = GetDC(nullptr);
  if (screen == nullptr) return Fail(error, L"The copied picture could not be read", E_FAIL);
  HBITMAP bitmap = CreateDIBitmap(screen, header, CBM_INIT,
                                  static_cast<const BYTE*>(data) + offset, &info,
                                  DIB_RGB_COLORS);
  ReleaseDC(nullptr, screen);
  if (bitmap == nullptr) return Fail(error, L"The copied picture could not be read", E_FAIL);

  const bool ready = image_prep_from_hbitmap(bitmap, out, error);
  DeleteObject(bitmap);
  return ready;
}

void image_prep_clear(PreparedImage* image) {
  image->bytes.clear();
  image->bytes.shrink_to_fit();
  image->width = 0;
  image->height = 0;
  image->mime.clear();
}
