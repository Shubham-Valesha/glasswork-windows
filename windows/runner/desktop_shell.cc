#include "desktop_shell.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <cwchar>
#include <string>

#include "resource.h"

namespace {

constexpr const char* kChannel = "dev.mrhyperion.glasswork/desktop";

// The tray icon's own id, and the message its clicks arrive on.
constexpr UINT kTrayId = 1;
constexpr UINT kTrayMessage = WM_APP + 1;

// What the tray icon's menu items are called.
enum MenuCommand {
  kMenuOpen = 1,
  kMenuNewTask = 2,
  kMenuNewNote = 3,
  kMenuQuit = 4,
};

// A window dragged by its edges should still resize, even with no frame of its own.
constexpr int kResizeBorder = 8;

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWA_COLOR_NONE
#define DWMWA_COLOR_NONE 0xFFFFFFFE
#endif

}  // namespace

DesktopShell::DesktopShell(HWND window, flutter::FlutterEngine* engine) : window_(window) {
  channel_ = std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
      engine->messenger(), kChannel, &flutter::StandardMethodCodec::GetInstance());
  channel_->SetMethodCallHandler(
      [this](const flutter::MethodCall<flutter::EncodableValue>& call,
             std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
        HandleMethod(call, std::move(result));
      });

  // Explorer restarts, for an update or after a crash, and every tray icon goes with it.
  taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");

  dpi_ = GetDpiForWindow(window_);
  if (dpi_ == 0) dpi_ = 96;

  ApplyWindowShape();
  maximized_ = IsZoomed(window_) != 0;
}

DesktopShell::~DesktopShell() {
  HideTray();
}

void DesktopShell::ApplyWindowShape() {
  // Dark, like everything the app draws.
  BOOL dark = TRUE;
  DwmSetWindowAttribute(window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

  // The app clips itself to AppRadius.xlarge, so the window's own corners are rounded to
  // match, and the desktop shows through them as it does on Linux.
  int corner = DWMWCP_ROUND;
  DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

  // Windows 11 otherwise draws a hairline of its own around the window, which doubles the
  // app's edge.
  COLORREF none = DWMWA_COLOR_NONE;
  DwmSetWindowAttribute(window_, DWMWA_BORDER_COLOR, &none, sizeof(none));
}

std::optional<LRESULT> DesktopShell::HandleMessage(UINT message,
                                                   WPARAM wparam,
                                                   LPARAM lparam) {
  if (taskbar_created_ != 0 && message == taskbar_created_) {
    if (tray_visible_) {
      tray_visible_ = false;
      ShowTray();
    }
    return std::nullopt;
  }

  switch (message) {
    case WM_CLOSE:
      // Kept running, and reachable from the tray icon.
      if (keep_in_tray_ && tray_visible_) {
        ShowWindow(window_, SW_HIDE);
        in_tray_ = true;
        return 0;
      }
      return std::nullopt;

    case kTrayMessage:
      switch (LOWORD(lparam)) {
        // Version 4 of the tray protocol sends NIN_SELECT where older versions sent a
        // left-button message; both are answered, so a click surely brings the app back.
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
          Present();
          return 0;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
          ShowMenu();
          return 0;
        default:
          return 0;
      }

    case WM_SIZE: {
      const bool maximized = wparam == SIZE_MAXIMIZED;
      if (maximized != maximized_) {
        maximized_ = maximized;
        TellDart("windowMaximized", std::make_unique<flutter::EncodableValue>(maximized));
      }
      return std::nullopt;
    }

    case WM_DPICHANGED:
      dpi_ = HIWORD(wparam);
      return std::nullopt;

    case WM_NCCALCSIZE:
      // No bar of its own: the whole window is the app's, and its buttons are drawn inside
      // it (lib/ui/widgets/window_controls.dart). The frame stays, so the window keeps its
      // shadow, its resize edges and its place in the switcher.
      if (wparam == TRUE) {
        // Maximised, Windows grows a framed window past the screen so its resize border
        // hangs off it. With no bar of our own that would put eight pixels of the app past
        // each edge, so the client is held to the work area instead.
        if (IsZoomed(window_)) {
          auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
          HMONITOR monitor = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
          MONITORINFO info = {sizeof(MONITORINFO)};
          if (GetMonitorInfoW(monitor, &info)) {
            params->rgrc[0] = info.rcWork;
          }
        }
        return 0;
      }
      // The other form of the message asks the same question about the client area; it must
      // be answered here too, or the default answer puts a caption back beside the app's.
      return 0;

    case WM_NCHITTEST: {
      const POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      RECT bounds = {};
      GetWindowRect(window_, &bounds);

      // Filling the screen, there is nothing beyond it to resize towards.
      if (IsZoomed(window_) || IsIconic(window_)) return HTCLIENT;

      const int border = MulDiv(kResizeBorder, static_cast<int>(dpi_), 96);
      const bool left = point.x >= bounds.left && point.x < bounds.left + border;
      const bool right = point.x < bounds.right && point.x >= bounds.right - border;
      const bool top = point.y >= bounds.top && point.y < bounds.top + border;
      const bool bottom = point.y < bounds.bottom && point.y >= bounds.bottom - border;

      if (top && left) return HTTOPLEFT;
      if (top && right) return HTTOPRIGHT;
      if (bottom && left) return HTBOTTOMLEFT;
      if (bottom && right) return HTBOTTOMRIGHT;
      if (left) return HTLEFT;
      if (right) return HTRIGHT;
      if (top) return HTTOP;
      if (bottom) return HTBOTTOM;

      return HTCLIENT;
    }

    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
      HMONITOR monitor = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
      MONITORINFO bounds = {sizeof(MONITORINFO)};
      if (GetMonitorInfoW(monitor, &bounds)) {
        // Maximised, the window fills the work area rather than the whole screen, so the
        // taskbar stays visible.
        info->ptMaxPosition.x = bounds.rcWork.left - bounds.rcMonitor.left;
        info->ptMaxPosition.y = bounds.rcWork.top - bounds.rcMonitor.top;
        info->ptMaxSize.x = bounds.rcWork.right - bounds.rcWork.left;
        info->ptMaxSize.y = bounds.rcWork.bottom - bounds.rcWork.top;
      }
      // Below this the app has nowhere to lay the day out.
      info->ptMinTrackSize.x = MulDiv(860, static_cast<int>(dpi_), 96);
      info->ptMinTrackSize.y = MulDiv(600, static_cast<int>(dpi_), 96);
      return 0;
    }

    default:
      return std::nullopt;
  }
}

