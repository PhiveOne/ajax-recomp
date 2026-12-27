"""The Ajax romset (MAME set `ajax`, Konami GX770, 1987): its ROM files, regions, inputs and DIP switches.

From MAME's src/mame/konami/ajax.cpp (BSD-3-Clause; see licenses/mame-ajax.md). Members of the ZIP are matched by CRC32
and size, then checked against the SHA-1 when read, so renamed members are accepted. Nothing is extracted or written
beside the ZIP. Japanese/US clone sets are not described yet: only the parent set `ajax` is recognised.
"""
from __future__ import annotations

import hashlib
import zlib
from dataclasses import dataclass
from pathlib import Path
from zipfile import ZipFile

from .common import ConversionError

SET = 'ajax'
TITLE = 'Ajax'
ROTATION = 90
REGIONS = {'maincpu': 0x20000, 'sub': 0x18000, 'audiocpu': 0x8000, 'k052109': 0x80000, 'k051960': 0x100000,
           'k051316': 0x80000, 'proms': 0x200, 'k007232_1': 0x40000, 'k007232_2': 0x80000}
# (region, file, offset, size, crc32, sha1, stride): stride 4 is ROM_LOAD32_BYTE (one byte in every four).
ROMS = (
    ('maincpu', '770_m01.n11', 0x000000, 0x10000, 0x4a64e53a, 'acd249bfcb5f248c41b3e40c7c1bce1b8c645d3a', 1),
    ('maincpu', '770_l02.n12', 0x010000, 0x10000, 0xad7d592b, 'c75d9696b16de231c479379dd02d33fe54021d88', 1),
    ('sub', '770_f04.g16', 0x000000, 0x10000, 0xe0e4ec9c, '15ae09c3ad67ec626d8178ec1417f0c57ca4eca4', 1),
    ('sub', '770_l05.i16', 0x010000, 0x08000, 0xed64fbb2, '429046edaf1299afa7fb9c385b4ef0c244ec2409', 1),
    ('audiocpu', '770_h03.f16', 0x000000, 0x08000, 0x2ffd2afc, 'ca2ef684f87bcf9b70b3ec66ec80685edaf04b9b', 1),
    ('k052109', '770c13-a.f3', 0x000000, 0x10000, 0x4ef6fff2, '0a2953f6907738b795d96184329431539386a463', 4),
    ('k052109', '770c13-c.f4', 0x000001, 0x10000, 0x97ffbab6, '97d9a39600eed918e12908a9abed0d4161c20ef6', 4),
    ('k052109', '770c12-a.f5', 0x000002, 0x10000, 0x6c0ade68, '35e4548a37e19210c767ef2ed4c514dbde6806c2', 4),
    ('k052109', '770c12-c.f6', 0x000003, 0x10000, 0x61fc39cc, '34d0342ec0878590c289a66b39bde121cfadf00f', 4),
    ('k052109', '770c13-b.e3', 0x040000, 0x10000, 0x86fdd706, '334c2720fc35aa556c6c5850d32f9bc9a6800fba', 4),
    ('k052109', '770c13-d.e4', 0x040001, 0x10000, 0x7d7acb2d, '3797743edf99201de928246e22e65ad17afe62f8', 4),
    ('k052109', '770c12-b.e5', 0x040002, 0x10000, 0x5f221cc6, '9a7a9c7853a3b582c4034b773cef08aee5391d6e', 4),
    ('k052109', '770c12-d.e6', 0x040003, 0x10000, 0xf1edb2f4, '3e66cc711e25cbf6e6a747d43a9efec0710d5b7a', 4),
    ('k051960', '770c09-a.f8', 0x000000, 0x10000, 0x76690fb8, 'afe267a37b65d63d3765dc3b88d8a8262446f786', 4),
    ('k051960', '770c09-e.f9', 0x000001, 0x10000, 0x17b482c9, '3535197956f5bf5b564fec1ddbb3e3ea3bf1f7bd', 4),
    ('k051960', '770c08-a.f10', 0x000002, 0x10000, 0xefd29a56, '2a9f138d1242a35162a3f092b0343dff899e3b83', 4),
    ('k051960', '770c08-e.f11', 0x000003, 0x10000, 0x6d43afde, '03d16125e7d082df08cd5e52a6694a1ddb765e4f', 4),
    ('k051960', '770c09-b.e8', 0x040000, 0x10000, 0xcd1709d1, '5a835639eb2d75adcfd0103b0800dd74b2bf9503', 4),
    ('k051960', '770c09-f.e9', 0x040001, 0x10000, 0xcba4b47e, '6ecb6283de4aa5ef8441db62b19200397f7734b3', 4),
    ('k051960', '770c08-b.e10', 0x040002, 0x10000, 0xf3374014, '613c91e02fbf577668ea558c1893b845962368dd', 4),
    ('k051960', '770c08-f.e11', 0x040003, 0x10000, 0xf5ba59aa, 'b65ea2ec20c2e9fa2e0dfe4c38d3d4f0b7160a97', 4),
    ('k051960', '770c09-c.d8', 0x080000, 0x10000, 0xbfd080b8, '83e186e08f442167e66575305930fa93f838faa6', 4),
    ('k051960', '770c09-g.d9', 0x080001, 0x10000, 0x77d58ea0, '8647c6920032e010b71ba4bc966ef6e1fd0a58a8', 4),
    ('k051960', '770c08-c.d10', 0x080002, 0x10000, 0x28e7088f, '45c53a58bc6d2e70d5d20d5e6d58ec3e5bea3eeb', 4),
    ('k051960', '770c08-g.d11', 0x080003, 0x10000, 0x17da8f6d, 'ba1d33d44cd50ff5d5a15b23d1a6153bc7b09579', 4),
    ('k051960', '770c09-d.c8', 0x0c0000, 0x10000, 0x6f955600, '6f85adb633a670c8540b1e86d4bb6640829e74da', 4),
    ('k051960', '770c09-h.c9', 0x0c0001, 0x10000, 0x494a9090, 'decd4442c206d1cd8f7741f2499aa3264b247d06', 4),
    ('k051960', '770c08-d.c10', 0x0c0002, 0x10000, 0x91591777, '53f416a51f7075f070168bced7b6f925f54c7b84', 4),
    ('k051960', '770c08-h.c11', 0x0c0003, 0x10000, 0xd97d4b15, 'e3d7d7adeec8c8c808acb9f84641fd3a6bf249be', 4),
    ('k051316', '770c06.f4', 0x000000, 0x40000, 0xd0c592ee, 'c1be73dd259f2779d715659b177e47513776a0d4', 1),
    ('k051316', '770c07.h4', 0x040000, 0x40000, 0x0b399fb1, 'fbe26f9aa9a655d08bebcdd79719d35134ca4dd5', 1),
    ('proms', '63s241.j11', 0x000000, 0x00200, 0x9bdd719f, 'de98e562080a97714047a8ad17abc6662c188897', 1),
    ('k007232_1', '770c10-a.a7', 0x000000, 0x10000, 0xe45ec094, '540c56e1d778e6082db23aa3da64f6179b1f3635', 1),
    ('k007232_1', '770c10-b.a6', 0x010000, 0x10000, 0x349db7d3, '210da067038abeb021a77b3bf2664c9a49b3410a', 1),
    ('k007232_1', '770c10-c.a5', 0x020000, 0x10000, 0x71cb1f05, '57399806746b659f52114fb7bd4e11a7992a2c5d', 1),
    ('k007232_1', '770c10-d.a4', 0x030000, 0x10000, 0xe8ab1844, 'dc22c4d11d6396a051398ba9ec6380aa3f856e71', 1),
    ('k007232_2', '770c11-a.c6', 0x000000, 0x10000, 0x8cccd9e0, '73e50a896ed212462046b7bfa04aad5e266425ca', 1),
    ('k007232_2', '770c11-b.c5', 0x010000, 0x10000, 0x0af2fedd, '038189210a73f668a0d913ff2dfc4ffa2e6bd5f4', 1),
    ('k007232_2', '770c11-c.c4', 0x020000, 0x10000, 0x7471f24a, '04d7a69ddc01017a773485fa891711d94c8ad47c', 1),
    ('k007232_2', '770c11-d.c3', 0x030000, 0x10000, 0xa58be323, '0401ede130cf9a529469bfb3dbcc8aee68e53243', 1),
    ('k007232_2', '770c11-e.b7', 0x040000, 0x10000, 0xdd553541, '96f36cb7b696f465005c7e7f1e4373b98a337864', 1),
    ('k007232_2', '770c11-f.b6', 0x050000, 0x10000, 0x3f78bd0f, '1d445c2b6460d6aac6f2acf0d5a5d73c31ba52e0', 1),
    ('k007232_2', '770c11-g.b5', 0x060000, 0x10000, 0x078c51b2, '6ad7ae8cda62023a286f5b4ac393ea0d02d20aeb', 1),
    ('k007232_2', '770c11-h.b4', 0x070000, 0x10000, 0x7300c2e1, 'f9d23074701fb2127aed45d7cff91cc1cf8ce717', 1),
)
# The proms are a priority encoder MAME does not use; the board model does not either.
RUNTIME_REGIONS = ('maincpu', 'sub', 'audiocpu', 'k052109', 'k051960', 'k051316', 'k007232_1', 'k007232_2')
MAX_MEMBER_BYTES = 1 << 22

