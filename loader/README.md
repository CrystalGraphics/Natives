# Loader: get a native library into the JVM

Part of [Natives](../README.md), the native code of CrystalGraphics. Written and maintained by the CG team.

A Java binding can't call a native library until the JVM has loaded it, and the JVM can't load one from inside a jar.
This module does that step: it finds the library for this system, unpacks it from the jar and loads it, once. The
[fonts](../fonts/README.md) and [desktop](../desktop/README.md) modules both load through it, and a binding of your own
can too. It's plain Java 8 with no dependencies.

## Quick start

Say your library is `mylibrary`. Put each build of it in your jar:

```
natives/windows-x64/mylibrary.dll
natives/linux-x64/libmylibrary.so
natives/linux-aarch64/libmylibrary.so
natives/macos-x64/libmylibrary.dylib
natives/macos-aarch64/libmylibrary.dylib
```

Then load it before the first `native` call:

```java
import com.crystalgraphics.natives.NativeLibrary;

public final class MyBindings {
    private static final NativeLibrary LIBRARY =
            new NativeLibrary("mylibrary", MyBindings.class);   // the class whose jar holds it

    public static int add(int a, int b) {
        LIBRARY.ensureLoaded();
        return nAdd(a, b);
    }

    private static native int nAdd(int a, int b);
}
```

Give the name without `lib` or an extension: the loader adds what the system expects.

## A library your jar doesn't carry

To keep a jar small, download the library and hand the file over before anything loads it:

```java
LIBRARY.useFile(downloaded);
LIBRARY.ensureLoaded();
```

**Check a download yourself first**, against a digest you ship. The loader runs whatever file it's given.

## Where it looks

In this order, stopping at the first that loads:

1. the file from `useFile`, if it exists,
2. the jar, at `natives/<platform>/`,
3. `java.library.path`, for a library installed or built by hand.

From a jar, the library is unpacked to `<temp>/<name>/<digest of its contents>/`. Every run of the same build shares
that copy, so copies don't pile up (Windows can't delete a library while it's loaded), and a new build gets a new one.

## What you can ask it

| Call | Answers |
|---|---|
| `ensureLoaded()` | loads it, if it isn't loaded already |
| `isLoaded()` | whether it is |
| `resource()` | where the jar should hold it, such as `/natives/linux-x64/libmylibrary.so` |
| `fileName()` | its file name on this system |
| `NativeLibrary.os()` | `windows`, `linux` or `macos` |
| `NativeLibrary.arch()` | `x64` or `aarch64` |
| `NativeLibrary.platform()` | the two together, such as `macos-aarch64` |

## When it fails

- `ensureLoaded()` throws `UnsatisfiedLinkError`, naming every place it looked and why the load failed. A later call
  tries again, so you can hand it a file after a failure.
- On another system or processor, it throws `UnsupportedOperationException`.
- `useFile` does nothing once the library is loaded: the JVM can't swap a loaded one.
- Each successful load prints one line to standard error, starting `[CrystalGraphics Natives]`, with the file loaded.

## Licence

MIT.
