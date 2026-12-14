"""Offline checks for one keyboard-only session on the disposable QEMU PC."""
from array import array
import math
import struct
import sys
import time
import wave


def start_workload(key, wait_for, screenshot):
    key("5")
    key("m")
    key("m")
    key("ret")
    wait_for("stress running BOTH 60s", 12)
    screenshot("stress")


def stop_during_read(qmp, key, wait_for, log, result):
    def read_bytes():
        return next(d["stats"]["rd_bytes"] for d in qmp("query-blockstats") if d["device"] == "internal")

    before = read_bytes()
    key("b")
    deadline = time.monotonic() + 4
    while read_bytes() <= before and time.monotonic() < deadline:
        time.sleep(.05)
    if read_bytes() <= before or "sequential read " in log():
        raise RuntimeError("No pending disk operation")
    start = time.monotonic()
    key("x")
    wait_for("stress cleaned pgid=", 6)
    result["stop_confirmation_seconds"] = round(time.monotonic()-start, 2)
    if "stress result Stopped" not in log() or "sequential read " in log():
        raise RuntimeError("Stop was blocked by the drive")
    wait_for("group=empty cgroup=removed", 2)


def interactive(tmp, qmp, key, wait_for, screenshot, result):
    key("6")
    screenshot("hardware")
    key("p")
    fields = {"red": (255, 0, 0), "green": (0, 255, 0), "blue": (0, 0, 255),
              "white": (255, 255, 255), "black": (0, 0, 0), "gray": (128, 128, 128)}
    frame = tmp / "display.ppm"
    for name, color in fields.items():
        qmp("screendump", filename=str(frame), format="ppm")
        header, dimensions, maximum, pixels = frame.read_bytes().split(b"\n", 3)
        if (header != b"P6" or dimensions != b"800 600" or maximum != b"255" or
                pixels != bytes(color) * (800*600)):
            screenshot("unexpected-"+name)
            raise RuntimeError(f"Expected solid {name} at 800x600, got {dimensions!r} {pixels[:3]!r}")
        key("spc")
    result["solid_fields"] = list(fields)
    key("y")
    key("k")
    # The E and 1 keys must stay in the keyboard view, even when held with a modifier.
    keys = [{"type": "qcode", "data": code} for code in ("shift", "a", "e", "1")]
    for down in (True, False):
        ordered = keys if down else reversed(keys)
        qmp("input-send-event", events=[{"type": "key", "data": {"key": k, "down": down}}
                                        for k in ordered])
        time.sleep(.8)
        if down:
            screenshot("rollover")
    key("esc")
    wait_for("keyboard seen=5 rollover=4", 4)
    key("y")
    for code, label in (("l", "Left"), ("r", "Right"), ("t", "Stereo")):
        key(code)
        wait_for(f"audio {label} Played", 8)
        # QA deliberately records a different observation for the left channel.
        # This must remain independent of SDL's playback result.
        if code == "l":
            key("n")
    screenshot("observations")


def verify_recording(path):
    """Measure the output of the emulated sound card, never host speakers or a mic."""
    # Some QEMU WAV backends leave both length placeholders at zero after
    # shutdown. Complete only that exact PCM header in the temporary capture.
    # Reject partial frames. Never alter, invent or discard sample bytes.
    size = path.stat().st_size
    with path.open("r+b") as stream:
        header = stream.read(44)
        if (size > 44 and (size-44) % 4 == 0 and header[:8] == b"RIFF\0\0\0\0" and
                header[8:16] == b"WAVEfmt " and header[16:24] == struct.pack("<IHH", 16, 1, 2)
                and header[32:36] == struct.pack("<HH", 4, 16) and header[36:] == b"data\0\0\0\0"):
            stream.seek(4)
            stream.write(struct.pack("<I", size-8))
            stream.seek(40)
            stream.write(struct.pack("<I", size-44))
    with wave.open(str(path), "rb") as audio:
        if audio.getsampwidth() != 2 or audio.getnchannels() != 2:
            raise RuntimeError("Expected 16-bit stereo capture")
        rate = audio.getframerate()
        if rate != 48000:
            raise RuntimeError("Unexpected virtual device sample rate")
        pcm = array("h", audio.readframes(audio.getnframes()))
        if sys.byteorder != "little":
            pcm.byteswap()
    # Check the complete waveform. A channel can sound on the correct side
    # while still losing part of its tone during an emulator underrun.
    frames = 3*rate//4
    reference = [round(3000 * min(1, i/960, (frames-i-1)/960) * math.sin(2*math.pi*440*i/rate))
                 for i in range(frames)]
    lead = next(i for i, value in enumerate(reference) if value)
    cursor = 0
    verified = {}
    for name, left, right in (("left", 1, 0), ("right", 0, 1), ("stereo", 1, 1)):
        while cursor < len(pcm) and pcm[cursor] == pcm[cursor+1] == 0:
            cursor += 2
        start = cursor-2*lead
        if start < 0 or start+2*frames > len(pcm):
            raise RuntimeError(f"Missing or truncated {name} tone")
        for i, value in enumerate(reference):
            pos = start+2*i
            # Python round and C++ lround may differ by a single integer step.
            if abs(pcm[pos]-left*value) > 1 or abs(pcm[pos+1]-right*value) > 1:
                raise RuntimeError(f"Unexpected {name} sample at frame {i}")
        cursor = start+2*frames
        verified[name] = frames
    if any(pcm[cursor:]):
        raise RuntimeError("Unexpected sound after stereo tone")
    return verified


def verify_report(report, html):
    fields = {item["label"]: item["value"] for item in report["verification"]}
    stress = {item["label"]: item["value"] for item in report["stress"]}
    if (fields["Colors displayed"] != 6 or fields["Unique keys"] != 5 or
            fields["Maximum simultaneous keys"] != 4 or fields["Display observation"] != "Pass" or
            fields["Keyboard observation"] != "Pass" or fields["Left observation"] != "Fail" or
            fields["Right observation"] is not None or fields["Stereo observation"] is not None or
            any(fields[name+" playback"] != "Played" for name in ("Left", "Right", "Stereo")) or
            not stress["Run status"].startswith("Stopped") or stress["Workload"] != "BOTH" or
            "Left observation" not in html or "Fail" not in html or "Left playback" not in html or
            "Played" not in html or "Stopped" not in html):
        raise RuntimeError("Report lost workload, playback or scripted operator observations")
    return {"stress": stress, "scripted_checks": fields}
