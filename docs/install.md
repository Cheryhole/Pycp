# Installation

Pycp installs a complete SDK: the `pycp` executable, runtime libraries, native
stdlib modules, headers, and the CMake package.

## Build and install

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
make -C build install
```

The cross-platform equivalent is:

```sh
cmake --build build --target install
```

Installed binaries use relative rpath so they work under any prefix: macOS uses
`@loader_path` and Linux uses `$ORIGIN` (e.g. `<prefix>/bin/pycp` resolves
`<prefix>/lib/libPycpRuntime.dylib`, and `<prefix>/bin/stdlib/*.so` resolves
`<prefix>/lib` as well). Windows resolves the runtime DLL next to `pycp.exe`.

## Install prefix

Default prefixes:

- macOS / Linux: `/usr/local`
- Windows: `Program Files\Pycp`

Override with `CMAKE_INSTALL_PREFIX`:

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build -j8
cmake --build build --target install
```

`cmake --install build --prefix <dir>` also overrides the prefix for a single
install operation.

## PATH setup

By default, installation updates the **user** environment only:

- macOS / Linux: appends `PYCP_HOME` and `<prefix>/bin` to the selected shell
  profile (`~/.zshrc`, `~/.bashrc`, or `~/.profile`);
- Windows: appends `<prefix>\bin` to the user `Path` in `HKCU\Environment`.

No system-level PATH or global profile is modified. Reopen the terminal (or
log out and back in on Windows) before using `pycp`.

To skip PATH modification:

```sh
cmake -S . -B build -DPYCP_INSTALL_ENV=OFF
```

`DESTDIR` staged installs also skip PATH modification.

## Installed layout

```text
<prefix>/
  bin/pycp
  bin/stdlib/
  lib/libPycpRuntime.*
  include/<component>/
  lib/cmake/Pycp/PycpConfig.cmake
```

After installation, a C++ project can use:

```cmake
find_package(Pycp CONFIG REQUIRED)
target_link_libraries(app PRIVATE Pycp::Runtime)
```

## Uninstall

CMake does not generate an uninstall target. To uninstall:

1. delete the install prefix, or the Pycp subdirectory used as the prefix;
2. remove the Pycp `PATH` line from the shell profile, or remove
   `<prefix>\bin` from the Windows user `Path`.
