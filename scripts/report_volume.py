"""Read the builder's fixed FAT32 layout. Only test fixtures are modified."""
import hashlib
import json
import struct


def offset(stream):
    stream.seek(446 + 2 * 16)
    kind, first, size = struct.unpack("<4xB3xII", stream.read(16))
    if kind != 12 or size != 131072:
        raise ValueError("Expected the 64 MiB report partition")
    return first * 512


def boot_hash(path):
    with path.open("rb") as image:
        remaining = offset(image)
        image.seek(0)
        sha = hashlib.sha256()
        while remaining:
            chunk = image.read(min(remaining, 1048576))
            if not chunk:
                raise ValueError("Truncated image")
            sha.update(chunk)
            remaining -= len(chunk)
        return sha.hexdigest()


class ReportVolume:
    def __init__(self, disk):
        self.start = offset(disk)
        disk.seek(self.start)
        self.data = bytearray(disk.read(64 * 1024 * 1024))
        sector, cluster, reserved, copies = struct.unpack_from("<HBHB", self.data, 11)
        if sector != 512 or copies != 2 or self.data[71:90] != b"SC_REPORTS FAT32   ":
            raise ValueError("Unexpected FAT32 geometry or label")
        self.cluster = sector * cluster
        self.table = reserved * sector
        self.table_size = struct.unpack_from("<I", self.data, 36)[0] * sector
        self.first = self.table + copies * self.table_size
        self.root = struct.unpack_from("<I", self.data, 44)[0]
        self.end = 2 + (len(self.data) - self.first) // self.cluster

    def location(self, cluster):
        if not 2 <= cluster < self.end:
            raise ValueError("Invalid cluster")
        return self.first + (cluster - 2) * self.cluster

    def following(self, cluster):
        return struct.unpack_from("<I", self.data, self.table + 4 * cluster)[0] & 0x0fffffff

    def read(self, cluster):
        result = bytearray()
        visited = set()
        while cluster < 0x0ffffff8:
            if cluster in visited:
                raise ValueError("FAT cycle")
            visited.add(cluster)
            start = self.location(cluster)
            result.extend(self.data[start:start+self.cluster])
            cluster = self.following(cluster)
        return result

    def entries(self, cluster):
        directory = self.read(cluster)
        long_name = ""
        for i in range(0, len(directory), 32):
            entry = directory[i:i+32]
            if entry[0] == 0:
                break
            if entry[0] == 0xe5:
                long_name = ""
                continue
            if entry[11] == 15:
                part = entry[1:11] + entry[14:26] + entry[28:32]
                long_name = part.decode("utf-16-le").rstrip("\0\uffff") + long_name
                continue
            name = long_name or entry[:11].decode("ascii").strip()
            long_name = ""
            if entry[11] & 8 or entry[0] == ord("."):
                continue
            first = (struct.unpack_from("<H", entry, 20)[0] << 16) | struct.unpack_from("<H", entry, 26)[0]
            yield name, first, struct.unpack_from("<I", entry, 28)[0]

    def remove_marker(self, disk):
        """Hide the identity file on an otherwise healthy test copy."""
        root = self.location(self.root)
        marker = next(i for i in range(root, root+self.cluster, 32) if self.data[i:i+11] == b"SILICON ID ")
        disk.seek(self.start + marker)
        disk.write(b"\xe5")

    def fill(self, disk):
        """Use all remaining clusters for a single file in a pristine test copy."""
        free = [c for c in range(2, self.end) if self.following(c) == 0]
        if not free or free[-1] - free[0] + 1 != len(free):
            raise ValueError("Expected a fresh FAT32 test copy")
        for cluster in free:
            nxt = cluster + 1 if cluster != free[-1] else 0x0fffffff
            for table in (self.table, self.table + self.table_size):
                struct.pack_into("<I", self.data, table + 4 * cluster, nxt)
        root = self.location(self.root)
        slot = next(i for i in range(root, root+self.cluster, 32) if self.data[i] == 0)
        self.data[slot:slot+32] = b"FILLER  BIN\x20" + bytes(14) + struct.pack(
            "<HI", free[0], len(free)*self.cluster)
        for info in (1, 7):
            struct.pack_into("<II", self.data, info*512 + 488, 0, 0xffffffff)
        disk.seek(self.start)
        disk.write(self.data)

    def verify(self, expected, inspect=None):
        captures = [(name, first) for name, first, _ in self.entries(self.root) if name.startswith("capture-")]
        if len(captures) != int(expected):
            raise RuntimeError("Unexpected published captures: " + str(captures))
        for name, first in captures:
            files = {file: self.read(cluster)[:size] for file, cluster, size in self.entries(first)}
            if set(files) != {"report.html", "report.json"}:
                raise RuntimeError("Incomplete USB directory")
            report = json.loads(files["report.json"])
            html = files["report.html"].decode()
            if (report["capture_id"] != name or name not in html or report["sampled_at"] not in html or
                    report["simulated"] or not html.endswith("</html>\n")):
                raise RuntimeError("Mismatched USB pair")
            storage = {m["label"]: m["display"] for m in report["storage"]}
            checks = inspect(report, html) if inspect else {}
            return {**checks, "capture": name, "sample": report["sampled_at"], "storage": storage,
                    "html": len(files["report.html"]), "json": len(files["report.json"])}
