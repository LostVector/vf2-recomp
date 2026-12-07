# VF2 USB release handoff

Updated December 6, 2026. Resume from the local `usb-release` worktree. It starts at `31451ab3` on `LostVector/vf2-recomp`, with the MSAA, audio, atlas guidance, and button mapping merged. The performance investigation is paused. Standalone USB boot for our build is still unverified.

## Goal

An owner sets up the original Astro City Mini and a USB stick once, supplies their VF2 Version 2.1 `vf2.zip`, and plays using the built-in screen, controls, and speaker with the PC disconnected. Powering on without the stick opens the factory menu. Game updates replace files on the stick. Stock-menu and save-state integration are follow-ups.

## First experiment

1. Read [the performance handoff](HANDOFF.md) for the existing dev setup and [the RAM development session](README.md#ram-development-session) for the current launch path. Verify the Mini's live boot state and the local recovery backup. The last confirmed run used the PC-driven RAM environment.
2. Inspect the [ACM-CFW installation guide](https://acm-cfw.github.io/01_getting_started/1_Installation/) and local package for the original Mini. ACM-CFW documents USB boot with a one-time firmware install and factory boot with the stick absent. Verify the boot layout and compatibility with the stock Mali and ALSA libraries. Coordinate before writing persistent firmware or formatting a drive containing user data.
3. Prove a lightweight USB launch into the existing ARM frontend. With the PC disconnected, reach character select, finish a match, and confirm screen orientation, both button rows, audio, and volume controls. Power off, remove the stick, and confirm factory boot. Record the exact boot image, runtime, launch flags, results, and recovery procedure in this worktree before building the Windows setup utility.

## Progress

The offline payload, its verification record, and the remaining hardware gate
are in [USB-BOOT.md](USB-BOOT.md). The hardware run is pending.

## Known-good interactive reference

- The last verified interactive binary was `vf2-acm-interactive-gpk`, CRC32 `d40f78b7` on November 27. It used a trained ARM build, 270° LCD rotation, actual 4× MSAA, 44.1 kHz detached speaker audio, and the local 1.344 GHz CPU cap. Use the archived run record for the exact flags. Qualify stock clocks separately.
- Both physical action rows are Guard, Punch, Kick from left to right. The merged source contains the mapping. The volume chord was tested in an ARM input fixture using a local frontend overlay. Carry the chord into a reproducible build and test it on the cabinet.
- Use `VF2_ATLAS_LIMIT_MB=16`. Sustained interactive runs at 32 MiB ran out of memory. Open the user's ROM directly from USB. The archived RAM launch uses `--release-rom`, which removes its input ZIP. Omit that flag for the persistent USB ROM. Keep checkpoints and benchmark artifacts off the Mini's RAM filesystem.
- Sustained Shun combat still misses the 17.384 ms arcade frame-time target. Qualify the exact preview package through cold boots, a full attract loop, and sustained fights including Shun. Record audio underruns, frame times, and ordinary free RAM alongside Mali allocations.

## Local references

These paths are relative to the Windows user's home directory on the setup PC.

| Reference | Path |
| --- | --- |
| Development harness and test ROM | `Downloads/astro-city-mini-tools/vf2-recomp`, with `roms/vf2.zip` under it |
| Firmware backup | `Downloads/astro-city-mini-tools/backups/20261116-164406`, with `SHA256SUMS.txt` and `INSPECTION.txt` |
| ACM-CFW tools | `Downloads/astro-city-mini-tools/package/acm-install_20221203` |
| Interactive build, launch, and soak archive | `orca/archives/vf2-recomp/acm-detached-sound2-20261126` |

In the archive, start with `vf2-interactive-gpk-update.json` for exact launch flags, `build-interactive-gpk.sh` for the build, `acm_main-interactive-gpk.cpp` and `acm_volume_chord.h` for the overlay, and `vf2-live-atlas16-validation-20261127.json` for the soak.

## Package after the boot proof

Reproduce the trained build and tested launch preset. Build a guided Windows setup flow that validates the user's ROM by contents, confirms the target drive, backs up the Mini, and stages files on USB. Package a versioned release, checksum, quick-start, and tested recovery steps. Review runtime redistribution and notices. Keep game data, ROM-derived build inputs, and firmware backups local. Direct any future PR to `LostVector/vf2-recomp`.
