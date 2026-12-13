#include "images_channel.h"

#include <objbase.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <string>
#include <vector>

#include "image_prep.h"

namespace {

using Microsoft::WRL::ComPtr;

constexpr const char* kChannel = "dev.mrhyperion.glasswork/images";

// At most this many images from one choice, so a stray select-all cannot freeze the app.
constexpr DWORD kMostAtOnce = 20;

// An image as Dart reads it: its bytes, size and type.
flutter::EncodableValue ImageValue(const PreparedImage& image) {
  flutter::EncodableMap value;
  value[flutter::EncodableValue("bytes")] = flutter::EncodableValue(image.bytes);
  value[flutter::EncodableValue("width")] = flutter::EncodableValue(image.width);
  value[flutter::EncodableValue("height")] = flutter::EncodableValue(image.height);
  value[flutter::EncodableValue("mime")] = flutter::EncodableValue(image.mime);
  return flutter::EncodableValue(value);
}

const COMDLG_FILTERSPEC kImageTypes[] = {
    {L"Images", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico;*.heic"},
};

}  // namespace

ImagesChannel::ImagesChannel(HWND window, flutter::FlutterEngine* engine) : window_(window) {
  channel_ = std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
      engine->messenger(), kChannel, &flutter::StandardMethodCodec::GetInstance());
  channel_->SetMethodCallHandler(
      [this](const flutter::MethodCall<flutter::EncodableValue>& call,
             std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
        HandleMethod(call, std::move(result));
      });
}

ImagesChannel::~ImagesChannel() = default;

void ImagesChannel::HandleMethod(
    const flutter::MethodCall<flutter::EncodableValue>& call,
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
  if (call.method_name() == "pickImages") {
    PickImages(std::move(result));
    return;
  }
  if (call.method_name() == "pasteImage") {
    PasteImage(std::move(result));
    return;
  }
  result->NotImplemented();
}

void ImagesChannel::PickImages(
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
  ComPtr<IFileOpenDialog> dialog;
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog));
  if (FAILED(hr)) {
    result->Success(flutter::EncodableValue(flutter::EncodableList()));
    return;
  }

  DWORD options = 0;
  dialog->GetOptions(&options);
  dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
  dialog->SetTitle(L"Add images");
  dialog->SetFileTypes(1, kImageTypes);

  // The desktop's own chooser, where the person last was.
  if (FAILED(dialog->Show(window_))) {
    result->Success(flutter::EncodableValue(flutter::EncodableList()));
    return;
  }

  ComPtr<IShellItemArray> chosen;
  if (FAILED(dialog->GetResults(&chosen))) {
    result->Success(flutter::EncodableValue(flutter::EncodableList()));
    return;
  }

  DWORD count = 0;
  chosen->GetCount(&count);

  // The files chosen, each made ready; any that cannot be read are left out.
  flutter::EncodableList images;
  for (DWORD index = 0; index < count && images.size() < kMostAtOnce; index++) {
    ComPtr<IShellItem> item;
    if (FAILED(chosen->GetItemAt(index, &item))) continue;

    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || path == nullptr) continue;

    PreparedImage prepared;
    std::wstring error;
    if (image_prep_from_file(path, &prepared, &error)) {
      images.push_back(ImageValue(prepared));
      image_prep_clear(&prepared);
    }
    CoTaskMemFree(path);
  }

  result->Success(flutter::EncodableValue(images));
}

void ImagesChannel::PasteImage(
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
  if (!OpenClipboard(window_)) {
    result->Success();
    return;
  }

  PreparedImage prepared;
  std::wstring error;
  bool ready = false;

  if (HANDLE bitmap = GetClipboardData(CF_BITMAP)) {
    ready = image_prep_from_hbitmap(static_cast<HBITMAP>(bitmap), &prepared, &error);
  }

  // Copying a picture, from a browser or a screenshot, usually leaves a PNG rather than a
  // bitmap; this is the format that carries its transparency exactly.
  if (!ready) {
    for (const wchar_t* name : {L"PNG", L"image/png"}) {
      const UINT format = RegisterClipboardFormatW(name);
      if (format == 0 || !IsClipboardFormatAvailable(format)) continue;
      HANDLE handle = GetClipboardData(format);
      if (handle == nullptr) continue;
      const void* bytes = GlobalLock(handle);
      if (bytes == nullptr) continue;
      ready = image_prep_from_memory(bytes, GlobalSize(handle), &prepared, &error);
      GlobalUnlock(handle);
      if (ready) break;
    }
  }

  // And failing both, a DIB: a paint program's picture, or one copied as a bitmap.
  if (!ready) {
    const UINT format = IsClipboardFormatAvailable(CF_DIBV5) ? CF_DIBV5 : CF_DIB;
    if (HANDLE handle = GetClipboardData(format)) {
      const void* bytes = GlobalLock(handle);
      if (bytes != nullptr) {
        ready = image_prep_from_dib(bytes, GlobalSize(handle), &prepared, &error);
        GlobalUnlock(handle);
      }
    }
  }

  CloseClipboard();

  if (!ready) {
    result->Success();
    return;
  }

  result->Success(ImageValue(prepared));
  image_prep_clear(&prepared);
}
