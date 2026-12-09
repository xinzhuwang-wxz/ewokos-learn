# virtio-snd S24_3/XRUN reference model

This is a reviewable modification of QEMU, not unmodified QEMU, a physical sound
card, or a performance result. The upstream source license is preserved in the
QEMU source tree (`COPYING`); the modified files retain their GPL-2.0-or-later
notice.

## Pinned inputs

- QEMU version: `10.1.0`
- Upstream commit: `f8b2f64e2336a28bf0d50b6ef8a7d8c013e9bcf3`
- Tag object: `605b2e9ef7cb569b24c8b03d898f445012d2faea`
- Tarball: `https://download.qemu.org/qemu-10.1.0.tar.xz`
- Tarball SHA-256: `e0517349b50ca73ebec2fa85b06050d5c463ca65c738833bd8fc1f15f180be51`
- Patch: `qemu-v10.1.0-s24_3-xrun.patch`

The patch adds packed little-endian S24_3 conversion at the virtio/audio
boundary. Each signed 24-bit sample is normalized to F32 with the exact
`8388607.5f` divisor, preserving the 24-bit full-scale and clipping contract
through QEMU's existing mixer. Available byte counts are rounded down to whole
interleaved frames before conversion. The RX path performs the inverse
conversion; RX has not been exercised by the WAV backend.

PCM XRUN support follows VIRTIO 1.3 CSD01 sections 5.14.5, 5.14.6.6.2,
5.14.6.6.3 and 5.14.6.7:
https://docs.oasis-open.org/virtio/virtio/v1.3/csd01/virtio-v1.3-csd01.html#x1-38500014
The model advertises `VIRTIO_SND_PCM_F_EVT_XRUNS`, emits only after negotiation,
and reports an output underrun/input overrun only when the corresponding audio
callback has data demand but no queued I/O buffer. It returns an eight-byte
`virtio_snd_event` with code `VIRTIO_SND_EVT_PCM_XRUN` and the actual stream ID
through a held eventq element. XRUN detection is armed only after at least one
I/O buffer has arrived since PREPARE, so the driver's START-before-first-TX
window is not an underrun. One starvation episode produces at most one
notification; new I/O or PREPARE rearms it. Event elements are returned exactly
once, including zero-length completion for malformed elements, and are freed on
reset/unrealize. No timer, sleep, host counter injection, or log-only path is
used.

## Free build dependencies and cost

Ubuntu 22.04 packages used on the reference x86_64 builder:

```sh
apt-get install -y --no-install-recommends \
  build-essential pkg-config zlib1g-dev curl git ca-certificates \
  ninja-build flex bison libglib2.0-dev libpixman-1-dev libslirp-dev \
  python3-venv python3-tomli
```

The additional packages requested for this ticket occupied about 32.3 MiB plus
57 KiB; five existing GLib-related runtime packages were also upgraded by apt.
QEMU's fixed `mkvenv` configuration installed Meson 1.8.1 and pycotap 1.3.1 in
the build directory. The tarball is about 135 MiB, the extracted source about
1.1 GiB, and the resulting minimal build tree about 179 MiB. The reference
`-j4` build took about 126 seconds. No paid service or system QEMU replacement
is part of the build.

## Replay

Choose a new or empty directory. The script refuses to overwrite an existing
source or build directory, verifies the tarball hash, applies the patch, and
builds only `aarch64-softmmu` with TCG, slirp, and the generic WAV backend.
`FLOAT_MIXENG` is explicit so the Linux build uses the same floating-point
conversion contract as the original CoreAudio reference instead of silently
changing PCM rounding and clipping to the non-CoreAudio int64 mixer.

```sh
bash porting.qemu/system/drivers/snd/model/build_qemu.sh \
  /root/autodl-tmp/ewokos-edge-79-sound-model/replay 4
```

The resulting binary is `replay/qemu-build/qemu-system-aarch64`. Logs, version,
and hashes are written beside it. `--audio-drv-list=wav` is intentionally not
used: in QEMU 10.1 `wav` is generic audio support, not an allowed
`audio_drv_list` choice. Runtime verification must explicitly use
`-audiodev wav,...` and this modified binary.