void DesktopShell::HandleMethod(
    const flutter::MethodCall<flutter::EncodableValue>& call,
    std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
  const std::string& method = call.method_name();

  if (method == "trayAvailable") {
    result->Success(flutter::EncodableValue(true));
    return;
  }

  if (method == "setKeepInTray") {
    const auto* keep = std::get_if<bool>(call.arguments());
    keep_in_tray_ = keep != nullptr && *keep;
    if (keep_in_tray_) {
      ShowTray();
    } else {
      HideTray();
      // Closing it would now quit, so a window waiting in the tray comes back.
      if (in_tray_) Present();
    }
    result->Success(flutter::EncodableValue(tray_visible_));
    return;
  }

  if (method == "windowMinimize") {
    ShowWindow(window_, SW_MINIMIZE);
    result->Success();
    return;
  }

  if (method == "windowToggleMaximize") {
    ShowWindow(window_, IsZoomed(window_) ? SW_RESTORE : SW_MAXIMIZE);
    result->Success(flutter::EncodableValue(IsZoomed(window_) != 0));
    return;
  }

  if (method == "windowClose") {
    // Through the window's own close, so "Keep in the tray" still decides what it means.
    PostMessageW(window_, WM_CLOSE, 0, 0);
    result->Success();
    return;
  }

  if (method == "windowDrag") {
    // The header is the title bar: the pointer hands the move to the window manager.
    ReleaseCapture();
    SendMessageW(window_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    result->Success();
    return;
  }

  if (method == "windowMaximized") {
    result->Success(flutter::EncodableValue(IsZoomed(window_) != 0));
    return;
  }

  if (method == "openShellSpotlight") {
    // Glasswork Spotlight is a GNOME Shell extension; Windows asks its own search instead.
    result->Success(flutter::EncodableValue(false));
    return;
  }

  result->NotImplemented();
}

void DesktopShell::ShowTray() {
  if (tray_visible_) return;

  NOTIFYICONDATAW icon = {};
  icon.cbSize = sizeof(icon);
  icon.hWnd = window_;
  icon.uID = kTrayId;
  icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  icon.uCallbackMessage = kTrayMessage;
  icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP_ICON));
  wcscpy_s(icon.szTip, L"Glasswork");

  if (Shell_NotifyIconW(NIM_ADD, &icon)) {
    icon.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &icon);
    tray_visible_ = true;
  }
}

void DesktopShell::HideTray() {
  if (!tray_visible_) return;
  NOTIFYICONDATAW icon = {};
  icon.cbSize = sizeof(icon);
  icon.hWnd = window_;
  icon.uID = kTrayId;
  Shell_NotifyIconW(NIM_DELETE, &icon);
  tray_visible_ = false;
}

void DesktopShell::Present() {
  in_tray_ = false;
  ShowWindow(window_, IsIconic(window_) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(window_);
}

void DesktopShell::ShowMenu() {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, kMenuOpen, L"Open Glasswork");
  AppendMenuW(menu, MF_STRING, kMenuNewTask, L"New task");
  AppendMenuW(menu, MF_STRING, kMenuNewNote, L"New note");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kMenuQuit, L"Quit Glasswork");

  POINT pointer = {};
  GetCursorPos(&pointer);
  // So the menu closes when the pointer goes elsewhere, rather than hanging about.
  SetForegroundWindow(window_);
  const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                    pointer.x, pointer.y, 0, window_, nullptr);
  DestroyMenu(menu);

  switch (chosen) {
    case kMenuOpen:
      Present();
      break;
    case kMenuNewTask:
      Present();
      TellDart("newTask", std::make_unique<flutter::EncodableValue>());
      break;
    case kMenuNewNote:
      Present();
      TellDart("newNote", std::make_unique<flutter::EncodableValue>());
      break;
    case kMenuQuit:
      DestroyWindow(window_);
      break;
    default:
      break;
  }
}

void DesktopShell::TellDart(const char* method,
                            std::unique_ptr<flutter::EncodableValue> argument) {
  if (channel_ == nullptr) return;
  channel_->InvokeMethod(method, std::move(argument));
}
