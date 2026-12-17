"""Independent checks on the running PC and its post-shutdown evidence."""
import hashlib
import json
from pathlib import Path
import re


CASES = ("bios-usb-normal-mixed", "uefi-exercise", "uefi-usb-normal-diskless",
         "bios", "uefi", "uefi-usb-full", "uefi-usb-missing", "uefi-usb-unplug")
WRITES = ("wr_bytes", "wr_operations", "unmap_bytes", "unmap_operations", "failed_wr_operations",
          "failed_unmap_operations", "invalid_wr_operations", "invalid_unmap_operations")


def memory(log, exercise, counts=None):
    """Peak sampled guest memory pressure. Linux includes reclaimable cache in MemAvailable."""
    peaks = {}
    for phase, total, available in re.findall(r"SILICON: memory (copy|dashboard|stress) (\d+) (\d+)", log):
        total, available = int(total), int(available)
        if not 0 < available <= total <= 4096*1024:
            raise RuntimeError("Invalid guest memory sample")
        row = peaks.setdefault(phase, {"samples": 0, "total_kib": total, "peak_used_kib": 0})
        if counts and row["samples"] >= counts[phase]["samples"]:
            continue
        row["samples"] += 1
        row["peak_used_kib"] = max(row["peak_used_kib"], total-available)
    for phase in (["copy", "dashboard", "stress"] if exercise else ["copy", "dashboard"]):
        if phase not in peaks or not peaks[phase]["samples"]:
            raise RuntimeError("Missing memory samples during " + phase)
    return peaks


def check_devices(log, layout, usb, wait_for, result):
    boot = re.search(r"SILICON: media=\S+ source=/dev/(\w+)", log)
    if not boot:
        raise RuntimeError("No boot source recorded")
    name = boot[1]
    result["boot_device"] = name
    if usb:
        if not re.fullmatch(r"sd[a-z]", name):
            raise RuntimeError("Unexpected USB source")
        for suffix in ("", "1", "2", "3"):
            wait_for(f"block {name}{suffix} ro=1 ioctl=1", 3)
    if layout == "diskless":
        nodes = set(re.findall(r"SILICON: block (\w+) ro=", log))
        if nodes != {name + suffix for suffix in ("", "1", "2", "3")} or "smartctl status=" in log:
            raise RuntimeError("Unexpected disk present")
        return
    wait_for("block nvme0n1 ro=1 ioctl=1", 3)
    if layout == "fat":
        for token in ("block nvme0n1p1 ro=1 ioctl=1", "mount nvme0n1p1 vfat ro,",
                      "disposable write denied (EROFS)"):
            wait_for(token, 3)
        return
    if "block nvme0n1p" in log:
        raise RuntimeError("Expected an unpartitioned NVMe")
    sata = "sdb" if name == "sda" else "sda"
    result["sata_device"] = sata
    for suffix in ("", "1", "2", "3", "4", "5", "6"):
        wait_for(f"block {sata}{suffix} ro=1 ioctl=1", 3)
    for number, kind in ((1, "ntfs3"), (4, "ext4"), (5, "ext4")):
        token = f"mount {sata}{number} {kind} ro,"
        wait_for(token, 3)
        options = log.split(token, 1)[1].splitlines()[0].split(" requested=")[0].split(",")
        if not {"nodev", "nosuid", "noexec"}.issubset(options):
            raise RuntimeError("Missing protective mount options")
        if kind == "ext4" and not {"norecovery", "noload"}.intersection(options):
            raise RuntimeError("Journal replay was not disabled")
    for part, reason in ((2, "NTFS dirty"), (3, "NTFS sleep state unsafe"), (6, "BitLocker")):
        wait_for(f"skipped {sata}{part} ({reason})", 3)
        if f"mount {sata}{part} " in log:
            raise RuntimeError("Unsafe volume mounted")