# Inputs: (port, mask, host action, player). Ports: 0 P1, 1 P2, 2 SYSTEM (ajax_machine.h). Host actions
# (runtime/host/ajax_host.h): B1-B3 = 0-2, Start 6, Coin 7, Up 8, Down 9, Left 10, Right 11. KONAMI8_B123_UNK.
INPUTS = tuple((port, mask, action, port + 1) for port in (0, 1) for mask, action in
               ((0x01, 10), (0x02, 11), (0x04, 8), (0x08, 9), (0x10, 0), (0x20, 1), (0x40, 2))) + (
    (2, 0x01, 7, 1), (2, 0x02, 7, 2), (2, 0x08, 6, 1), (2, 0x10, 6, 2))

_COIN = [(0x02, '4 Coins/1 Credit'), (0x05, '3 Coins/1 Credit'), (0x08, '2 Coins/1 Credit'), (0x04, '3 Coins/2 Credits'),
         (0x01, '4 Coins/3 Credits'), (0x0f, '1 Coin/1 Credit'), (0x03, '3 Coins/4 Credits'), (0x07, '2 Coins/3 Credits'),
         (0x0e, '1 Coin/2 Credits'), (0x06, '2 Coins/5 Credits'), (0x0d, '1 Coin/3 Credits'), (0x0c, '1 Coin/4 Credits'),
         (0x0b, '1 Coin/5 Credits'), (0x0a, '1 Coin/6 Credits'), (0x09, '1 Coin/7 Credits')]
