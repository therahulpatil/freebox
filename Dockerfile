# Stage 1: Build static zero-libc x86_64 binary
FROM gcc:13-bookworm AS builder
WORKDIR /src
COPY nanobox.c .
RUN gcc -nostdlib -static -ffreestanding -fno-builtin -Os -s -fno-stack-protector -o nanobox nanobox.c

# Stage 2: Ultra-lightweight runtime image (~20 KB)
FROM scratch
COPY --from=builder /src/nanobox /nanobox
ENTRYPOINT ["/nanobox"]
CMD ["sh"]
