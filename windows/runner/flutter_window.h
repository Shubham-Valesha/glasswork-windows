#ifndef RUNNER_FLUTTER_WINDOW_H_
#define RUNNER_FLUTTER_WINDOW_H_

#include <flutter/dart_project.h>
#include <flutter/flutter_view_controller.h>
#include <commctrl.h>

#include <memory>

#include "win32_window.h"

class DesktopShell;
class ImagesChannel;

// A window that does nothing but host a Flutter view.
class FlutterWindow : public Win32Window {
 public:
  // Creates a new FlutterWindow hosting a Flutter view running |project|.
  explicit FlutterWindow(const flutter::DartProject& project);
  virtual ~FlutterWindow();

 protected:
  // Win32Window:
  bool OnCreate() override;
  void OnDestroy() override;
  LRESULT MessageHandler(HWND window, UINT const message, WPARAM const wparam,
                         LPARAM const lparam) noexcept override;

 private:
  // The Flutter view covers the whole client area, so its own hit test is the one Windows
  // asks first. At the window's edge it steps aside, and the frame beneath resizes.
  static LRESULT CALLBACK ViewHitTest(HWND window, UINT message, WPARAM wparam,
                                      LPARAM lparam, UINT_PTR id, DWORD_PTR ref);

  // The project to run.
  flutter::DartProject project_;

  // The Flutter instance hosted by this window.
  std::unique_ptr<flutter::FlutterViewController> flutter_controller_;

  // The engine's own child window, subclassed for the edge above.
  HWND view_ = nullptr;

  // The window's life outside Flutter, and where note images come from.
  std::unique_ptr<DesktopShell> desktop_shell_;
  std::unique_ptr<ImagesChannel> images_channel_;
};

#endif  // RUNNER_FLUTTER_WINDOW_H_
