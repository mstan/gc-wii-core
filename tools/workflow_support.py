# SPDX-License-Identifier: MIT
"""Runtime-independent preparation for GameCube consumer tools.

The caller supplies its runtime checkout and title profile. Importing this
module never selects a runtime, starts a game or changes an original image.
"""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
from debug_transport import JsonLineClient
import struct
import subprocess
from uuid import uuid4


def stream_digest(source):
    checksum = hashlib.sha256()
    for block in iter(lambda: source.read(1024 * 1024), b''):
        checksum.update(block)
    return checksum.hexdigest()


def digest(path):
    with Path(path).open('rb') as source:
        return stream_digest(source)


def identity(path):
    return {'path': str(Path(path).resolve()), 'sha256': digest(path)}


class DebugClient:
    """GameCube JSON commands with correlated IDs on a persistent connection."""
    def __init__(self, port, *, connect_timeout=15, read_timeout=30):
        self.serial = 0
        self.transport = JsonLineClient(port, encode=lambda value: json.dumps(value).encode(),
            validate=self.validate, max_response=8 * 1024 * 1024,
            connect_timeout=connect_timeout, read_timeout=read_timeout)

    @staticmethod
    def validate(value, sent):
        if not isinstance(value, dict) or type(value.get('id')) is not int or value['id'] != sent['id']:
            raise RuntimeError('Mismatched debug response ID')
        if value.get('ok') is not True:
            raise RuntimeError(value.get('error', 'Debug command failed'))
        return value

    def command(self, command, **params):
        if set(params) & {'id', 'cmd'}:
            raise ValueError('Reserved debug request fields')
        self.serial += 1
        return self.transport.command({'id': self.serial, 'cmd': command, **params})

    def close(self):
        self.transport.close()

    def __enter__(self):
        return self

    def __exit__(self, *error):
        self.close()


def request(port, command, **params):
    """One bounded newline response; transport errors never terminate a game."""
    if set(params) & {'id', 'cmd'}:
        raise ValueError('Reserved debug request fields')
    with DebugClient(port) as client:
        return client.command(command, **params)


def verified_binary(receipt, key, base=None):
    path = Path(receipt[key])
    if not path.is_absolute() and base is not None:path=Path(base)/path
    path=path.resolve()
    if digest(path) != receipt['sha256']:
        raise ValueError('Built binary differs from receipt: ' + str(path))
    return path


def artifact_closure(host_path, module_path=None):
    """Validate executable/module and every declared sibling runtime library."""
    host_path = Path(host_path).resolve()
    host = json.loads(host_path.read_text(encoding='utf-8'))
    executable = verified_binary(host, 'executable',host_path.parent)
    result = {'host_receipt': identity(host_path),
              'executable': identity(executable), 'runtime_libraries': {}}
    for name, expected in host['runtime_libraries'].items():
        if name in ('', '.', '..') or Path(name).name != name or '/' in name or '\\' in name or ':' in name:
            raise ValueError('Invalid runtime library name')
        if digest(executable.parent / name) != expected:
            raise ValueError('Runtime library changed: ' + name)
        result['runtime_libraries'][name] = expected
    if module_path is not None:
        module_path = Path(module_path).resolve()
        module = json.loads(module_path.read_text(encoding='utf-8'))
        result.update(module_receipt=identity(module_path),
                      module=identity(verified_binary(module, 'module',module_path.parent)))
    return result


def runtime_closure(host_path, module_path, bios, disc):
    host = json.loads(Path(host_path).read_text(encoding='utf-8'))
    configuration = host.get('configuration', {})
    if module_path is None and (configuration.get('title_cpu') != 'function-native' or
                                configuration.get('firmware_cpu') == 'module'):
        raise ValueError('The selected native host requires its native module')
    result = artifact_closure(host_path, module_path)
    files = {name: identity(Path(bios) / name) for name in ('ipl.bin', 'dsp_rom.bin', 'dsp_coef.bin')}
    if files['ipl.bin']['sha256'] != host['firmware']['identity']['ipl']:
        raise ValueError('IPL differs from native host')
    result.update(bios=files, disc=identity(disc))
    return result