def check_report(result):
    fields = result["report"]["storage"]
    if result["layout"] == "diskless":
        if fields.get("Storage") != "No internal drives detected" or any("SMART" in k for k in fields):
            raise RuntimeError("Missing diskless indication")
        return
    if ("MiB/s" not in fields["nvme0n1 / Read speed"] or fields["nvme0n1 / SMART"] != "Passed" or
            fields["nvme0n1 / Block access"] != "Read-only"):
        raise RuntimeError("Missing NVMe diagnostic results")
    if result["layout"] == "mixed":
        disk = result["sata_device"]
        if (fields["nvme0n1 / Layout"] != "Unpartitioned" or fields[disk+" / Block access"] != "Read-only"
                or disk+" / SMART" not in fields):
            raise RuntimeError("Missing storage topology or health")
        expected = ("ntfs3 read-only", "Closed - NTFS dirty", "Closed - NTFS sleep state unsafe",
                    "ext4 read-only", "ext4 read-only", "Closed - BitLocker")
        for n, value in enumerate(expected, 1):
            if fields[f"{disk} / {disk}{n}"] != value:
                raise RuntimeError("Missing partition decision")


def audit(folder):
    """Recheck saved evidence against one ISO, including after a targeted rerun."""
    iso = folder / "siliconoscopy-x86_64.iso"
    with iso.open("rb") as source:
        sha = hashlib.sha256()
        for chunk in iter(lambda: source.read(1024*1024), b""):
            sha.update(chunk)
    checksum = sha.hexdigest()
    if iso.with_suffix(".iso.sha256").read_text().split()[0] != checksum:
        raise RuntimeError("Candidate checksum mismatch")
    print("SHA-256", checksum)
    for name in CASES:
        data = json.loads((folder / (name+".json")).read_text())
        log = (folder / (name+".log")).read_text(errors="replace")
        layout = "mixed" if name.endswith("mixed") else "diskless" if name.endswith("diskless") else "fat"
        drives = {"mixed": {"sata", "internal"}, "fat": {"internal"}, "diskless": set()}[layout]
        usb = None if name in ("bios", "uefi") else "normal"
        if name.endswith(("-full", "-missing", "-unplug")):
            usb = name.split("-")[-1]
        # The serial log can include additional samples between Esc and poweroff.
        if (not data["passed"] or data["iso_sha256"] != checksum or data["layout"] != layout or
                data["mode"] != name.split("-")[0] or data["usb"] != usb or set(data["drives"]) != drives or
                data["ram_mib"] != 4096 or data["renderer"] != "software" or
                "Kernel panic" in log or "dashboard closed" not in log or
                data["memory"] != memory(log, name == "uefi-exercise", data["memory"])):
            raise RuntimeError("Incomplete or mismatched case " + name)
        for disk, record in data["drives"].items():
            if (not record["host_disk_writable"] or record["before"] != record["after"] or
                    not record["counters"]["rd_bytes"] or any(record["counters"][key] for key in WRITES)):
                raise RuntimeError(f"{name}: check {disk} protection")
        if not usb and not (data["disc_ejected"] and data["read_cancelled"]):
            raise RuntimeError("Incomplete optical session " + name)
        if usb in ("normal", "unplug") and not data["usb_removed"]:
            raise RuntimeError("USB removal missing " + name)
        if usb == "normal":
            check_report(data)
            if data["clone_after"] != checksum or len(set(data["usb_generations"])) < 2:
                raise RuntimeError("USB replacement failed " + name)
        if data["usb"] and data["boot_before"] != data["boot_after"]:
            raise RuntimeError("Boot area changed " + name)
        if name == "uefi-exercise":
            from verification import verify_recording
            if data["audio_frames"] != verify_recording(folder / (name+".wav")):
                raise RuntimeError("Audio evidence changed")
        peaks = " ".join(f"{p}={v['peak_used_kib']/1024:.1f}" for p, v in data["memory"].items())
        print(f"{name}  disks={len(drives)}  peak MiB  {peaks}")


if __name__ == "__main__":
    audit(Path(__file__).resolve().parents[1] / "out/day6")
