# Astro City Mini stick and NANDC provenance

Evidence comes from the partial save-UI install receipt, Arm A package and runtime receipts, R315 full-tree PC archive, and two R1b NANDC readbacks. The partial save-UI install left VF2 and the 050 artwork in place. The last complete tree available here predates that receipt. An inherited row records the archived bytes and is explicitly marked when there is no later verification. Runtime data, ROMs, artwork and mutable saves are outside this executable and script inventory.

Paths beginning `release/`, `usb-boot/` and `vf2-candidate/` are relative to `tools/acm`. Archive paths beginning `r315/`, `r337/` and `save-ui-520cb47/` are under this workstation's ignored `build/daytona` tree. The source version and exact-build status are independent. An UNCOMMITTED row explicitly identifies whichever source or build step still lacks a proven committed origin.

| Path | SHA-256 | Source and recipe | Evidence |
| --- | --- | --- | --- |
| `boot/batocera` | `0fffca160f33f38b1d715c433d3d00916e589859ae25a3d786582e25288ab09c` | UNCOMMITTED exact provenance. Candidate source/input in `build-usb-boot.sh` and the archived boot bundle. | R315 inherited file. Latest installed bytes are unverified |
| `vf2/runtime/asound.conf` | `eb3d9f5643a947d48dbb118895e21ae9731cd0aed29bfa72f23f7216102279f4` | `708a644` exact `tools/acm/asound.conf` blob. | R315 inherited file. Latest installed bytes are unverified |
| `vf2/runtime/atlas-bank.txt` | `0f313cc39f3f22d0ad8bf81079d6541d266ba1c9994c05adbe8f7c7c69c74d70` | UNCOMMITTED exact provenance. Candidate source/input in R315 stick archive. | R315 inherited file. Latest installed bytes are unverified |
| `vf2/runtime/clock-watch` | `685f54d87cbad5ca0b7cd57c4125de641501542a6207fbf12405e69b217c7c1c` | UNCOMMITTED exact build recipe. Matching C source in `0400e46` and this branch at `vf2-candidate/clock-watch.c`. | Advisory SHA256SUMS. Linaro 4.9.4 `-std=gnu99 -Os -static -s -mthumb` produces the same size with a different build ID and a few byte differences |
| `vf2/runtime/compose-icon` | `584965f52bebf3a42169e0da9a41ce546e798d0d962976da91c98df6eaefa317` | UNCOMMITTED exact provenance. Candidate source/input in `usb-boot/compose-icon.c` and `build-usb-boot.sh`. | R315 inherited file. Latest installed bytes are unverified |
| `vf2/runtime/daytona-acm` | `6489e75afe8d9e7dab0895c638709e652bf21592a3bbd9a9cccba50474483bdf` | `520cb47` source per install receipt. Archive recipe in `release/build-daytona-release.sh`. | Partial save-UI install receipt and `save-ui-520cb47` forward manifest |
| `vf2/runtime/daytona.env` | `1edc8bba5a51f49b712f44a8342468faeef1c696a697733654c4764634c82a2a` | UNCOMMITTED exact provenance. Candidate source/input in R315 stick archive. | R315 inherited file. Latest installed bytes are unverified |
| `vf2/runtime/env.sh` | `4292e4c2010ec55c7452331900ed442531f173c2deaeff666a55d78ced45ac4e` | `fb94dbb` exact blob under `release/arm-a-env.sh`. | Arm A package manifest |
| `vf2/runtime/evlog` | `22f492d7c5578a2b620c681f87c61fbe855a9b6a8cce84f31d216e591a662f43` | UNCOMMITTED exact provenance. Candidate source/input in `usb-boot/evlog.c` and `build-usb-boot.sh`. | R315 inherited file. Latest installed bytes are unverified |
| `vf2/runtime/lcd-guardian` | `391a3ace6eaa2062ffc5dd88646f24722eb5dc3ff0b64e031a330aa3f48ff03c` | `0400e46` exact rebuild via `vf2-candidate/build-helpers.sh`, or exact source blob for the shell profile. | R315 inherited binary or script. Latest installed bytes are unverified |
| `vf2/runtime/lcd-pace.so` | `037cb28e2730bfa0a27c3c2011d4dc6ffecc6d8179d00d1e2261031fda969997` | `0400e46` exact rebuild via `vf2-candidate/build-helpers.sh`, or exact source blob for the shell profile. | R315 inherited binary or script. Latest installed bytes are unverified |
| `vf2/runtime/ld-linux-armhf.so.3` | `2adf0ced7f4b30641a8ab6d7a953bc871bdbab5ce3eca1d1ee2cf180b21f064d` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/libatomic.so.1` | `22fe3333e72c5238b5561470aa85c1984bc1cec3f9334a680e61ef7811b03b8c` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/libc.so.6` | `4cf55e257b458b440f4240b41ce68f6e0a85a4bc0f4a4b205265065206795e6c` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/libdl.so.2` | `e42c3f8c09142f4d55e5baaba3eff5b5dbe5c5d6a117de8c9392405983c8cf26` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/libgcc_s.so.1` | `6fd3aac66bb006b1c9b738402ac91bbaaa52a44cbb17c8b1d54062f1a6fff8a3` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/libm.so.6` | `df5164f39f04d05fbe796d7b5b7c6d66be3113e612882c7b57bbdaa52f586e84` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/libpthread.so.0` | `c7c5089f56dd122797b4393020aa673c5fffde89395e260843e5225671114e02` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/librt.so.1` | `353b582e366cf502a639e9e977e642fe3c2f01e9ecfa453b2f8ad98ec5f9e2c9` | External ARM runtime input. Provenance is the archived runtime bundle. | R315 inherited library. Latest installed bytes are unverified |
| `vf2/runtime/mbus-guardian` | `008a844e757346dc21dcb78d366abf1a923375064f376e8b6b0da079bce47ad7` | `0400e46` exact rebuild via `vf2-candidate/build-helpers.sh`, or exact source blob for the shell profile. | R315 inherited binary or script. Latest installed bytes are unverified |
| `vf2/runtime/overlay-games.sh` | `aa050f3e2e336945a255b47cbf465cd01f2f6fe8ebfabfe1a1211f602005f6e2` | `fec47a3` exact shell blob | Partial save-UI install receipt and forward manifest |
| `vf2/runtime/profile.sh` | `83297670358f268ee3099d89563f8084716062f91519a3391552bb5bb0ad9e1c` | `0400e46` exact rebuild via `vf2-candidate/build-helpers.sh`, or exact source blob for the shell profile. | R315 inherited binary or script. Latest installed bytes are unverified |
| `vf2/runtime/run-overlay-game` | `0555aa912a1acd169c9200d2f49f1f6244565653ee0649651a6608caa0c60eed` | `fec47a3` exact shell blob | Partial save-UI install receipt and forward manifest |
| `vf2/runtime/sim-affinity.so` | `24164583bbace26366362f66b4bf8ef07e61c11f2b5e6debf12fe70bf0f6944f` | `0400e46` exact rebuild via `vf2-candidate/build-helpers.sh`, or exact source blob for the shell profile. | R315 inherited binary or script. Latest installed bytes are unverified |
| `vf2/runtime/vf2-acm` | `f9a106ecf1f59e9f94de8289206017ae2ed01e99a111cdb724d1e562f397093f` | UNCOMMITTED historical composition. Byte-identical archive rebuild with `release/rebuild-installed-arm-a.sh`. The four production features are now committed as `5a7e93b`, `5abb91c`, `a2777f8`, `961bf49`. | Arm A readback evidence and `r337/stick-A/sha256.json`. Sources in `r337/acm-xrun-forward.cpp`, `acm-vf2-audio-forward.h`, archived `gpu2d-client-vertices.cpp` and `vf2_mali_worker.h` |
| `vf2/runtime/vf2-mqreset` | `93c13c9f28a30d0af6875d79c7f4f6270ec689d8bde8dd337775acf0c3b56360` | UNCOMMITTED exact provenance. Candidate source/input in `usb-boot/mqreset.c` and `build-usb-boot.sh`. | R315 inherited file. Latest installed bytes are unverified |
| `vf2/runtime/vf2-supervisor` | `14357f6079ca4ee07e6e447c01cda6c80ba0f97464e47a3f520b9908107eea5b` | `fec47a3` exact shell blob | Partial save-UI install receipt and forward manifest |
| `vf2/stock/astro` | `ac5b363106134d58cff22c9730fa2de2f2dc7f6bb943e5d3804b7a6b9988c4ff` | `fec47a3` exact shell blob | Partial save-UI install receipt and forward manifest |
| `vf2/stock/hooks/gameapp` | `8c3aa9f12a3dd930c2f4cdf8fdd84f6ba186fccadb5b8e978859cc7d5025fd1e` | `1ea3cb4` exact shell blob in `usb-boot/stock/hooks`. | R315 inherited script. Latest installed bytes are unverified |
| `vf2/stock/hooks/S94vf2diag` | `14947d5628dfef2a3b6b09e04cd9d77b00dec4b21dd9d3807aa276136e98f745` | `8c9475d` exact shell blob in `usb-boot/stock/hooks`. | R315 inherited script. Latest installed bytes are unverified |
| `vf2/stock/hooks/S99vf2diag` | `6782488e42bc4074e4f953f6029fc58eafbabba00d9863198378086e1744aa3e` | `1ea3cb4` exact shell blob in `usb-boot/stock/hooks`. | R315 inherited script. Latest installed bytes are unverified |
| `vf2/stock/hooks/shutdown-detection` | `63a35a01563e79fb11215aca220f733881b7b48a5606056a425e53320f9abb60` | `1ea3cb4` exact shell blob in `usb-boot/stock/hooks`. | R315 inherited script. Latest installed bytes are unverified |
| `NANDC partition` | `01f2ab79bf7dac48c118de90b2cba62ffcc6aa81d61616a9d0c34fbfb355d877` | `26b2ba0`, `9eb07a0` rebuild from archived R1 NANDC image with `release/r1b/build.sh`. | Both NANDC readbacks and R1b package match |
| `NANDC:/UIMAGE` | `b069a56c693b5e7a06ba4032606e8b302251259d3d3156f9013b22d4d5c343aa` | UNCOMMITTED exact kernel recipe. The R1b packer carries the byte-identical archived R1 kernel. Kernel source inputs include `arisc-1400.patch`, `resolved.config`, the Logo A header and `build-logo-a-one-frame.sh`. | Extracted from the R1b FAT image. Kernel build inputs are under `r337/kernel-1400-n31` |
| `NANDC:/URAMDISK` | `8784c25993ff372cacd5c9612317f52f924582368e7c595319e7bc06544bad55` | `26b2ba0`, `9eb07a0` exact rebuild from archived R1 with committed `bootstatus.c`, [extract-strip.py](release/r1b/extract-strip.py) and packer. | Extracted from the R1b FAT image |
| `NANDC:/init` | `9a9b8831fc625699a79b1c9efb5829f19133818dc7c8134034a794ab4931e5e9` | `26b2ba0` exact shell blob `release/r1b/init-release`. | Extracted ramdisk |
| `NANDC:/bootstatus` | `f250dac14b7af5fabd67b13b50158d42b35958bc592b52800bfaa8127d23a5c4` | `26b2ba0` exact ARM rebuild with [extract-strip.py](release/r1b/extract-strip.py). | Rebuilt binary matched both NANDC readbacks byte for byte |
| `NANDC:/usb-poll-delay` | `1c43df9c9433f46c3b29038852ed2d38e6b64127a838e3d646e8e6db306c8758` | `9eb07a0` exact ARM rebuild. | Extracted ramdisk and compiled byte comparison |
| `NANDC:/bs7-stock-wrapper` | `a8076d3d28d21e02012b20eaf7dbf75409a6277134439025f282e368e3305abf` | `9eb07a0` exact shell blob. | Extracted ramdisk |
| `NANDC:/bin/busybox and applet symlinks` | `17aade0fb62f22d8821b6088d4cb984f52fd646f34792e93c38688dc7fd1fc5a` | External BusyBox input inherited from R1, including applet symlink metadata. | Extracted ramdisk. SHA-256 is the BusyBox executable |
| `R1b installation uRamdisk` | `9887bfa6e924c763ab67cbdae8893e0ed1af28e8bc671b21e07be8d28a613237` | `ca6008e` exact rebuild via `release/r1b-installer/build.py` with archived installer template. | PC installer archive and device receipt. The installed partition is listed above |

The historical Arm A reproducer consumes the original archived renderer, host and PGO artifacts. The save-UI release recipe compiles the four ported features from the branch and trains fresh PGO. Original experiment-only PCM pointer probes, wake-on-publication, selector tracing, and boot diagnostic renderers are outside the shipped port. The EGL test fixture is used only for offline gates.

The [R1b build](release/r1b/build.sh) accepts the archived R1 NANDC image, the local Logo A PNG, the local Inter font, and an output directory. [The extractor](release/r1b/extract-strip.py) uses Python and Pillow to check both source files and generate the ignored `strip-data.h` in the output directory. The expected LF header SHA-256 is `c2cbbf72ec0152ecf42db83338989b032e1c59b780226b91bd7e0d389192d6a4`. The ARM build checks the resulting executable hash. The generated header, executable and packed image matched the R1b artifacts, and the executable and image matched both installed NANDC readbacks.

The R1b build reproduces the installed NANDC payload using the verified archived R1 image as input. It builds both shipped custom helper executables from source and checks the unchanged R1 kernel and initramfs members before packing. The earlier kernel and installer source lineage remains listed separately.

## USB squashfs payload

These are the members of the archived `boot/batocera` squashfs listed above. Kit libraries in its `lib/` directory match the eight individual runtime-library hashes already listed. The `/bin/sh` entry is a symlink to BusyBox. The latest on-stick copy of this squashfs is unverified.

| Member | SHA-256 | Source and recipe |
| --- | --- | --- |
| `/sbin/init` | `f6ee961632dcb29fd3405790dbbb63ee32b388770706ffaa5ce06e58b56488d8` | Exact `409ef71` blob in `usb-boot/init`. |
| `/bin/busybox` | `189fe7e40251a79bc029db93edd78ffed0c70cd319ab5dee2603ae7fdb267a2a` | External input. |
| `/opt/vf2/asound.conf` | `eb3d9f5643a947d48dbb118895e21ae9731cd0aed29bfa72f23f7216102279f4` | Exact `708a644` blob in `tools/acm/asound.conf`. |
| `/opt/vf2/compose-icon` | `584965f52bebf3a42169e0da9a41ce546e798d0d962976da91c98df6eaefa317` | UNCOMMITTED exact build provenance. Candidate `usb-boot/compose-icon.c`. |
| `/opt/vf2/env.sh` | `09638357c4db8ad9838933474a0c8caf9d08ba89fadc29d068c7c84dc4e634d3` | UNCOMMITTED generated copy. Inspect `usb-boot.env` and `build-usb-boot.sh`. |
| `/opt/vf2/evlog` | `a54adab2b5a15d3f516f8d22803a6872e412cfb1ef8ac4a1d9e4f7288b135723` | UNCOMMITTED exact build provenance. Candidate `usb-boot/evlog.c`. |
| `/opt/vf2/run-vf2.sh` | `b060d867dade01adcf793651ec13fe00cf8098af21634f32b70c762675259de4` | UNCOMMITTED exact provenance. Candidate `usb-boot/run-vf2.sh`. |
| `/opt/vf2/switchroot` | `3f68694f4ae57ba72f2297a9f2ee5d1ebc524c48674107abf682db0502ee931f` | UNCOMMITTED exact build provenance. Candidate `usb-boot/switchroot.c`. |
| `/opt/vf2/vf2-acm` | `97cdff23367f72301ee18ec5d6c106fed1879d60a397d62854c156098f7973f8` | UNCOMMITTED exact build provenance for the fallback frontend inside this archive. |

The subsequent save-window fix is `8064824`. It has not been included in the installed hashes in this inventory.