# DIP switches: (bank 0-2 = DSW1-DSW3, mask, factory value, name, [(value, label)]), MAME's order and wording.
DIPS = (
    (0, 0x0f, 0x0f, 'Coin A', _COIN + [(0x00, 'Free Play')]),
    (0, 0xf0, 0xf0, 'Coin B', [(v << 4, label) for v, label in _COIN] + [(0x00, 'No Coin B')]),
    (1, 0x03, 0x02, 'Lives', [(0x03, '2'), (0x02, '3'), (0x01, '5'), (0x00, '7')]),
    (1, 0x04, 0x00, 'Cabinet', [(0x00, 'Upright'), (0x04, 'Cocktail')]),
    (1, 0x18, 0x18, 'Bonus Life', [(0x18, '30000 150000'), (0x10, '50000 200000'), (0x08, '30000'), (0x00, '50000')]),
    (1, 0x60, 0x40, 'Difficulty', [(0x60, 'Easy'), (0x40, 'Normal'), (0x20, 'Difficult'), (0x00, 'Very Difficult')]),
    (1, 0x80, 0x00, 'Demo Sounds', [(0x80, 'Off'), (0x00, 'On')]),
    (2, 0x01, 0x01, 'Flip Screen', [(0x01, 'Off'), (0x00, 'On')]),
    (2, 0x02, 0x02, 'Upright Controls', [(0x02, 'Single'), (0x00, 'Dual')]),
    (2, 0x04, 0x04, 'Service Mode', [(0x04, 'Off'), (0x00, 'On')]),
    (2, 0x08, 0x08, 'Control in 3D Stages', [(0x08, 'Normal'), (0x00, 'Inverted')]),
)
# Unused DIP bits read high (IP_ACTIVE_LOW), so a bank's factory value starts from 0xff with its switches applied.
FACTORY = tuple((0xff & ~sum(mask for b, mask, *_ in DIPS if b == bank)) | sum(v for b, _, v, *_ in DIPS if b == bank)
                for bank in range(3))


