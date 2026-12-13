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

**Developer preview** · Read live hardware data on Linux or explore simulated machines on Linux and macOS. The bootable USB image is still in development.

![Siliconoscopy’s System screen showing a simulated laptop’s CPU, memory slots, motherboard and BIOS](assets/screenshots/overview.png)

Siliconoscopy is being built for PCs that won’t boot, have a blank drive, or need a health check before a handoff. The planned Alpine Linux image will boot from USB, run from RAM and protect internal drives against writes. The current preview runs inside an existing operating system.

## Quick start

You’ll need Git, a C++20 compiler, CMake 3.20 or newer, Ninja, and SDL2 development files (2.0.18 or newer). The first build downloads pinned, checksum-verified copies of Dear ImGui and nlohmann/json.

| Platform | Setup |
| --- | --- |
| Linux | Use a Wayland session for the dashboard. From a text console the launcher can start [Cage](https://github.com/cage-kiosk/cage) if it has access to the display and input devices. |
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
| **System** | CPU model, cores, online threads, clock speeds, usable and available memory, motherboard and BIOS details |
| **[Sensors](assets/screenshots/sensors.png)** | Current, minimum and maximum temperatures and fan speeds over the last 60 seconds, with gaps in the graph for missing readings |
| **Storage** | Drive models and capacities from Linux, plus health, wear, temperature and hours from recorded SMART data |
| **Battery** | Per-pack health, capacity, charge or discharge status, voltage, power and cycle count |

Hardware support depends on the drivers and firmware. Live SMART queries and detailed memory-slot inspection are planned. The preview uses recorded `smartctl` and `dmidecode` output for those fields.

### Keyboard controls

- Use **1–6** or **← / →** to change sections. Press **↑ / ↓** to select a reading. Its source appears below the table.
- Press **Enter** for the full value, source and UTC timestamp. **Esc** closes the dialog or exits from the main screen.
- Press **S** to open Sensors, then press it again to cycle through channels. In sample mode, **D** pauses sampling for five seconds while you keep navigating.

You can also click a section or a row. Click the selected row again to see its details.

## Reports

Press **E** or click **Export** to save both files. Press **C** in the confirmation dialog to copy the folder path. You can also generate a report without opening a window.

```sh
# Current machine, Linux only
./scripts/run-host --live --report

# Simulated laptop, Linux or macOS
./scripts/run-host --fixtures tests/fixtures/laptop --report
```

The command prints the output directory. Each capture produces a self-contained `report.html` for reading offline and a `report.json` for analysis. Both files share a capture ID and UTC timestamp. The report identifies simulated data and explains missing values.

Linux stores reports in RAM under `/tmp` or `/dev/shm`. **Copy any report you want to keep before shutting down.** The macOS preview uses the system temporary directory.

## Roadmap

- [x] Linux dashboard, simulated machines, sensor history and offline reports
- [ ] Boot an Alpine Linux image into RAM and verify internal drive write protection
- [ ] Add live SMART and memory-slot queries, read-only storage benchmarks and USB report export
- [ ] Add CPU and memory stress tests with emergency stop, plus display, keyboard and stereo checks
- [ ] Validate BIOS and UEFI boot in QEMU and on physical Intel and AMD PCs

## Development

The [sampler](src/app/sampler.cpp) runs the [hardware collectors](src/collectors) in the background. The [SDL2 and Dear ImGui dashboard](src/ui/dashboard.cpp) and [report writer](src/report/export.cpp) read the same snapshot, so a new sensor reading cannot change a report halfway through export.

```sh
./scripts/run-host --test
```

The [tests](tests) cover keyboard and mouse navigation, sensor loss and recovery, battery calculations, SMART failures, and consistency between the HTML and JSON reports. Run `./scripts/run-host --help` for all launch options.

## License

Siliconoscopy is licensed under the [GNU General Public License v3.0](LICENSE). The bundled IBM Plex Mono typeface uses the [SIL Open Font License](assets/fonts/IBMPlexMono-OFL.txt). The build includes the upstream license notices for Dear ImGui and nlohmann/json.
