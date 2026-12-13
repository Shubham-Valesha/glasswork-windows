#ifndef RUNNER_DESKTOP_SHELL_H_
#define RUNNER_DESKTOP_SHELL_H_

#include <windows.h>

#include <flutter/flutter_engine.h>
#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>

#include <cstdint>
#include <memory>
#include <optional>

// The window's life outside Flutter: no title bar of its own, an icon in the notification
// area, and whether closing the window quits Glasswork or leaves it running there.
//
// This is the Windows half of the `dev.mrhyperion.glasswork/desktop` channel, the same one
// `linux/runner/desktop_shell.cc` answers, so `lib/desktop/desktop_shell.dart` and the app's
// own window buttons work on both.
class DesktopShell {
 public:
  DesktopShell(HWND window, flutter::FlutterEngine* engine);
  ~DesktopShell();

  // The window's answer, when the message was the shell's and Flutter should not see it.
  std::optional<LRESULT> HandleMessage(UINT message, WPARAM wparam, LPARAM lparam);

 private:
  void HandleMethod(const flutter::MethodCall<flutter::EncodableValue>& call,
                    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);

  void ApplyWindowShape();
  void ShowTray();
  void HideTray();
  void Present();
  void ShowMenu();
  void TellDart(const char* method, std::unique_ptr<flutter::EncodableValue> argument);

  HWND window_;
  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>> channel_;

  // While the tray icon is shown.
  bool tray_visible_ = false;

  // Whether closing the window leaves the app running in the tray.
  bool keep_in_tray_ = false;

  // Whether the window is hidden because it was closed into the tray.
  bool in_tray_ = false;

  // What Dart was last told, so a resize does not repeat it.
  bool maximized_ = false;

  UINT taskbar_created_ = 0;

  // Resize borders are in logical pixels; the pointer is not.
  UINT dpi_ = 96;
};

#endif  // RUNNER_DESKTOP_SHELL_H_
