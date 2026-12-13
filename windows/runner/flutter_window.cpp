#include "flutter_window.h"

#include <optional>

#include "desktop_shell.h"
#include "flutter/generated_plugin_registrant.h"
#include "images_channel.h"

FlutterWindow::FlutterWindow(const flutter::DartProject& project)
    : project_(project) {}

FlutterWindow::~FlutterWindow() {}

bool FlutterWindow::OnCreate() {
  if (!Win32Window::OnCreate()) {
    return false;
  }

  RECT frame = GetClientArea();

  // The size here must match the window dimensions to avoid unnecessary surface
  // creation / destruction in the startup path.
  flutter_controller_ = std::make_unique<flutter::FlutterViewController>(
      frame.right - frame.left, frame.bottom - frame.top, project_);
  // Ensure that basic setup of the controller was successful.
  if (!flutter_controller_->engine() || !flutter_controller_->view()) {
    return false;
  }
  RegisterPlugins(flutter_controller_->engine());
  SetChildContent(flutter_controller_->view()->GetNativeWindow());

  // Before the window is shown, so the tray is answering the close button from the first
  // click, and so the app's own window buttons and its image chooser have somewhere to go.
  desktop_shell_ = std::make_unique<DesktopShell>(GetHandle(),
                                                  flutter_controller_->engine());
  images_channel_ = std::make_unique<ImagesChannel>(GetHandle(),
                                                    flutter_controller_->engine());

  // The app draws its own title bar, so the window keeps no caption to draw beside it. The
  // frame was first worked out before the shell existed, and answered with one; it is
  // calculated again now that the shell can answer without.
  LONG_PTR style = GetWindowLongPtrW(GetHandle(), GWL_STYLE);
  SetWindowLongPtrW(GetHandle(), GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_CAPTION));
  SetWindowPos(GetHandle(), nullptr, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

  // The Flutter view covers every pixel of the client area, so Windows asks it first where
  // the pointer is. Subclassed, it hands the window's own edges back to the frame.
  view_ = flutter_controller_->view()->GetNativeWindow();
  SetWindowSubclass(view_, &FlutterWindow::ViewHitTest, 1,
                    reinterpret_cast<DWORD_PTR>(this));

  flutter_controller_->engine()->SetNextFrameCallback([&]() {
    this->Show();
  });

  // Flutter can complete the first frame before the "show window" callback is
  // registered. The following call ensures a frame is pending to ensure the
  // window is shown. It is a no-op if the first frame hasn't completed yet.
  flutter_controller_->ForceRedraw();

  return true;
}

void FlutterWindow::OnDestroy() {
  // The tray and the channels go before the engine they answer on.
  images_channel_ = nullptr;
  desktop_shell_ = nullptr;

  if (view_ != nullptr) {
    RemoveWindowSubclass(view_, &FlutterWindow::ViewHitTest, 1);
    view_ = nullptr;
  }

  if (flutter_controller_) {
    flutter_controller_ = nullptr;
  }

  Win32Window::OnDestroy();
}

LRESULT CALLBACK FlutterWindow::ViewHitTest(HWND window, UINT message,
                                            WPARAM wparam, LPARAM lparam,
                                            UINT_PTR id, DWORD_PTR ref) {
  if (message == WM_NCHITTEST) {
    auto* self = reinterpret_cast<FlutterWindow*>(ref);
    if (self->desktop_shell_ != nullptr) {
      std::optional<LRESULT> hit =
          self->desktop_shell_->HandleMessage(message, wparam, lparam);
      // Over the app's content the view keeps the pointer; on the window's own edge it steps
      // aside, and the frame beneath answers the test and resizes.
      if (hit && *hit != HTCLIENT) return HTTRANSPARENT;
    }
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

LRESULT
FlutterWindow::MessageHandler(HWND hwnd, UINT const message,
                              WPARAM const wparam,
                              LPARAM const lparam) noexcept {
  // The shell first: closing the window has to reach the tray before Flutter's own handler
  // stops it, and the frame's own edges and corners are the shell's business.
  if (desktop_shell_) {
    if (std::optional<LRESULT> result =
            desktop_shell_->HandleMessage(message, wparam, lparam)) {
      return *result;
    }
  }

  // Give Flutter, including plugins, an opportunity to handle window messages.
  if (flutter_controller_) {
    std::optional<LRESULT> result =
        flutter_controller_->HandleTopLevelWindowProc(hwnd, message, wparam,
                                                      lparam);
    if (result) {
      return *result;
    }
  }

  switch (message) {
    case WM_FONTCHANGE:
      flutter_controller_->engine()->ReloadSystemFonts();
      break;
  }

  return Win32Window::MessageHandler(hwnd, message, wparam, lparam);
}
