# desktop

**The operating system's clipboard and drag-and-drop, for a Java program that already has a window.** A small C++
library behind JNI (`crystal_desktop`) and its Java bindings (`com.crystalgraphics.desktop`).

Window toolkits give Java very little here: GLFW copies plain text only and takes dropped files, LWJGL 2 takes
nothing, and none of them can start a drag. This library attaches to the window whichever toolkit made it, so LWJGL 2,
GLFW and SDL hosts all get the same clipboard: text, HTML, pictures, SVG, files and a program's own formats, each named
by its MIME type.

## Who made it

Written by [bigguy345](https://github.com/bigguy345) for **CrystalGraphics**, the rendering engine under CrystalGUI,
and used by both inside Minecraft and in ordinary applications.

Which formats it offers on each system, and how a drag behaves, follow **Chromium** (BSD-3-Clause):
`ui/base/clipboard/clipboard_win.cc`, `clipboard_util_win.cc`, `clipboard_mac.mm` and
`ui/base/dragdrop/os_exchange_data_provider_win.cc`. Each source file names what it follows.

## What works where

| | Windows x64 | macOS x64, aarch64 | Linux x64, aarch64 (X11) |
|---|---|---|---|
| Text, HTML, PNG, SVG, your own MIME types | ✅ | built, never run | built, never run |
| Files and folders (`text/uri-list`) | ✅ | built, never run | built, never run |
| "These files were cut" | ✅ | no | built, never run |
| A picture's raw pixels, for programs that take no PNG | ✅ | no (PNG only) | no (PNG only) |
| Drops from other programs | ✅ | no | no |
| Dragging out to other programs | ✅ | no | no |

- **✅ means its tests pass there.** *Built, never run* means the binary compiles and ships, and nobody has run it on
  that system.
- A Wayland session is reached through XWayland.
- On X11, what a program copied is gone once it exits, unless a clipboard manager kept it.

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

Drops and drags are `DesktopDrag`, with the window's native handle (`HWND` on Windows); its javadoc has both.

- Call it on the thread that pumps the window's events.
- `-Dcrystal.desktop=false` turns it off; `isAvailable()` is then `false`.
- `-Dcrystal.desktop.native.path=<folder>` loads a binary you built from there.

A CrystalGraphics or CrystalGUI program never calls this: `runtime/lwjgl/desktop-host` puts it behind `CgClipboard`
and `CgDragDrop`, which a UI reaches through `UiClipboard` and drag events.

## Building

```bash
./gradlew :desktop:test            # on this system; its clipboard tests use a window station of their own, not yours
./gradlew :desktop:buildNatives    # all five binaries, cross-compiled with Zig from one machine
```

Sources are in `native/src/cpp`, one per system; the macOS and X11 files load their system libraries when they run, so
no SDK or headers are needed to compile them. The binaries are committed under `src/main/resources/natives`.

## Licence

MIT, as the rest of this repository.
