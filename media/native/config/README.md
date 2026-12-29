# dav1d's configuration

What `meson` writes for each platform, checked in so a build needs neither it nor `ninja`. **Regenerate all of it
when the `dav1d` version in `media/gradle.properties` changes**, and update the file lists there to match.

For each platform, with a cross file naming Zig as the compiler (and `nasm`, on x64):

```bash
meson setup build dav1d --cross-file cross.txt --buildtype release -Denable_tools=false -Denable_tests=false
```

```ini
# cross.txt, here for linux-x64; system is windows, linux or darwin, cpu_family x86_64 or aarch64
[binaries]
c = ['zig', 'cc', '-target', 'x86_64-linux-gnu.2.17']
ar = ['zig', 'ar']
nasm = 'nasm'
[host_machine]
system = 'linux'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
```

| From the build folder | To |
|---|---|
| `config.h`, `config.asm` (x64) | `dav1d/<platform>/` |
| `include/vcs_version.h` | `dav1d/` |

The sources `build/compile_commands.json` lists, and the `.asm` files in `build/build.ninja`, are the file lists.
