# loader

Part of [Natives](../README.md), the native code of CrystalGraphics.

**Finds a native library, unpacks it from the jar and loads it once.** Java only; the other modules depend on it.

```java
private static final NativeLibrary LIBRARY =
        new NativeLibrary("mylibrary", "mylibrary.native.path", MyBindings.class);

LIBRARY.ensureLoaded();   // before the first native call
```

- The jar holds it as `natives/<platform>/`, then the file name the system expects, such as `windows-x64/mylibrary.dll`.
- It's unpacked into the temp folder, one copy for each content, shared by every run.
- `ensureLoaded()` throws `UnsatisfiedLinkError`, naming every place it looked.
