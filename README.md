<h1 align="center">
  <img src="assets/branding/mark.svg" width="72" height="72" alt=""><br>
  Siliconoscopy
</h1>

<p align="center">
  <strong>Hardware diagnostics for x86_64 desktops and laptops</strong><br>
  Inspect a PC, watch its sensors, and save a report you can open offline.
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#diagnostics">Diagnostics</a> ·
  <a href="#reports">Reports</a> ·
  <a href="#roadmap">Roadmap</a> ·
  <a href="LICENSE">GPLv3</a>
</p>

**Bootable developer preview** · The x86_64 Alpine ISO boots into the dashboard under UEFI and legacy BIOS in QEMU. Use disposable virtual disks for testing. Physical PC validation is still ahead.

![Siliconoscopy’s System screen showing a simulated laptop’s CPU, memory slots, motherboard and BIOS](assets/screenshots/overview.png)

Siliconoscopy is being built for PCs that won’t boot, have a blank drive, or need a health check before a handoff. The live image runs from RAM. In an offline QEMU test it protected a writable virtual NVMe disk and mounted its FAT16 partition read-only. You can also run the dashboard inside an existing OS. Launching the app alone leaves the host’s disk settings unchanged.

## Quick start

You’ll need Git, a C++20 compiler, CMake 3.20 or newer, Ninja, and SDL2 development files (2.0.18 or newer). The first build downloads pinned, checksum-verified copies of Dear ImGui and nlohmann/json.

