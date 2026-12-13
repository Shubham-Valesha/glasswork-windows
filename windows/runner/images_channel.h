#ifndef RUNNER_IMAGES_CHANNEL_H_
#define RUNNER_IMAGES_CHANNEL_H_

#include <windows.h>

#include <flutter/flutter_engine.h>
#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>

#include <memory>

// Where images for notes come from on Windows: the file chooser and the clipboard, each made
// upright, scaled and encoded before Dart sees a byte of it.
//
// The Windows half of the `dev.mrhyperion.glasswork/images` channel, beside
// `MainActivity.kt` on Android and `linux/runner/images_channel.cc` on Linux.
class ImagesChannel {
 public:
  ImagesChannel(HWND window, flutter::FlutterEngine* engine);
  ~ImagesChannel();

 private:
  void HandleMethod(const flutter::MethodCall<flutter::EncodableValue>& call,
                    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

  void PickImages(std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  void PasteImage(std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

  HWND window_;
  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>> channel_;
};

#endif  // RUNNER_IMAGES_CHANNEL_H_
