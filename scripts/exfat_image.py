"""Build and verify PS5 application exFAT images using regular files only.

Format: https://learn.microsoft.com/en-us/windows/win32/fileio/exfat-specification
Loader profile: https://github.com/drakmor/shadowMountPlus (64 KiB clusters).
The formatter initializes standard metadata; this writer adds contiguous streams.
No mount, loop device, physical disk or console access is involved.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CLUSTER_BYTES = 65536
END = 0xFFFFFFFF


def checksum(data: bytes, bits: int, exclude=()) -> int:
    value = 0
    for offset, byte in enumerate(data):
        if offset not in exclude:
            value = (((value >> 1) | ((value & 1) << (bits - 1))) + byte) & ((1 << bits) - 1)
    return value


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def upcase_table(data: bytes) -> list[int]:
    words = list(struct.unpack('<' + 'H' * (len(data) // 2), data))
    table = list(range(65536))
    index = codepoint = 0
    while codepoint < 65536:
        word = words[index]
        index += 1
        if word == 0xFFFF and codepoint != 65535:
            count = words[index]
            index += 1
            if not count or codepoint + count > 65536:
                raise ValueError('Invalid compressed up-case table')
            codepoint += count
        else:
            table[codepoint] = word
            codepoint += 1
    return table


def name_bytes(name: str, table: list[int]) -> tuple[bytes, bytes]:
    if name in {'.', '..'} or name.endswith((' ', '.')) or any(ord(c) < 32 or c in '"*/:<>?\\|' for c in name):
        raise ValueError(f'Filename is not supported by exFAT: {name!r}')
    raw = name.encode('utf-16le')
    if not 1 <= len(raw) // 2 <= 255:
        raise ValueError(f'Filename needs 1..255 UTF-16 units: {name!r}')
    folded = b''.join(struct.pack('<H', table[c[0]]) for c in struct.iter_unpack('<H', raw))
    return raw, folded


@dataclass
class Node:
    path: Path
    directory: bool
    children: list[Node] = field(default_factory=list)
    size: int = 0
    clusters: list[int] = field(default_factory=list)


def scan(path: Path) -> Node:
    if path.is_symlink():
        raise ValueError(f'Source symlinks are not supported: {path}')
    if path.is_dir():
        return Node(path, True, [scan(p) for p in sorted(path.iterdir(), key=lambda p: p.name)])
    if not path.is_file():
        raise ValueError(f'Source must contain regular files: {path}')
    return Node(path, False, size=path.stat().st_size)


def nodes(root: Node):
    yield root
    for child in root.children:
        yield from nodes(child)


def entry_bytes(name: str) -> int:
    return (2 + math.ceil(len(name.encode('utf-16le')) / 30)) * 32


class Volume:
    def __init__(self, stream):
        self.stream = stream
        boot = self.read(0, 512)
        if boot[3:11] != b'EXFAT   ' or boot[110] != 1:
            raise ValueError('Expected a standard single-FAT exFAT image')
        self.sector = 1 << boot[108]
        self.cluster = self.sector * (1 << boot[109])
        self.fat_offset = struct.unpack_from('<I', boot, 80)[0] * self.sector
        self.heap = struct.unpack_from('<I', boot, 88)[0] * self.sector
        self.count = struct.unpack_from('<I', boot, 92)[0]
        self.root = struct.unpack_from('<I', boot, 96)[0]
        self.fat = bytearray(self.read(self.fat_offset, struct.unpack_from('<I', boot, 84)[0] * self.sector))
        self.root_clusters = self.chain(self.root)
        root_data = self.cluster_data(self.root_clusters)
        entries = [root_data[i:i+32] for i in range(0, len(root_data), 32)]
        bitmap = next(e for e in entries if e[0] == 0x81)
        upcase = next(e for e in entries if e[0] == 0x82)
        self.bitmap_clusters = self.chain(struct.unpack_from('<I', bitmap, 20)[0])
        self.bitmap_size = struct.unpack_from('<Q', bitmap, 24)[0]
        self.bitmap = bytearray(self.cluster_data(self.bitmap_clusters)[:self.bitmap_size])
        table = self.cluster_data(self.chain(struct.unpack_from('<I', upcase, 20)[0]))[:struct.unpack_from('<Q', upcase, 24)[0]]
        if checksum(table, 32) != struct.unpack_from('<I', upcase, 4)[0]:
            raise ValueError('Up-case table checksum mismatch')
        self.upcase = upcase_table(table)
        self.next_free = 2
        self.special_entries = b''.join(e for e in entries if e[0] in (0x81, 0x82, 0x83))

    def read(self, offset, size):
        self.stream.seek(offset)
        data = self.stream.read(size)
        if len(data) != size:
            raise ValueError('Image is truncated')
        return data

    def write(self, offset, data):
        self.stream.seek(offset)
        self.stream.write(data)

    def cluster_offset(self, cluster):
        if not 2 <= cluster < self.count + 2:
            raise ValueError('Cluster is outside this image')
        return self.heap + (cluster - 2) * self.cluster

    def chain(self, first):
        result = []
        current = first
        while 2 <= current < self.count + 2:
            if current in result:
                raise ValueError('Cyclic FAT chain')
            result.append(current)
            current = struct.unpack_from('<I', self.fat, current * 4)[0]
        if current < 0xFFFFFFF8:
            raise ValueError('Unterminated FAT chain')
        return result

    def cluster_data(self, chain):
        return b''.join(self.read(self.cluster_offset(c), self.cluster) for c in chain)

    def allocated(self, cluster):
        index = cluster - 2
        return bool(self.bitmap[index // 8] & (1 << (index % 8)))

    def allocate(self, count):
        if not count:
            return []
        first = self.next_free
        while first + count <= self.count + 2:
            occupied = next((c for c in range(first, first + count) if self.allocated(c)), None)
            if occupied is not None:
                first = occupied + 1
                continue
            result = list(range(first, first + count))
            for c in result:
                index = c - 2
                self.bitmap[index // 8] |= 1 << (index % 8)
            self.next_free = first + count
            return result
        raise ValueError('Image has insufficient contiguous free space')

    def write_clusters(self, chain, data):
        if len(data) > len(chain) * self.cluster:
            raise ValueError('Directory exceeds its allocation')
        for i, c in enumerate(chain):
            part = data[i*self.cluster:(i+1)*self.cluster]
            self.write(self.cluster_offset(c), part + bytes(self.cluster-len(part)))


def file_entry(node: Node, table: list[int]) -> bytes:
    raw, folded = name_bytes(node.path.name, table)
    count = math.ceil(len(raw) / 30)
    primary = bytearray(32)
    primary[0:2] = bytes((0x85, 1 + count))
    struct.pack_into('<H', primary, 4, 0x10 if node.directory else 0x20)
    # Reproducible valid timestamps: 1980-01-01 00:00 UTC.
    struct.pack_into('<III', primary, 8, 0x00210000, 0x00210000, 0x00210000)
    primary[22:25] = b'\x80\x80\x80'
    stream = bytearray(32)
    stream[0:4] = bytes((0xC0, 3 if node.clusters else 1, 0, len(raw)//2))
    struct.pack_into('<H', stream, 4, checksum(folded, 16))
    struct.pack_into('<Q', stream, 8, node.size)
    struct.pack_into('<I', stream, 20, node.clusters[0] if node.clusters else 0)
    struct.pack_into('<Q', stream, 24, node.size)
    names = b''.join(bytes((0xC1, 0)) + raw[i:i+30].ljust(30, b'\0') for i in range(0, len(raw), 30))
    result = primary + stream + names
    struct.pack_into('<H', result, 2, checksum(result, 16, (2, 3)))
    return bytes(result)


def populate(image: Path, source: Path, root: Node) -> dict[str, str]:
    files = {}
    with image.open('r+b') as stream:
        volume = Volume(stream)
        if volume.cluster != CLUSTER_BYTES:
            raise ValueError('PS5 image requires 64 KiB clusters')
        for node in nodes(root):
            if node.directory:
                seen = set()
                for child in node.children:
                    _, folded = name_bytes(child.path.name, volume.upcase)
                    if folded in seen:
                        raise ValueError(f'Case-insensitive filename collision in {node.path}')
                    seen.add(folded)
                size = sum(entry_bytes(c.path.name) for c in node.children) + 32
                if node is root:
                    size += len(volume.special_entries)
                node.size = math.ceil(size / volume.cluster) * volume.cluster
            needed = math.ceil(node.size / volume.cluster)
            if node is root:
                node.clusters = volume.root_clusters + volume.allocate(needed - len(volume.root_clusters))
                for i, c in enumerate(node.clusters):
                    struct.pack_into('<I', volume.fat, c*4, node.clusters[i+1] if i+1<len(node.clusters) else END)
            else:
                node.clusters = volume.allocate(needed)
        for node in nodes(root):
            if node.directory:
                data = b''.join(file_entry(child, volume.upcase) for child in node.children) + bytes(32)
                if node is root:
                    data = volume.special_entries + data
                volume.write_clusters(node.clusters, data)
            else:
                h = hashlib.sha256()
                remaining = node.size
                with node.path.open('rb') as input_stream:
                    if node.clusters:
                        stream.seek(volume.cluster_offset(node.clusters[0]))
                    while remaining:
                        chunk = input_stream.read(min(1024*1024, remaining))
                        if not chunk:
                            raise ValueError(f'Source changed during packaging: {node.path}')
                        stream.write(chunk)
                        h.update(chunk)
                        remaining -= len(chunk)
                    if input_stream.read(1):
                        raise ValueError(f'Source changed during packaging: {node.path}')
                files[node.path.relative_to(source).as_posix()] = h.hexdigest()
                if len(files) % 1000 == 0:
                    print(f'EXFAT: {len(files)} application files copied',flush=True)
        volume.write(volume.fat_offset, volume.fat)
        volume.write_clusters(volume.bitmap_clusters, bytes(volume.bitmap))
        used = sum(volume.allocated(c) for c in range(2, volume.count+2))
        for sector in (0, 12):
            volume.write(sector*volume.sector+112, bytes((used*100//volume.count,)))
        stream.flush()
        os.fsync(stream.fileno())
    return files


def verify_contents(image: Path, expected: dict[str, str]) -> dict:
    actual = {}
    with image.open('rb') as stream:
        volume = Volume(stream)
        # Verify both boot regions. PercentInUse and VolumeFlags are excluded by the spec.
        for start in (0, 12*volume.sector):
            region = volume.read(start, 11*volume.sector)
            value = checksum(region, 32, (106, 107, 112))
            if volume.read(start+11*volume.sector, volume.sector) != struct.pack('<I', value)*(volume.sector//4):
                raise ValueError('Boot checksum mismatch')
        visited = set()
        def directory(chain, prefix, depth=0):
            if depth > 64 or tuple(chain) in visited:
                raise ValueError('Invalid directory graph')
            visited.add(tuple(chain))
            data = volume.cluster_data(chain)
            i = 0
            while i+32 <= len(data) and data[i]:
                if data[i] != 0x85:
                    i += 32
                    continue
                group = data[i:i+(data[i+1]+1)*32]
                if checksum(group, 16, (2, 3)) != struct.unpack_from('<H', group, 2)[0]:
                    raise ValueError('Directory entry checksum mismatch')
                secondary = group[32:64]
                raw = b''.join(group[j+2:j+32] for j in range(64, len(group), 32))[:secondary[3]*2]
                name = raw.decode('utf-16le')
                _, folded = name_bytes(name, volume.upcase)
                if checksum(folded, 16) != struct.unpack_from('<H', secondary, 4)[0]:
                    raise ValueError('Filename hash mismatch')
                size = struct.unpack_from('<Q', secondary, 24)[0]
                first = struct.unpack_from('<I', secondary, 20)[0]
                clusters = list(range(first, first+math.ceil(size/volume.cluster))) if secondary[1]&2 else volume.chain(first) if size else []
                if any(not volume.allocated(c) for c in clusters):
                    raise ValueError('Stream uses an unallocated cluster')
                relative = prefix+name
                if struct.unpack_from('<H', group, 4)[0]&16:
                    directory(clusters, relative+'/', depth+1)
                else:
                    h = hashlib.sha256()
                    remaining = size
                    for c in clusters:
                        part = volume.read(volume.cluster_offset(c), min(remaining, volume.cluster))
                        h.update(part)
                        remaining -= len(part)
                    if relative in actual:
                        raise ValueError('Duplicate image path')
                    actual[relative] = h.hexdigest()
                i += len(group)
        directory(volume.root_clusters, '')
    if actual != expected:
        raise ValueError('Image file inventory or contents do not match the packaged application')
    return {'fileHashesVerified':len(actual),'clusterBytes':CLUSTER_BYTES,'bootChecksumsValid':True}


def build_image(source: Path, output: Path) -> dict:
    source = source.resolve()
    if not source.is_dir() or not (source/'eboot.bin').is_file() or not (source/'sce_sys/param.json').is_file():
        raise ValueError('Source must be the built application root containing eboot.bin and sce_sys/param.json')
    if output.is_symlink() or (output.exists() and not output.is_file()):
        raise ValueError('Output must be a regular .exfat image file')
    output = output.resolve()
    if not output.is_relative_to(ROOT) or output.is_relative_to(source) or output.suffix != '.exfat':
        raise ValueError('Output must be a .exfat file inside this project, outside the application folder')
    for sidecar in (output.with_suffix('.exfat.receipt.json'),output.with_suffix('.exfat.sha256'),ROOT/'EXFAT-REPORT.json'):
        if sidecar.is_symlink() or (sidecar.exists() and not sidecar.is_file()):
            raise ValueError(f'Report output must be a regular file: {sidecar}')
    mkfs, fsck = shutil.which('mkfs.exfat'), shutil.which('fsck.exfat')
    if not mkfs or not fsck:
        raise RuntimeError('Install exfatprogs in this WSL distro: sudo apt-get install -y exfatprogs')
    tree = scan(source)
    allocation = sum((math.ceil(n.size/CLUSTER_BYTES)*CLUSTER_BYTES if not n.directory else
                      math.ceil((sum(entry_bytes(c.path.name) for c in n.children)+128)/CLUSTER_BYTES)*CLUSTER_BYTES)
                     for n in nodes(tree))
    image_size = max(128*1024*1024, math.ceil((allocation+max(64*1024*1024, allocation//4))/(64*1024*1024))*(64*1024*1024))
    title = json.loads((source/'sce_sys/param.json').read_text())['titleId']
    if len(title.encode('utf-16le')) > 22:
        raise ValueError('Title ID is too long for the image label')
    output.parent.mkdir(parents=True, exist_ok=True)
    descriptor, temporary_name = tempfile.mkstemp(prefix=output.stem+'-', suffix='.exfat.part', dir=output.parent)
    os.close(descriptor)
    temporary = Path(temporary_name)
    try:
        with temporary.open('wb') as stream:
            stream.truncate(image_size)
        command = subprocess.run([mkfs,'-c','64K','-L',title,str(temporary)],capture_output=True,text=True,check=True)
        print(command.stdout.strip(), flush=True)
        files = populate(temporary,source,tree)
        check = subprocess.run([fsck,'-n',str(temporary)],capture_output=True,text=True,check=True)
        print(check.stdout.strip(), flush=True)
        verification = verify_contents(temporary,files)
        temporary.replace(output)
        report = {'image':output.name,'bytes':output.stat().st_size,'sha256':digest(output),'titleId':title,
                  'profile':'512-byte sectors / 64 KiB clusters / application files at volume root',
                  **verification,'fsckReadOnlyPassed':True,'formatter':command.stdout.splitlines()[0],
                  'mountUsed':False,'physicalDiskAccess':False,'hardwareTested':False,'files':files}
        output.with_suffix('.exfat.receipt.json').write_text(json.dumps(report,indent=2)+'\n')
        output.with_suffix('.exfat.sha256').write_text(report['sha256']+'  '+output.name+'\n')
        if source == (ROOT/'runtime/dist'/title).resolve():
            write_project_report(report)
        print(f'EXFAT COMPLETE: {output} ({len(files)} verified files)',flush=True)
        return report
    finally:
        if temporary.exists():
            temporary.unlink()


def write_project_report(report: dict):
    """Record concise build evidence separately from the image's full inventory."""
    (ROOT/'EXFAT-REPORT.json').write_text(json.dumps(
        {key:value for key,value in report.items() if key != 'files'},indent=2)+'\n')


def main():
    title = json.loads((ROOT/'app/app.json').read_text())['titleId']
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source',type=Path,default=ROOT/'runtime/dist'/title)
    parser.add_argument('--output',type=Path,default=ROOT/'runtime/dist'/f'{title}.exfat')
    args = parser.parse_args()
    build_image(args.source,args.output)


if __name__ == '__main__':
    main()
