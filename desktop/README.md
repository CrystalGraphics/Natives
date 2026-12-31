# desktop

Part of [Natives](../README.md), the native code of CrystalGraphics.

**The operating system's clipboard, drag-and-drop, open dialog, file icons and media controls, for a Java program that already has a
window.** A small C++ library behind JNI (`crystal_desktop`) and its Java bindings (`com.crystalgraphics.desktop`).

Window toolkits give Java very little here: GLFW copies plain text only and takes dropped files, LWJGL 2 takes
nothing, and none of them can start a drag. This library attaches to the window whichever toolkit made it, so LWJGL 2,
GLFW and SDL hosts all get the same clipboard: text, HTML, pictures, SVG, files and a program's own formats, each named
by its MIME type.

## Who made it

Written and maintained by the CG team.

Which formats it offers on each system, and how a drag behaves, follow **Chromium** (BSD-3-Clause):
`ui/base/clipboard/clipboard_win.cc`, `clipboard_util_win.cc`, `clipboard_mac.mm` and
`ui/base/dragdrop/os_exchange_data_provider_win.cc`; the open dialog follows
`ui/shell_dialogs/select_file_dialog_linux_portal.cc` and `select_file_dialog_bridge.mm`. Linux's icons follow
freedesktop.org's shared-mime-info and Icon Theme specifications. Each source file names what it follows.

## What works where

| | Windows x64 | macOS x64, aarch64 | Linux x64, aarch64 (X11) |
|---|---|---|---|
| Text, HTML, PNG, SVG, your own MIME types | ✅ | ✅ | ✅ |
| Files and folders (`text/uri-list`) | ✅ | ✅ | ✅ |
| "These files were cut" | ✅ | no | ✅ |
| A picture's raw pixels, for programs that take no PNG | ✅ | no (PNG only) | ✅ |
| Drops from other programs | ✅ | no | ✅ |
| Dragging out to other programs | ✅ | no | ✅ |
| File type icons | ✅ | ✅ | ✅ from the desktop's icon theme |
| A file's own icon, as a program or shortcut has | ✅ | ✅ | no |
| Media keys and the media card | ✅ | no | no |
| The system's alert sound | ✅ | ✅ | ✅ the X11 bell, which a desktop may mute |
| Open dialog, for files or a folder | ✅ | ✅ opens and closes | through the XDG portal |

- **✅ means its tests pass there**, on CI's machines. No test picks a file in the macOS dialog, and CI's Linux has no
  portal, so the Linux dialog's tests are skipped there.
- A Wayland session is reached through XWayland, and a drag can't cross to or from a program that runs natively on
  Wayland.
- On X11 a program's copy is handed to the session's clipboard manager as it exits. The manager chooses what it keeps:
  GNOME keeps text and drops a program's own formats.

## Using it

```java
if (DesktopClipboard.isAvailable() && DesktopClipboard.formats().contains(DesktopClipboard.PNG)) {
    byte[] png = DesktopClipboard.read(DesktopClipboard.PNG);
}

// Every form at once; each program takes the one it understands
Map<String, byte[]> forms = new LinkedHashMap<>();
forms.put(DesktopClipboard.HTML, "<b>Five</b> fangs".getBytes(StandardCharsets.UTF_8));
forms.put(DesktopClipboard.TEXT, "Five fangs".getBytes(StandardCharsets.UTF_8));
DesktopClipboard.write(forms);
```

Drops and drags are `DesktopDrag`, with the window's native handle (`HWND` on Windows, the X11 `Window` on Linux):

```java
DesktopDrag.watch(window, display, target);        // display: the toolkit's Display* on X11, else 0

glfwPollEvents();
DesktopDrag.pump();                                // once a frame: X11 delivers drags here
```

- Call it on the thread that pumps the window's events.
- `-Dcrystal.desktop=false` turns it off; `isAvailable()` is then `false`.

A CrystalGraphics or CrystalGUI program never calls this: `runtime/lwjgl/desktop-host` puts it behind `CgClipboard`
and `CgDragDrop`, which a UI reaches through `UiClipboard` and drag events.

The alert is the sound a blocked dialog makes, at the system's own volume and choice of sound:

```java
DesktopAlert.play();                               // does nothing where the library doesn't load
```

The open dialog holds its thread until it is answered, so give it one of its own:

```java
DesktopFileDialog dialog = new DesktopFileDialog("Open File", folder, false, true, "Pictures", "*.png;*.jpg");
new Thread(() -> {
    List<String> paths = dialog.show(window);      // empty when cancelled
}).start();
```

It picks files or folders, never both. macOS offers every filter's files at once.

A file's icon is the one the system's file manager shows, by extension or, for a program or shortcut, by path. On
Windows it is read from the icon's own file at the size asked for, so art drawn by hand for 20 or 24 pixels is used;
a Store app's icon and a shortcut's come at 16, 32, 48 or 256. It can take milliseconds, so ask off the frame thread:

```java
DesktopIcons.Picture psd = DesktopIcons.forExtension("psd", 32);              // null where the system has none
DesktopIcons.Picture game = DesktopIcons.forFile("C:\\Games\\game.exe", 32);
```

A `Picture` holds `rgba`, or `svg` from a Linux theme that draws in SVG. Linux needs no native library for icons.

The media controls are the keyboard's play key and the card by the volume slider:

```java
DesktopMediaControls.show(hwnd, "Intro.mp4", "", true, 12.5, 90);   // on change, not every frame
DesktopMediaControls.Press press = DesktopMediaControls.poll();     // once a frame; null when nothing was pressed
DesktopMediaControls.clear();                                       // when nothing is left to control
```

## Building

```bash
./gradlew :desktop:test            # on this system; its clipboard tests use a clipboard of their own, not yours
xvfb-run -a ./gradlew :desktop:test   # Linux: a private display, where the drag tests may move the pointer
./gradlew :desktop:buildNatives    # all five binaries, cross-compiled with Zig from one machine
```

Sources are in `native/src/cpp`, per system; the macOS and X11 files load their system libraries when they run, so
no SDK or headers are needed to compile them. The binaries are committed under `src/main/resources/natives`.

## Licence

MIT, as [the rest of this repository](../README.md#licence).