def prepare_session(work, name, *, card_fixture=None, fresh=False):
    """Keep persistent session data; seed a card once without overwriting it."""
    if not isinstance(name, str) or not name or name in ('.', '..') or any(c in name for c in '/\\:'):
        raise ValueError('Use one simple session name')
    root = Path(work).resolve() / 'sessions' / name
    # Do not permit a pre-existing symlink/junction to redirect owner data.
    if root.resolve() != root or root.is_symlink():
        raise ValueError('Session directory redirects outside its work root')
    root.mkdir(parents=True, exist_ok=not fresh)
    data, cache, card = root / 'data', root / 'cache', root / 'MemoryCardA.raw'
    for directory in (data, cache):
        if directory.resolve() != directory or directory.is_symlink():
            raise ValueError('Session data directory redirects outside its session')
        directory.mkdir(exist_ok=True)
    if card.resolve() != card or card.is_symlink():
        raise ValueError('Session memory card redirects outside its session')
    if card_fixture is not None and not card.exists():
        card_fixture = Path(card_fixture)
        expected = digest(card_fixture)
        pending = root / ('MemoryCardA.raw.pending-' + uuid4().hex)
        owned = None
        try:
            with card_fixture.open('rb') as source, pending.open('xb') as target:
                created = os.fstat(target.fileno())
                owned = (created.st_dev, created.st_ino)
                shutil.copyfileobj(source, target)
            if digest(pending) != expected or digest(card_fixture) != expected:
                raise ValueError('Memory-card fixture changed while copying')
            # Windows rename refuses an existing destination. POSIX rename
            # replaces one, so publish there with an exclusive hard link.
            if os.name == 'nt':
                pending.rename(card)
            else:
                os.link(pending, card)
        except FileExistsError:
            raise ValueError('Another launcher created this session card') from None
        finally:
            if owned is not None and pending.exists():
                current = pending.stat(follow_symlinks=False)
                if (current.st_dev, current.st_ino) == owned:
                    pending.unlink()
    return {'session': root, 'data': data, 'cache': cache, 'card': card}


def _region(image, offset, length, total, label):
    if not 0 <= offset <= total or not 0 < length <= total - offset:
        raise ValueError(label + ' lies outside the disc')
    image.seek(offset)
    data = image.read(length)
    if len(data) != length:
        raise ValueError('Incomplete ' + label)
    return data


def validate_original_identity(disc, profile):
    result = identity(disc)
    if result['sha256'] != profile['disc_sha256'] or (
            'disc_size' in profile and Path(disc).stat().st_size != profile['disc_size']):
        raise ValueError('Disc differs from the verified original')
    return result


