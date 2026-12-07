# NanoBox (Docker)

An ultra-lightweight **6.08 KB** (`22.5 KB` disk usage) zero-libc x86_64 Linux multi-call binary on `FROM scratch` — ~50–200× smaller than BusyBox.

## Features
- **Zero-libc**: Compiled with `-nostdlib -static -ffreestanding -fno-builtin -Os -s` using direct x86_64 Linux syscalls.
- **Built-in Applets**: `sh`, `ls`, `cat`, `echo`, `pwd`, `cd`, `mkdir`, `rm`, `cp`, `grep`, `wc`, `env`, `sleep`, `true`, `false`, `help`, `exit`.

## Build & Run
```bash
docker build -t nanobox:latest .
docker run --rm -it nanobox:latest
```

Run a single command:
```bash
docker run --rm nanobox:latest echo "hello from nanobox"
```

## Branches
- `main` — Bare-metal 32-bit x86 OS (**NanoOS**, 16 KB bootable image).
- `nanobox-docker` — Zero-libc Linux container userland (**NanoBox**, 6.08 KB Docker image).
