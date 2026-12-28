# Natives

The native libraries CrystalGraphics loads, built from one place for Windows x64, Linux x64 and aarch64, and macOS x64
and aarch64.

| Module | Library |
|---|---|
| `loader/` | Java only: finds a library, unpacks it and loads it once (`NativeLibrary`) |
| `freetype-msdfgen-harfbuzz/` | FreeType, MSDFgen, HarfBuzz and the OpenType sanitiser, for text |
| `desktop/` | The system clipboard by format (`DesktopClipboard`: Windows, macOS, X11), and drags in and out (`DesktopDrag`: Windows) |

```bash
./gradlew build                                                      # every module's tests, on this system
./gradlew :freetype-msdfgen-harfbuzz-bindings:buildNatives           # that library, for all five platforms
./gradlew :freetype-msdfgen-harfbuzz-bindings:buildNatives -PnativeBuild.targets=x86_64-windows
```

`native-build.gradle.kts` compiles with Zig, which it downloads into `build/zig`. A module lists its sources in its own
`gradle.properties`.

Each module is its own library file with its own release, tagged `<module>-v<version>`. `v1.0.0` is the text library's,
from before there were modules.