def read_original_disc(disc, profile):
    """Validate an original raw ISO/GCM and return bounded boot regions.

    Title-specific FST/PAK/REL readers remain in the consumer. Existing raw
    reader coverage is retained; compressed formats are not newly claimed.
    """
    disc = Path(disc)
    with disc.open('rb') as image:
        total = image.seek(0, 2)
        header = _region(image, 0, 0x440, total, 'disc header')
        if (header[:6] != profile['disc_id'].encode('ascii') or
                header[6] != profile.get('disc_number', 0) or header[7] != profile['revision'] or
                header[0x1c:0x20] != bytes.fromhex('c2339f3d') or
                total != profile.get('disc_size', total)):
            raise ValueError('Expected the original disc revision')
        offset = struct.unpack_from('>I', header, 0x420)[0]
        if offset < 0x440:
            raise ValueError('Invalid DOL offset')
        dol_header = _region(image, offset, 0x100, total, 'DOL header')
        starts = struct.unpack_from('>18I', dol_header)
        sizes = struct.unpack_from('>18I', dol_header, 0x90)
        sections = [(start, size) for start, size in zip(starts, sizes) if size]
        if not sections or any(start < 0x100 for start, _ in sections):
            raise ValueError('Invalid DOL section offsets')
        length = max(start + size for start, size in sections)
        if length > 16 * 1024 * 1024:
            raise ValueError('DOL extends outside the accepted bounds')
        dol = _region(image, offset, length, total, 'DOL')
        app_header = _region(image, 0x2440, 0x20, total, 'apploader header')
        entry, code, trailer = struct.unpack_from('>3I', app_header, 0x10)
        if not (0 < code <= code + trailer <= 0x200000 and
                0x81200000 <= entry < 0x81200000 + code):
            raise ValueError('Invalid apploader layout')
        app = _region(image, 0x2440, 0x20 + code + trailer, total, 'apploader')
        for key, data in (('dol_sha256', dol), ('apploader_sha256', app)):
            if key in profile and hashlib.sha256(data).hexdigest() != profile[key]:
                raise ValueError('Boot region differs from verified profile: ' + key)
        image.seek(0)
        checksum = stream_digest(image)
        if checksum != profile['disc_sha256']:
            raise ValueError('Disc differs from the verified original')
    return {'disc': {'path': str(disc.resolve()), 'sha256': checksum, 'size': total},
            'header': header, 'dol': dol, 'apploader': app}


def write_original_regions(prepared, directory):
    """Reuse byte-identical extracted inputs; never replace different data."""
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    files = {directory / 'main.dol': prepared['dol'], directory / 'apploader.img': prepared['apploader']}
    for path, data in files.items():
        if path.exists() and path.read_bytes() != data:
            raise FileExistsError('Choose a fresh work root. Existing input differs: ' + str(path))
    for path, data in files.items():
        if not path.exists():
            with path.open('xb') as output:
                output.write(data)
    return {path.name: identity(path) for path in files}


def _git(path, *arguments):
    return subprocess.check_output(['git', '-C', str(path), *arguments], text=True).strip()


def prepare_dependency(engine, work, dependency_id, *, acquire=True):
    """Resolve the runtime engine's own donor lock, with exact clean reuse."""
    engine, work = Path(engine).resolve(), Path(work).resolve()
    donor = engine / 'third_party/bluewake'
    outer = json.loads((engine / 'donors.lock.json').read_text(encoding='utf-8'))
    if _git(donor, 'rev-parse', 'HEAD') != outer['bluewake']['commit'] or _git(
            donor, 'status', '--porcelain', '--untracked-files=normal'):
        raise ValueError('Expected clean pinned BlueWake checkout')
    lock = json.loads((donor / 'config/dependencies.lock.json').read_text(encoding='utf-8'))
    matches = [row for row in lock['dependencies'] if row['id'] == dependency_id]
    if not re.fullmatch(r'[a-z0-9][a-z0-9_-]*', dependency_id) or len(matches) != 1:
        raise ValueError('Unknown or ambiguous donor dependency')
    pin = matches[0]
    if not re.fullmatch(r'[0-9a-fA-F]{40}', pin['sha']):
        raise ValueError('Dependency must have an exact commit pin')
    target = work / 'dependencies' / dependency_id
    if target.resolve() != target or target.is_symlink():
        raise ValueError('Dependency directory redirects outside its work root')
    if not target.exists():
        if not acquire:
            raise FileNotFoundError('Pinned dependency is not available offline: ' + str(target))
        target.mkdir(parents=True)
        subprocess.run(['git', '-C', str(target), 'init'], check=True)
        subprocess.run(['git', '-C', str(target), 'fetch', '--depth', '1', pin['url'], pin['sha']], check=True)
        subprocess.run(['git', '-C', str(target), 'checkout', '--detach', 'FETCH_HEAD'], check=True)
    if _git(target, 'rev-parse', 'HEAD') != pin['sha'] or _git(
            target, 'status', '--porcelain', '--untracked-files=normal'):
        raise ValueError('Expected clean dependency at its donor lock: ' + str(target))
    return target