@dataclass(frozen=True)
class AjaxSet:
    path: Path
    set_name: str
    title: str
    members: dict          # ROM file name -> ZIP member name
    sha256: str            # over every ROM in catalogue order: the identity of this romset


def read_set(path: Path) -> AjaxSet:
    """Match every ROM by CRC32 + size, check its SHA-1, and return the set; a missing or wrong file is an error."""
    path = Path(path)
    if not path.is_file():
        raise ConversionError(f'No such file: {path}')
    with ZipFile(path) as archive:
        infos = {(info.CRC, info.file_size): info.filename for info in archive.infolist() if not info.is_dir()}
        members, digest, missing = {}, hashlib.sha256(), []
        for region, name, offset, size, crc, sha1, stride in ROMS:
            member = infos.get((crc, size))
            if member is None:
                missing.append(name)
                continue
            data = archive.read(member)
            if len(data) > MAX_MEMBER_BYTES or hashlib.sha1(data).hexdigest() != sha1:
                raise ConversionError(f'{name} in {path.name} does not match the ajax set (SHA-1).')
            members[name] = member
            digest.update(data)
    if missing:
        raise ConversionError(f'{path.name} is not a complete ajax set; missing: {", ".join(missing)}')
    return AjaxSet(path, SET, TITLE, members, digest.hexdigest())


def regions(game_set: AjaxSet) -> dict[str, bytes]:
    """MAME's regions, assembled (ROM_LOAD and ROM_LOAD32_BYTE), with each ROM re-checked against its CRC."""
    out = {name: bytearray(size) for name, size in REGIONS.items()}
    with ZipFile(game_set.path) as archive:
        for region, name, offset, size, crc, sha1, stride in ROMS:
            data = archive.read(game_set.members[name])
            if zlib.crc32(data) != crc:
                raise ConversionError(f'{name} changed after it was identified.')
            if stride == 1:
                out[region][offset:offset + size] = data
            else:
                out[region][offset:offset + size * stride:stride] = data
    return {name: bytes(data) for name, data in out.items()}


def descriptor() -> str:
    """board.txt, read by ajax_board_parse (runtime/ajax_machine.c)."""
    return (f'set {SET}\nmain_clock 3000000\nsub_clock 3000000\nz80_clock 3579545\nrotation {ROTATION}\n')


def write_board(directory: Path, game_set: AjaxSet) -> dict[str, bytes]:
    directory.mkdir(parents=True, exist_ok=True)
    data = regions(game_set)
    for name in RUNTIME_REGIONS:
        target = directory / (name + '.bin')
        if not target.is_file() or target.read_bytes() != data[name]:
            target.write_bytes(data[name])
    (directory / 'board.txt').write_text(descriptor(), encoding='ascii', newline='\n')
    return data