| Platform | Setup |
| --- | --- |
| Linux | Install Linux userspace kernel headers for the helper build. Use a Wayland session for the dashboard. From a text console the launcher can start [Cage](https://github.com/cage-kiosk/cage) if it has access to the display and input devices. |
| macOS | Install the Xcode Command Line Tools, then run `brew install cmake ninja sdl2`. Sample mode works on Apple Silicon. |

```sh
git clone https://github.com/raghavnimbalkar1/Siliconoscopy.git
cd Siliconoscopy
./scripts/run-host
```

The first launch opens a simulated laptop. Press **4** to see how a battery with 48 Wh of full capacity and 60 Wh of design capacity reports **80% health**. Press **2** and select a temperature or fan to graph it.

### Inspect a Linux machine

```sh
./scripts/run-host --live
```

Run as a regular user. Live mode reads the running kernel’s `/proc` and `/sys` interfaces. Inside a VM, it sees the virtual hardware exposed to the guest. The top line shows **LIVE LINUX** or **SIMULATED DATA** next to the sample time.

### Try a failing drive

```sh
./scripts/run-host --fixtures tests/fixtures/failing-disk
```

Press **3** to inspect the recorded SMART failure. The drive’s temperature and power-on hours remain visible alongside the warning. You can also explore the [desktop](tests/fixtures/desktop), [laptop](tests/fixtures/laptop) and [missing sensor](tests/fixtures/missing-sensor) samples.

## Diagnostics

| View | Available in the preview |
| --- | --- |
| **System** | CPU model, cores, online threads, clock speeds, usable and available memory, reported DIMM slots and speeds, motherboard and BIOS details |
| **[Sensors](assets/screenshots/sensors.png)** | Current, minimum and maximum temperatures and fan speeds over the last 60 seconds, with gaps in the graph for missing readings |
| **Storage** | Drive models, capacity, read-only status, sequential read speed and available SMART health, wear, temperature and hours |
| **Battery** | Per-pack health, capacity, charge or discharge status, voltage, power and cycle count |

The live image uses a [local service](src/helper) for SMART, memory-slot queries and disk reads. The dashboard runs as an ordinary user. Which fields appear depends on the device and firmware. Sample mode uses recordings, and the standalone Linux preview leaves privileged queries disabled.

### Keyboard controls

- Use **1–6** or **← / →** to change sections. Press **↑ / ↓** to select a reading. Its source appears below the table.
- Press **Enter** for the full value, source and UTC timestamp. **Esc** closes the dialog or exits from the main screen.
- Press **S** to open Sensors, then press it again to cycle through channels. In sample mode, **D** pauses sampling for five seconds while you keep navigating.
- In the live image, press **3**, select a protected data disk and press **B** to start a sequential read. Press **B** again to cancel. The result distinguishes direct reads from buffered reads that may use cached data.

You can also click a section or a row. Click the selected row again to see its details. In the live ISO, exiting the dashboard powers down the guest and clears its temporary reports.

## Reports

Press **E** or click **Export** to save both files. Press **C** in the confirmation dialog to copy the folder path. You can also generate a report without opening a window.

```sh
# Current machine, Linux only
./scripts/run-host --live --report

# Simulated laptop, Linux or macOS
./scripts/run-host --fixtures tests/fixtures/laptop --report
```

The command prints the output directory. Each capture produces a self-contained `report.html` for reading offline and a `report.json` for analysis. Both files share a capture ID and UTC timestamp. The report identifies simulated data and explains missing values.

The live image saves a complete pair in RAM first. When booted from USB, it also tries to save the pair on the original stick’s 64 MiB `SC_REPORTS` partition. Wait for **Safe to remove boot media** before disconnecting it. If export to USB fails, the dialog gives the reason and the RAM path. Reconnecting a stick starts a new connection and leaves USB export disabled for that session.

**RAM copies disappear at shutdown.** The standalone Linux app uses a RAM-backed directory under `/tmp` or `/dev/shm`. The macOS preview uses the system temporary directory.

## Roadmap

- [x] Linux dashboard, simulated machines, sensor history and offline reports
- [x] Boot Alpine Linux from RAM and verify write protection on a disposable virtual NVMe disk
- [x] Add live SMART and memory-slot queries, read-only storage benchmarks and USB report export
- [ ] Add CPU and memory stress tests with emergency stop, plus display, keyboard and stereo checks
- [ ] Validate BIOS and UEFI boot in QEMU and on physical Intel and AMD PCs

## Development

The [sampler](src/app/sampler.cpp) runs the [hardware collectors](src/collectors) in the background. The [SDL2 and Dear ImGui dashboard](src/ui/dashboard.cpp) and [report writer](src/report/export.cpp) read the same snapshot, so a new sensor reading cannot change a report halfway through export.

```sh
./scripts/run-host --test
```

The [tests](tests) cover keyboard and mouse navigation, sensor loss and recovery, battery calculations, SMART failures, and consistency between the HTML and JSON reports. Run `./scripts/run-host --help` for all launch options.

### Build and test the live image

Use a dedicated Alpine 3.25 x86_64 build VM with the main and community repositories enabled. The [VM launcher](scripts/dev-vm) uses a private disk at `.vm/dev.qcow2`. The [SSH wrapper](scripts/guest) expects root SSH access using the local `.vm/id_ed25519` key for image assembly. Create a regular `dev` user in the guest for compilation. Keep the key and disk private. The build needs network access for dependencies and the Alpine mkimage script.

1. Start `./scripts/dev-vm -display none` and wait for the guest login prompt.
2. In another terminal, run `./scripts/build-iso`. The [custom profile](os-build/profile/mkimg.siliconoscopy.sh) assembles the image using the [runtime package versions](os-build/packages/live.lock). The output is `out/day4/siliconoscopy-x86_64.iso` with a SHA-256 file.
3. Shut down the builder with `./scripts/guest poweroff`. Once it exits, run `./scripts/test-iso` on the host. This requires Python 3 and QEMU with x86_64 EDK II firmware. Set `QEMU_DATA` to QEMU’s firmware directory if needed.

The [offline test](scripts/test-iso) attaches a fresh virtual NVMe disk, checks write denial and compares QEMU counters and disk hashes. By default it boots from a virtual CD, ejects it, cancels a throttled read and retries the benchmark before export. Add `--usb normal` to boot from a disposable USB copy, read both reports back and test removal and replacement. Use `--usb full` or `--usb unplug` to test a full partition or removal during a save. Add `--bios` to select legacy BIOS. The default is UEFI.

## License

Siliconoscopy is licensed under the [GNU General Public License v3.0](LICENSE). The bundled IBM Plex Mono typeface uses the [SIL Open Font License](assets/fonts/IBMPlexMono-OFL.txt). The build includes the upstream license notices for Dear ImGui and nlohmann/json.
