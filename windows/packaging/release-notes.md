The Windows build of Glasswork.

Glasswork is [Souvik Bagchi](https://github.com/MrHyperIon101)'s task app, built for Linux and
Android — the original is [MrHyperIon101/glasswork](https://github.com/MrHyperIon101/glasswork),
and the app is his work. This is the Windows port of it: the same app, with a native Windows
window, an icon in the notification area, and reminders as system toasts.

## Install

Download the `Glasswork-Setup-<version>-x64.exe` below and open it. It installs for you alone
rather than for everyone on the machine, so it asks for no administrator, and it carries the
Visual C++ runtime the app links against, so there is nothing to install first.

Windows will say the publisher is unknown, because the build is not signed. Choose **More
info**, then **Run anyway**.

Uninstalling leaves your tasks where they are, and a later version installs over the top of an
earlier one.

## What the Windows build does

- A window with no title bar of its own: the app draws its own minimise, maximise and close
  buttons, and the window still resizes from every edge.
- Closing the window keeps Glasswork in the notification area, if you turn that on in Settings.
  The icon's menu opens it, starts a task or a note, or quits.
- Reminders arrive as Windows toasts, with **Mark done** and **Snooze** on them, whether or not
  the window is open.
- Note images can be pasted from the clipboard as well as picked from a file.

## Not built here

Linux and Android are not built in this repository, and this release has nothing for them:
take those from the [original repository](https://github.com/MrHyperIon101/glasswork).

Glasswork Spotlight, the GNOME Shell extension behind Super+Space, stays Linux-only. On Windows
the app leaves searching to the system.

MIT licensed, as the original is.
