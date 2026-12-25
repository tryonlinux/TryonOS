#!/usr/bin/env python3
"""Mine seeded worlds, editing, save/load and movement through real QEMU input.
Run after make. Uses a disposable disk image, never build/usb.img.
Set OVMF to the UEFI firmware path if it isn't in the usual Linux/Homebrew location.
"""
import json
import os
import pathlib
import re
import shutil
import socket
import struct
import subprocess
import tempfile
import time

import fat_disk

ROOT = pathlib.Path(__file__).resolve().parent.parent
NX, NY, NZ = 256, 64, 256
HEAD = 96 + 128 + 32 * 20 + 4 + 32 * 132  # numbers, bag, animals, how many, storage boxes; then packed blocks
# Offsets into a save as read() returns it: no date played, and the blocks unpacked after the camera.
GRID_END = 32 + NX * NY * NZ
HOME = GRID_END + 4 + 16 + 20 + 8  # after the seed, survival state, gear and starting place
BAG = HOME + 12
CRATES = BAG + 128 + 32 * 20 + 4
SAVE_END = GRID_END + HEAD - 36
OLD_DATE = (((2020 * 16 + 1) * 32 + 1) * 32) * 64  # 1 January 2020, so the list puts it last


def pack(blocks):
    """Runs of one kind: the kind, with its top bit set if a length follows, seven bits a byte, low first."""
    out = bytearray()
    for run in re.finditer(rb'(?s)(.)\1*', blocks):
        n = run.end() - run.start()
        out.append(run[1][0] | (128 if n > 1 else 0))
        n = n if n > 1 else 0
        while n:
            out.append(n & 127 | (128 if n > 127 else 0))
            n >>= 7
    return bytes(out)


def unpack(data):
    out, at = [], 0
    while at < len(data):
        kind, n = data[at], 1
        at += 1
        if kind & 128:
            n = shift = 0
            while True:
                n |= (data[at] & 127) << shift
                shift += 7
                at += 1
                if not data[at - 1] & 128:
                    break
        out.append(bytes([kind & 127]) * n)
    return b''.join(out)


def read(path):
    """A saved world without its date, which changes with every save."""
    data = path.read_bytes() if path.exists() else b''
    return data[:32] + unpack(data[HEAD:]) + data[36:HEAD] if len(data) > HEAD else b''


def world(blocks, x, y, z, yaw, pitch, selected, survival=(0, 0, 10, 10), gear=(10, 0, 0, 0, 0),
          carried=(0,) * 64, animals=()):
    return (struct.pack('<4sI5f2I', b'MINE', 3, x, y, z, yaw, pitch, selected, OLD_DATE) +
            struct.pack('<15I64H', 1, *survival, *gear, 20, 10, 0, 0, 0, *carried) +
            b''.join(struct.pack('<4fI', *a) for a in animals) + bytes((32 - len(animals)) * 20) +
            struct.pack('<I', len(animals)) + bytes(32 * 132) + pack(blocks))


def bag(data, material):
    return struct.unpack_from('<H', data, BAG + material * 2)[0]


def state(data):
    """survival, pickaxe tier, health, food"""
    return struct.unpack_from('<4I', data, GRID_END + 4)


def gear(data):
    """most hearts, whether visitors come, weapon, coat, chests found"""
    return struct.unpack_from('<5I', data, GRID_END + 20)


def mirror():
    """Brings the files on the host up to date with the machine that is running, if one is."""


def wait_for(fn, description, timeout=35):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        mirror()
        result = fn()
        if result:
            return result
        time.sleep(.1)
    raise AssertionError('Timed out: ' + description)


def main():
    firmware = os.environ.get('OVMF')
    if not firmware:
        firmware = next((p for p in ['/usr/share/OVMF/OVMF_CODE_4M.fd', '/usr/share/OVMF/OVMF_CODE.fd']
                         if pathlib.Path(p).exists()), None)
    if not firmware:
        prefix = subprocess.check_output(['brew', '--prefix', 'qemu'], text=True).strip()
        firmware = prefix + '/share/qemu/edk2-x86_64-code.fd'
    work = pathlib.Path(tempfile.mkdtemp(prefix='mine-', dir=ROOT / 'build'))
    disk = work / 'disk'
    (disk / 'EFI/BOOT').mkdir(parents=True)
    (disk / 'bin/games').mkdir(parents=True)
    (disk / 'home').mkdir()
    (disk / 'home/.screen').write_text('game=640x480\n')
    for src, dst in [('EFI/BOOT/BOOTX64.EFI', 'EFI/BOOT/BOOTX64.EFI'),
                     ('bin/games/mine.efi', 'bin/games/mine.efi'), ('bin/date.efi', 'bin/date.efi'),
                     ('bin/ls.efi', 'bin/ls.efi')]:
        shutil.copy(ROOT / 'build' / src, disk / dst)
    folder = disk / 'home/mine'
    saved = folder / 'garden-1'
    qmp_path = work / 'qmp.sock'
    log = work / 'serial.log'

    running = False  # q leaves a world for the title, and only a second one ends the program

    def read_save():
        return read(saved)

    def start(keys):
        nonlocal running
        if not running:
            keys(*'mine', 'ret')
            time.sleep(4)  # it makes a world to show behind the title
        running = True

    def load(keys):
        """Open the first world listed: the last one played."""
        start(keys)
        keys('l', 'ret')
        time.sleep(1.5)  # lighting a whole world takes the emulator a moment

    def boot(check):
        global mirror
        nonlocal running
        running = False
        image = work / 'disk.img'
        fat_disk.make(image, disk)
        if qmp_path.exists():
            qmp_path.unlink()
        p = subprocess.Popen([
            'qemu-system-x86_64', '-m', '256M', '-accel', 'tcg,thread=multi', '-cpu', 'max',
            '-net', 'none', '-display', 'none', '-monitor', 'none', '-serial', 'file:' + str(log),
            '-qmp', 'unix:' + str(qmp_path) + ',server=on,wait=off',
            '-drive', 'if=pflash,format=raw,readonly=on,file=' + firmware,
            '-drive', 'format=raw,file=' + str(image)], stdout=subprocess.DEVNULL)
        mirror = lambda: fat_disk.extract(image, 'home', disk / 'home')
        sock = None
        try:
            wait_for(qmp_path.exists, 'QMP socket')
            sock = socket.socket(socket.AF_UNIX)
            sock.settimeout(10)
            sock.connect(str(qmp_path))
            stream = sock.makefile('rwb', buffering=0)
            json.loads(stream.readline())

            def qmp(name, args=None):
                stream.write((json.dumps({'execute': name, 'arguments': args or {}}) + '\n').encode())
                while True:
                    r = json.loads(stream.readline())
                    if 'error' in r:
                        raise RuntimeError(r)
                    if 'return' in r:
                        return r['return']

            def keys(*codes):
                for code in codes:
                    qmp('human-monitor-command', {'command-line': 'sendkey ' + code + ' 80'})
                    time.sleep(.16)
                    # Let the world reach the disk before looking at it or starting another program.
                    if code == 'q':
                        time.sleep(1.5)  # graphics-mode change and firmware keyboard handoff
                    elif code == 'f5':
                        time.sleep(.5)
                mirror()

            qmp('qmp_capabilities')
            wait_for(lambda: log.exists() and b'BdsDxe: starting' in log.read_bytes(), 'firmware boot')
            time.sleep(2)
            try:
                check(keys, qmp)
            except Exception:
                qmp('screendump', {'filename': str(work / 'failure.ppm')})
                print('Failure screenshot and disk:', work, flush=True)
                raise
        finally:
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
            if sock:
                sock.close()
            mirror()
            mirror = lambda: None

    def play(keys, qmp):
        load(keys)
        time.sleep(1)
        keys('ret', '5', 'f5')
        before = wait_for(read_save, 'initial garden save')[32:GRID_END]
        # Picker navigation wraps both axes; Escape cancels without quitting or editing.
        keys('i', 'up', 'up', 'up', 'up', 'up', 'right', 'left', 'left', 'ret', 'f5')
        assert struct.unpack_from('<I', read_save(), 28)[0] == 25, 'picker did not select carved wood'
        picker_before = read_save()
        keys('i', 'down', 'w', 'x', 'e', 'esc', 'f5')
        assert read_save() == picker_before, 'cancelled picker moved, edited or changed selection'
        keys('e', '1', 'p', 'f5')
        assert struct.unpack_from('<I', read_save(), 28)[0] == 25, 'P did not match the placed carved wood'
        keys('x', 'i', 'down', 'down', 'down', 'down', 'down', 'right', 'spc', 'f5')
        assert read_save()[32:GRID_END] == before, 'matching or picker confirmation changed blocks'
        assert struct.unpack_from('<I', read_save(), 28)[0] == 5, 'picker Space confirmation failed'
        map_before = read_save()
        keys('v', 'w', 'up', 'x', 'e', '1', 'b', 'spc', 'q', 'esc', 'f5')
        assert read_save() == map_before, 'map controls moved, edited, selected blocks or quit'
        keys('v', 'v', 'v', 'ret', 'f5')
        assert read_save() == map_before, 'closing the map changed the garden'
        keys('z', 'f5')
        assert read_save() == map_before, 'zoom changed the saved garden or camera direction'
        for _ in range(2):  # to night, then back to morning
            keys('n', 'f5')
            assert read_save() == map_before, 'changing the time of day changed the saved garden'
        keys(*['b'] * 11, 'f5')
        assert struct.unpack_from('<I', read_save(), 28)[0] == 5, 'material rows did not wrap to the original slot'
        for page in range(5):
            for slot in range(1, 6):
                material = page * 5 + slot
                keys(str(slot), 'e', 'f5')
                placed = wait_for(lambda: (s := read_save()[32:GRID_END]) != before and s,
                                  f'placing material {material} changes the garden')
                differences = [(a, b) for a, b in zip(before, placed) if a != b]
                assert len(differences) == 1 and differences[0] == (0, material), (
                    'selected material did not place exactly one correct block', material, differences)
                keys('x', 'f5')
                wait_for(lambda: read_save()[32:GRID_END] == before, f'removing material {material} restores the garden')
            if page < 4:
                keys('b')
        keys('z')
        keys('e', 'q')
        wait_for(lambda: read_save()[32:GRID_END] == placed, 'quit saves the edited garden')
        time.sleep(1)
        load(keys)
        time.sleep(2)
        keys('ret', 'x', 'f5')
        wait_for(lambda: read_save()[32:GRID_END] == before, 'loaded material 25 can be removed again')
        assert struct.unpack_from('<I', read_save(), 28)[0] == 25, 'new selected material did not reload'
        keys('e', 'q')
        wait_for(lambda: read_save()[32:GRID_END] == placed, 'reloaded garden saves on quit')
        time.sleep(1)
        keys('q', 'd', 'a', 't', 'e', 'spc', 'shift-dot', 'spc', 'o', 'k', 'dot', 't', 'x', 't', 'ret')
        ok = disk / 'home/ok.txt'
        wait_for(lambda: ok.exists() and ok.read_text().strip(), 'the firmware keyboard runs date after quitting')

    # Editing tests use known geometry rather than depending on a generated seed.
    blocks = bytearray(NY * NZ * NX)
    blocks[(6 * NZ + 10) * NX + 20] = 2
    blocks[(8 * NZ + 14) * NX + 20] = 2
    generated = {}
    for seed in (42, 314, 42, 0, 2147483647):  # the first also makes the folder
        path = folder / f'garden-{seed}'
        for old in folder.glob('*'):
            old.unlink()  # force generation again, not merely loading the same file

        def seeded(keys, qmp):
            start(keys)
            keys('n', *str(seed), 'ret')
            time.sleep(4)
            keys('q')
            data = wait_for(lambda: read(path), 'seeded garden save')
            assert len(data) == SAVE_END and data[:8] == b'MINE\3\0\0\0'
            assert struct.unpack_from('<I', data, GRID_END)[0] == seed, 'seed was not persisted'
            assert path.read_bytes()[32:36] != bytes(4), 'the date played was not saved'
            for material in (8, 9, 31, 32, 33, 34, 39, 49, 50, 54, 55, 66):
                assert material in data[32:GRID_END], (
                    'new world lacks sand, snow, an ore, cave plant, water, wild food, cactus or treasure', seed, material)
            if seed in generated:
                assert data == generated[seed], 'same seed did not generate the same world'
            generated[seed] = data
            load(keys)
            time.sleep(1)
            keys('q')
            assert read(path) == data, 'seeded garden did not reload unchanged'

        boot(seeded)
    assert generated[42][32:GRID_END] != generated[314][32:GRID_END], 'different seeds made identical terrain'

    for old in folder.glob('*'):
        old.unlink()
    saved.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, 0, 3))
    original = read_save()

    def menus(keys, qmp):
        def worlds():
            return {path.name: read(path) for path in folder.glob('*')}

        start(keys)
        previous = worlds()
        for _ in range(2):
            keys('n', 'ret')  # no seed: one is picked
            time.sleep(4)
            keys('q')
            current = worlds()
            created = current.keys() - previous.keys()
            assert len(created) == 1, 'an empty seed did not make one new world'
            name = created.pop()
            assert name == f"garden-{struct.unpack_from('<I', current[name], GRID_END)[0]}", 'a world is not named after its seed'
            assert previous.items() <= current.items(), 'a new world changed another'
            previous = current
        # An eleventh digit and anything past 2147483647 are not taken; Backspace removes one.
        keys('n', *'2147483648', '7', '1', 'minus', 'backspace', '6', 'ret')
        time.sleep(4)
        keys('q')
        assert worlds().keys() - previous.keys() == {'garden-2147483646'}, 'seed typing took the wrong number'
        # A seed that has a world stays on the page. The same seed in the other mode is another world.
        previous = worlds()
        keys('n', '1', 'ret')
        time.sleep(1)
        assert worlds() == previous, 'making a world twice replaced it'
        keys('down', 'ret')
        time.sleep(4)
        keys('q')
        assert worlds().keys() - previous.keys() == {'survival-1'}, 'survival did not get its own world'
        assert read_save() == original
        # The oldest world is last. Only Y deletes it.
        previous = worlds()
        keys('l', 'up', 'x', 'n', 'x', 'ret')
        time.sleep(1)
        assert worlds() == previous, 'a world was deleted without a Y'
        keys('x', 'y')
        time.sleep(1)
        keys('esc')
        del previous['garden-1']
        assert worlds() == previous, 'deleting took the wrong world, or changed another'
        keys('q')

    boot(menus)
    for old in folder.glob('*'):
        old.unlink()
    saved.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, 0, 3))
    boot(play)

    # The sixth material page holds cutout plants and a real half-height slab.
    # Aim through the common stem, not through a transparent corner of the plant.
    blocks = bytearray(NY * NZ * NX)
    for z in range(9, 18):
        for x in range(18, 24):
            blocks[(6 * NZ + z) * NX + x] = 2
    target = (8 * NZ + 14) * NX + 20
    placed_at = target - NX
    blocks[target] = 2
    saved.write_bytes(world(blocks, 20.46875, 8.401, 10.5, 0, 0, 1))

    def shapes(keys, qmp):
        load(keys)
        time.sleep(1)
        keys('ret', 'b', 'b', 'b', 'b', 'b')
        for slot in range(1, 11):  # then the seventh page: ores, glowcap and glass
            if slot == 6:
                keys('b')
            keys(str((slot - 1) % 5 + 1), 'e', 'f5')
            expected = bytearray(blocks)
            expected[placed_at] = 25 + slot
            wait_for(lambda: read_save()[32:GRID_END] == expected, f'placing shape {slot}')
            keys('p', 'q')
            assert struct.unpack_from('<I', read_save(), 28)[0] == 25 + slot, 'matching a shape failed'
            load(keys)
            time.sleep(1)
            keys('ret', 'x', 'f5')
            wait_for(lambda: read_save()[32:GRID_END] == blocks, f'mining reloaded shape {slot}')
        keys('q')

    boot(shapes)

    # These coordinates exceed every axis of the last, smaller world.
    blocks = bytearray(NY * NZ * NX)
    blocks[(59 * NZ + 240) * NX + 250] = 2
    target = (61 * NZ + 244) * NX + 250
    blocks[target] = 19
    saved.write_bytes(world(blocks, 250.5, 61.401, 240.5, 0, 0, 30))

    def far_build(keys, qmp):
        load(keys)
        time.sleep(1)
        keys('ret', 'e', 'q')
        expected = bytearray(blocks)
        expected[target - NX] = 30
        wait_for(lambda: read_save()[32:GRID_END] == expected, 'building in expanded sky')
        load(keys)
        time.sleep(1)
        keys('ret', 'x', 'q')
        assert read_save()[32:GRID_END] == blocks, 'expanded coordinates or slab did not reload'

    boot(far_build)

    # Functional lantern links use existing materials and never edit the garden.
    # An unsafe nearer link and an ordinary lantern must not become destinations.
    for mode in ('linked', 'alone', 'blocked', 'ordinary'):
        blocks = bytearray(NY * NZ * NX)
        for z in range(9, 17):
            for x in range(17, 24):
                blocks[(6 * NZ + z) * NX + x] = 2
        blocks[(7 * NZ + 13) * NX + 20] = 2 if mode == 'ordinary' else 16
        blocks[(8 * NZ + 13) * NX + 20] = 5
        if mode != 'alone':
            blocks[(8 * NZ + 40) * NX + 50] = 2
            blocks[(9 * NZ + 40) * NX + 50] = 5  # wrong pedestal
            blocks[(9 * NZ + 50) * NX + 60] = 16
            blocks[(10 * NZ + 50) * NX + 60] = 5
            for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                for y in range(7, 14):
                    blocks[(y * NZ + 50 + dz) * NX + 60 + dx] = 2
        if mode in ('linked', 'ordinary'):
            blocks[(11 * NZ + 70) * NX + 80] = 16
            blocks[(12 * NZ + 70) * NX + 80] = 5
            blocks[(10 * NZ + 70) * NX + 81] = 30  # only safe perch is a slab
        saved.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, 0, 3))

        def lanterns(keys, qmp):
            def position():
                keys('f5')
                data = read_save()
                assert data[32:GRID_END] == blocks, 'lantern travel changed a block'
                assert struct.unpack_from('<I', data, 28)[0] == 3, 'travel changed the selected material'
                return struct.unpack_from('<5f', data, 8)

            load(keys)
            time.sleep(1)
            keys('ret')
            start = position()
            keys('i', 't', 'esc', 'v', 't', 'esc')
            assert position() == start, 'travel worked inside a paused menu'
            keys('t')
            dest = position()
            if mode != 'linked':
                assert dest == start, ('invalid lantern network moved the player', mode, dest)
            else:
                assert abs(dest[0] - 81.5) < .001 and abs(dest[1] - 11.9) < .02 and abs(dest[2] - 70.5) < .001, (
                    'did not skip unsafe links and arrive on the safe slab', dest)
                keys('v', 'esc', 'q')
                load(keys)
                time.sleep(1)
                keys('ret', 't')
                returned = position()
                assert abs(returned[0] - 21.5) < .001 and abs(returned[1] - 8.4) < .02 and abs(returned[2] - 13.5) < .001, (
                    'lantern links did not reload or wrap to the first outpost', returned)
            keys('q')

        boot(lanterns)

    # The permanent shell lives outside the save grid. All four sides and the
    # bottom resist mining/matching but can support ordinary player-built blocks.
    for side, x, z, yaw, pitch, bx, by, bz in (
            ('west', 2.5, 10.5, -1.5707963, 0, 0, 8, 10),
            ('east', 253.5, 10.5, 1.5707963, 0, 255, 8, 10),
            ('north', 10.5, 2.5, 3.1415926, 0, 10, 8, 0),
            ('south', 10.5, 253.5, 0, 0, 10, 8, 255),
            ('floor', 10.5, 10.5, 0, -1.2, 10, 0, 11)):
        blocks = bytearray(NY * NZ * NX)
        if side != 'floor':
            blocks[6 * NZ * NX:7 * NZ * NX] = bytes([2]) * (NZ * NX)
        saved.write_bytes(world(blocks, x, 8.401, z, yaw, pitch, 3))

        def bedrock(keys, qmp):
            def snapshot():
                keys('f5')
                return struct.unpack_from('<5f', read_save(), 8)

            load(keys)
            time.sleep(1)
            keys('ret')
            if side == 'floor':
                wait_for(lambda: abs(snapshot()[1] - 1.4) < .02, 'fall lands on bedrock instead of respawning', timeout=8)
            keys('x', 'p', 'f5')
            assert read_save()[32:GRID_END] == blocks, ('bedrock mining changed the saved grid', side)
            assert struct.unpack_from('<I', read_save(), 28)[0] == 3, 'bedrock entered the material picker'
            keys('e', 'f5')
            expected = bytearray(blocks)
            expected[(by * NZ + bz) * NX + bx] = 3
            wait_for(lambda: read_save()[32:GRID_END] == expected, f'building against {side} bedrock')
            keys('x', 'f5')
            wait_for(lambda: read_save()[32:GRID_END] == blocks, f'removing a build beside {side} bedrock')
            if side != 'floor':
                qmp('input-send-event', {'events': [{'type': 'key', 'data': {
                    'down': True, 'key': {'type': 'qcode', 'data': 'w'}}}]})
                time.sleep(1.5)
                qmp('input-send-event', {'events': [{'type': 'key', 'data': {
                    'down': False, 'key': {'type': 'qcode', 'data': 'w'}}}]})
                pos = snapshot()
                coordinate = pos[0] if side in ('west', 'east') else pos[2]
                edge = 256 - .22 if side in ('east', 'south') else .22
                assert abs(coordinate - edge) < .05, ('player crossed or failed to reach the side boundary', side, pos)
            keys('q')
            assert read_save()[32:GRID_END] == blocks, 'boundary blocks were serialized into the garden'

        boot(bedrock)

    # Standing on a two-block ledge, with a lower landing beyond it.
    # Independent geometry makes the expected eye heights 8 + 1.4 and 6 + 1.4.
    blocks = bytearray(NY * NZ * NX)
    for z in range(10, 30):
        for x in range(10, 30):
            blocks[(5 * NZ + z) * NX + x] = 2
            if z < 17:
                for y in (6, 7):
                    blocks[(y * NZ + z) * NX + x] = 2
    saved.write_bytes(world(blocks, 20.5, 9.401, 15.5, 0, -.7, 3))

    def walking(keys, qmp):
        def held(code, down):
            qmp('input-send-event', {'events': [{'type': 'key', 'data': {
                'down': down, 'key': {'type': 'qcode', 'data': code}}}]})

        def snapshot():
            keys('f5')
            data = read_save()
            assert data[32:GRID_END] == blocks, 'walking changed blocks'
            return struct.unpack_from('<5f', data, 8)

        load(keys)
        time.sleep(1)
        keys('ret')
        time.sleep(1)
        baseline = snapshot()
        assert abs(baseline[1] - 9.4) < .02, ('player did not stand on the ledge', baseline)
        hold = 1.4  # a shorter one spans so few frames that a slow one upsets the comparison
        held('a', True)
        time.sleep(hold)
        held('a', False)
        walked = snapshot()
        walk_distance = baseline[0] - walked[0]
        held('shift', True)
        held('d', True)
        time.sleep(hold)
        held('d', False)
        held('shift', False)
        sprinted = snapshot()
        sprint_distance = sprinted[0] - walked[0]
        assert walk_distance > 1 and 1.35 < sprint_distance / walk_distance < 2.25, (
            'Shift did not increase movement speed', walk_distance, sprint_distance)
        # Right Shift must also work, including uppercase movement input.
        held('shift_r', True)
        held('a', True)
        time.sleep(hold)
        held('a', False)
        right_sprint = snapshot()
        assert 1.35 < (sprinted[0] - right_sprint[0]) / walk_distance < 2.25, 'Right Shift did not sprint'
        held('spc', True)
        try:
            wait_for(lambda: snapshot()[1] > baseline[1] + .2, 'Space jumps above the ledge', timeout=3)
            time.sleep(1.5)
            assert abs(snapshot()[1] - baseline[1]) < .02, 'holding Space flew or repeatedly jumped'
        finally:
            held('spc', False)
            held('shift_r', False)
        held('ctrl', True)
        held('w', True)
        time.sleep(2)
        held('w', False)
        edge = snapshot()
        assert 16.9 < edge[2] < 17.22 and abs(edge[1] - 9.4) < .02, ('sneak walked off the ledge', edge)
        held('ctrl_r', True)
        held('ctrl', False)
        held('w', True)
        time.sleep(.5)
        held('w', False)
        assert abs(snapshot()[2] - edge[2]) < .03, 'Right Ctrl did not guard the ledge'
        held('ctrl_r', False)
        held('w', True)
        try:
            wait_for(lambda: snapshot()[2] > 18, 'walking off the ledge', timeout=5)
        finally:
            held('w', False)
        time.sleep(1)
        landed = snapshot()
        assert abs(landed[1] - 7.4) < .02, ('did not fall onto the lower floor', landed)
        keys('q')

    boot(walking)

    # Alternating slabs and full blocks form four genuine half-height steps.
    # A one-block rise still needs a jump; a low roof prevents automatic climbing.
    for mode in ('walk', 'sneak', 'roof'):
        blocks = bytearray(NY * NZ * NX)
        for z in range(9, 20):
            for x in range(18, 23):
                blocks[(6 * NZ + z) * NX + x] = 2
                for y in range(7, 10):
                    if z >= 12 + (y - 7) * 2:
                        blocks[(y * NZ + z) * NX + x] = 30 if z == 12 + (y - 7) * 2 and y < 9 else 2
                if mode == 'roof' and z == 12:
                    blocks[(9 * NZ + z) * NX + x] = 2
        saved.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, -.2, 3))

        def stairs(keys, qmp):
            def held(code, down):
                qmp('input-send-event', {'events': [{'type': 'key', 'data': {
                    'down': down, 'key': {'type': 'qcode', 'data': code}}}]})

            def position():
                keys('f5')
                data = read_save()
                assert data[32:GRID_END] == blocks, 'walking stairs changed the garden'
                return struct.unpack_from('<3f', data, 8)

            load(keys)
            time.sleep(1)
            keys('ret')
            if mode == 'sneak':
                held('ctrl', True)
            held('w', True)
            wait_for(lambda: position()[2] > (11.7 if mode == 'roof' else 15.7), 'reaching the stair barrier', timeout=12)
            held('w', False)
            held('ctrl', False)
            x, y, z = position()
            if mode == 'roof':
                assert 11.7 < z < 11.8 and abs(y - 8.4) < .02, ('climbed into a low roof', x, y, z)
            else:
                assert 15.7 < z < 15.8 and abs(y - 10.4) < .02, ('failed to walk half steps or climbed a full block', mode, x, y, z)
                held('w', True)
                keys('spc')
                wait_for(lambda: position()[2] > 16.5, 'jump crosses the full-height step', timeout=6)
                held('w', False)
                time.sleep(1)
                _, y, z = position()
                assert z > 16.3 and abs(y - 11.4) < .02, ('jump did not clear the full-height step', mode, y, z)
            keys('q')

        boot(stairs)

    # Each recipe is exercised through the public controls, with its ingredients in
    # alternating order. A diagonal match and an incorrect recipe must change nothing.
    # Of the last two pages: two of the same block, a door (only put in your hand), and the last.
    for index, (a, b, result) in [*enumerate([
            (3, 2, 25), (4, 8, 10), (16, 19, 5), (8, 9, 21), (2, 7, 1),
            (2, 8, 15), (16, 17, 18), (9, 4, 23), (3, 7, 24), (19, 4, 22),
            (31, 3, 16), (32, 3, 17), (33, 2, 19), (8, 3, 35), (28, 19, 34)]),
            (15, (2, 2, 30)), (20, (3, 25, 36)), (29, (49, 55, 53))]:
        blocks = bytearray(NY * NZ * NX)
        for z in range(9, 17):
            for x in range(17, 24):
                blocks[(6 * NZ + z) * NX + x] = 14
        target = (8 * NZ + 13) * NX + 20
        partner = target + 1
        blocks[target] = b if index % 2 else a
        blocks[partner] = a if index % 2 else b
        blocks[target + NX - 1] = blocks[partner]  # diagonal decoy, never consumed
        saved.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, 0, 3))

        def crafting(keys, qmp):
            load(keys)
            time.sleep(1)
            keys('ret', 'c', 'w', 'x', 'e', str((index + 1) % 5 + 1), 'esc', 'f5')
            assert read_save()[32:GRID_END] == blocks, 'failed recipe or workshop controls changed blocks'
            assert abs(struct.unpack_from('<f', read_save(), 16)[0] - 10.5) < .001, 'workshop did not pause walking'
            keys('c')
            if index < 6:
                keys('up', 'down')  # wrap from the first recipe to the last and back
                for _ in range(index):
                    keys('down')
                keys('ret')
            elif index == 29:
                keys('up', 'ret')  # the last recipe is on the sixth page
            else:
                keys(*['b'] * (index // 5 + 6), str(index % 5 + 1))  # once around every page first
            keys('f5')
            expected = bytearray(blocks)
            expected[target] = 0 if result == 36 else result
            expected[partner] = 0
            wait_for(lambda: read_save()[32:GRID_END] == expected, f'crafting recipe {index + 1}')
            assert struct.unpack_from('<I', read_save(), 28)[0] == result, 'crafted result not selected'
            keys('c')
            for _ in range(index // 5):
                keys('b')
            keys(str(index % 5 + 1), 'esc', 'f5')
            assert read_save()[32:GRID_END] == expected, 'crafting without its ingredients changed blocks'
            keys('q')

        boot(crafting)

    # A matching ingredient touching only at a corner is not a valid pair.
    blocks[partner] = 0
    saved.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, 0, 3))

    def diagonal(keys, qmp):
        load(keys)
        time.sleep(1)
        keys('ret', 'c', 'b', 'b', '5', 'esc', 'q')
        assert read_save()[32:GRID_END] == blocks, 'diagonal ingredient was incorrectly consumed'

    boot(diagonal)

    # Zoom magnifies the view without increasing the seven-block editing reach.
    blocks = bytearray(NY * NZ * NX)
    blocks[(6 * NZ + 10) * NX + 20] = 2
    near = (8 * NZ + 13) * NX + 20
    far = (8 * NZ + 20) * NX + 20
    blocks[near], blocks[far] = 16, 19
    saved.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, 0, 3))

    def zoom_reach(keys, qmp):
        load(keys)
        time.sleep(1)
        keys('ret', 'z', 'x', 'x', 'e', 'f5')
        expected = bytearray(blocks)
        expected[near] = 0
        wait_for(lambda: read_save()[32:GRID_END] == expected, 'zoom mines the aimed block without extending editing reach')
        keys('z', 'f5')
        assert read_save()[32:GRID_END] == expected, 'leaving zoom changed blocks'
        keys('q')

    boot(zoom_reach)

    # The eighth page: doors, ladders, fences, water and wool, through a block's side.
    blocks = bytearray(NY * NZ * NX)
    for z in range(6, 22):
        for x in range(12, 30):
            blocks[(6 * NZ + z) * NX + x] = 14
    wall = (8 * NZ + 14) * NX + 20
    blocks[wall] = 10
    cell, above = wall - NX, wall - NX + NZ * NX
    saved.write_bytes(world(blocks, 20.15, 8.401, 10.5, 0, 0, 1))

    def pieces(keys, qmp):
        def becomes(changes, description):
            expected = bytearray(blocks)
            for at, material in changes.items():
                expected[at] = material

            def saved_blocks():
                keys('f5')
                return read_save()[32:GRID_END] == expected
            wait_for(saved_blocks, description)

        load(keys)
        time.sleep(1)
        keys('ret', *['b'] * 7, 'e')
        becomes({cell: 36, above: 36}, 'a door fills two cells')
        keys('f')
        becomes({cell: 57, above: 57}, 'F opens both halves')
        keys('f')
        becomes({cell: 36, above: 36}, 'F shuts both halves')
        keys('x')
        becomes({}, 'mining a door takes both halves')
        keys('2', 'e')
        becomes({cell: 58}, 'a ladder hangs on the block behind it')
        keys('x', '5', 'e')
        becomes({cell: 40}, 'wool')
        keys('x', '4', 'e')
        # Placed in mid air it runs one cell, falls to the floor, and spreads from there.
        floor = cell - NZ * NX + 32

        def spread():
            keys('f5')
            data = read_save()
            return data[cell + 32 - NX] == 64 and data[floor] == 65 and data[floor - 2 * NX] == 64 and data[floor - 5 * NX] == 61
        wait_for(spread, 'water spreads and falls')
        keys('x')
        becomes({}, 'scooping up a spring dries up everything it fed')
        keys('3', 'e')
        becomes({cell: 38}, 'a fence')
        keys('q')

    boot(pieces)

    # Survival: eat, strike stone four times, craft a pickaxe that needs only three.
    blocks[wall] = 2
    blocks[wall + NX] = 2
    carried = [0] * 64
    carried[2], carried[3], carried[28] = 5, 5, 2
    saved.unlink()
    saved_as = folder / 'survival-1'

    def survival_save(pitch):
        return world(blocks, 20.5, 8.401, 10.5, 0, pitch, 28, survival=(1, 0, 10, 5), carried=carried,
                     animals=[(20.5, 7.001, 12.3, 3, 0)])
    saved_as.write_bytes(survival_save(-.46))

    def brushing(keys, qmp):
        load(keys)
        time.sleep(1)
        keys('ret', 'f', 'f', 'q')
        data = read(saved_as)
        assert bag(data, 40) == 2 and bag(data, 28) == 2, 'brushing a woolly twice did not give wool just once'

    boot(brushing)
    saved_as.write_bytes(survival_save(0))

    def survival(keys, qmp):
        def now():
            keys('f5')
            return read(saved_as)

        load(keys)
        time.sleep(1)
        keys('ret', 'f')
        data = now()
        assert state(data)[3] == 7 and bag(data, 28) == 1, ('eating a mushroom', state(data))
        keys('x', 'x', 'x')
        data = now()
        assert data[32:GRID_END] == blocks and bag(data, 2) == 5, 'stone broke too soon with a wooden pickaxe'
        keys('x')
        data = now()
        assert data[32 + wall] == 0 and bag(data, 2) == 6, 'the fourth strike did not put stone in the bag'
        keys('c', '1', '1', 'esc')
        data = now()
        assert state(data)[1] == 1 and bag(data, 2) == 3 and bag(data, 3) == 3, 'pickaxe cost or repeat craft was wrong'
        keys('x', 'x')
        assert now()[32 + wall + NX] == 2
        keys('x')
        data = now()
        assert data[32 + wall + NX] == 0 and bag(data, 2) == 4, 'a stone pickaxe did not take three strikes'
        keys('q')
        before = read(saved_as)
        load(keys)
        time.sleep(1)
        keys('q')
        assert read(saved_as) == before, 'survival did not reload unchanged'
        # A new survival world starts with an empty bag.
        keys('n', 'down', '4', '2', 'ret')
        time.sleep(4)
        keys('q')
        data = wait_for(lambda: read(folder / 'survival-42'), 'new survival world')
        assert state(data) == (1, 0, 10, 10) and not any(bag(data, i) for i in range(64)), 'survival started with something'
        assert gear(data) == (10, 1, 0, 0, 0), 'survival started with gear, or without its visitors'
        assert data[32:GRID_END] == generated[42][32:GRID_END], 'survival changed the seed\'s terrain'
        keys('n', 'down', 'down', '4', '3', 'ret')
        time.sleep(4)
        keys('q')
        data = wait_for(lambda: read(folder / 'survival-43'), 'new quiet survival world')
        assert state(data)[0] == 1 and gear(data)[1] == 0, 'quiet survival still has visitors'

    boot(survival)

    # Treasure and gear: X leaves a shut chest alone and F opens it once. The third one found adds a heart.
    for old in folder.glob('*'):
        old.unlink()
    blocks[wall] = 66
    blocks[wall + NX] = 0
    carried = [0] * 64
    carried[3], carried[7], carried[16], carried[27], carried[40] = 10, 1, 3, 1, 4
    saved_as.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, 0, 3, survival=(1, 0, 4, 10), gear=(10, 1, 0, 0, 2),
                               carried=carried))

    def treasure(keys, qmp):
        def now():
            keys('f5')
            return read(saved_as)

        load(keys)
        time.sleep(1)
        keys('ret', 'x')
        assert now()[32:GRID_END] == blocks, 'X broke an unopened chest'
        keys('f', 'f')
        data = now()
        assert data[32 + wall] == 67 and gear(data) == (11, 1, 0, 0, 3), ('opening the third chest', gear(data))
        assert state(data)[2] == 11, 'a new heart did not fill the others'
        assert sorted(bag(data, i) for i in range(41, 46)) == [0, 0, 0, 4, 6], 'treasure is not two kinds, or came twice'
        # The last page: a copper sword, no going back to a wooden one, a coat, and no blooms for a tart.
        keys('c', 'b', '2', '1', '4', '5', 'esc')
        data = now()
        assert gear(data) == (11, 1, 2, 1, 3), ('crafting a sword and coat', gear(data))
        assert (bag(data, 3), bag(data, 7), bag(data, 16), bag(data, 40)) == (9, 1, 0, 0), 'gear cost the wrong things'
        keys('q')
        before = read(saved_as)
        load(keys)
        time.sleep(1)
        keys('q')
        assert read(saved_as) == before, 'treasure and gear did not reload unchanged'

    boot(treasure)

    # A home and a farm, worked with the mouse: a bed to sleep in, a box to keep things in, seeds, bread and berries.
    blocks = bytearray(NY * NZ * NX)
    for z in range(6, 22):
        for x in range(12, 30):
            blocks[(5 * NZ + z) * NX + x] = 2
            blocks[(6 * NZ + z) * NX + x] = 6  # earth: moss would sprout by itself
    ahead = (7 * NZ + 12) * NX + 20  # what is placed on the ground at this pitch
    for x in range(18, 23):
        blocks[ahead - NZ * NX - 3 * NX + x - 20] = 39  # water close by
    carried = [0] * 64
    carried[41], carried[46], carried[47], carried[48], carried[49], carried[51], carried[55] = 7, 1, 1, 5, 1, 1, 1
    saved_as.write_bytes(world(blocks, 20.5, 8.401, 10.5, 0, -.7, 46, survival=(1, 0, 4, 2), carried=carried))

    def home(keys, qmp):
        def now():
            keys('f5')
            return read(saved_as)

        def click(button):
            for down in (True, False):
                qmp('input-send-event', {'events': [{'type': 'btn', 'data': {'down': down, 'button': button}}]})
                time.sleep(.1 if down else .5)

        def push(x, y):
            for _ in range(10):
                qmp('input-send-event', {'events': [{'type': 'rel', 'data': {'axis': 'x', 'value': x // 10}},
                                                    {'type': 'rel', 'data': {'axis': 'y', 'value': y // 10}}]})
                time.sleep(.03)
            time.sleep(.4)

        load(keys)
        time.sleep(1)
        click('left')  # shuts the help, and must not mine as well
        assert now()[32:GRID_END] == blocks, 'the click that shut the help mined a block'
        click('right')
        data = now()
        assert (data[32 + ahead], data[32 + ahead + NX]) == (46, 77) and not bag(data, 46), 'a bed was not placed whole'
        click('right')  # by day it only becomes home
        data = now()
        assert struct.unpack_from('<3I', data, HOME) == (20, 7, 12) and state(data)[2] < 10, 'a bed did not become home'
        keys('n')
        click('right')
        assert state(now())[2] == 10, 'sleeping did not bring back every heart'
        click('left')
        click('left')
        data = now()
        assert data[32:GRID_END] == blocks and bag(data, 46) == 1, 'mining one half did not take the whole bed'
        # The box: gold goes in, stays there over a reload, and comes out with the box.
        keys('2')
        click('right')
        assert now()[32 + ahead] == 47, 'a storage box was not placed'
        click('right')
        keys(*['up'] * 1, 'right', 'ret', 'esc')  # from storage box, up a row and right, to gold
        data = now()
        boxed = struct.unpack_from('<I64H', data, CRATES)
        assert boxed[0] == ahead + 1 and boxed[1 + 41] == 7 and not bag(data, 41), ('gold did not go into the box', boxed)
        keys('q')
        load(keys)
        time.sleep(1)
        keys('ret')
        click('left')
        click('left')
        data = now()
        assert data[32:GRID_END] == blocks and bag(data, 41) == 7 and bag(data, 47) == 1, 'mining the box lost something'
        # A look between the stalks still takes the wheat, not the ground behind it.
        keys('4')
        click('right')
        assert now()[32 + ahead] == 49, 'wheat was not placed'
        push(0, -100)
        click('left')
        data = now()
        assert not data[32 + ahead] and data[32 + ahead + NX - NZ * NX] == 6 and bag(data, 49) >= 1, 'aiming between stalks missed the wheat'
        push(0, 100)
        # Seeds turn the earth under them into soil, and grow. Bread is eaten, not placed.
        seeds = bag(data, 48)
        keys('3')
        click('right')
        data = now()
        assert data[32 + ahead] in (48, 68) and data[32 + ahead - NZ * NX] == 70 and bag(data, 48) == seeds - 1, 'seeds were not planted'
        food = state(data)[3]
        keys('b', '1')
        push(0, -300)
        click('right')
        data = now()
        assert state(data)[3] >= food + 4 and not bag(data, 51), 'the right button did not eat bread'
        wait_for(lambda: now()[32 + ahead] in (68, 69, 49), 'the seeds sprout', timeout=240)
        yaw = struct.unpack_from('<f', now(), 20)[0]
        push(200, 0)
        turned = struct.unpack_from('<f', now(), 20)[0] - yaw
        assert .5 < turned < .7, ('moving the mouse did not turn the view', turned)
        keys('q')

    boot(home)

    # A world from the last version, with nothing but islands, opens whole and floats over new land.
    for old in folder.glob('*'):
        old.unlink()
    small = bytearray(40 * 96 * 96)
    for z in range(6, 22):
        for x in range(12, 30):
            small[(12 * 96 + z) * 96 + x] = 2
    small[(13 * 96 + 14) * 96 + 20] = small[(14 * 96 + 14) * 96 + 20] = 47  # an open door, then numbered 47
    small[95] = 45
    saved_as.write_bytes(struct.pack('<4sI5f2I', b'MINE', 2, 20.5, 14.401, 10.5, .5, 0, 3, OLD_DATE) + small +
                         struct.pack('<10I64H', 7, 1, 2, 9, 8, 11, 1, 1, 0, 2, *range(46), *[0] * 18) + bytes(16 * 20 + 4))

    def older(keys, qmp):
        load(keys)
        time.sleep(4)
        keys('ret', 'f5', 'q')
        data = wait_for(lambda: read(saved_as), 'an older world saves in the new form')
        assert len(data) == SAVE_END and data[4] == 3
        for y in range(40):
            for z in range(96):
                row = 32 + ((y + 24) * NZ + z + 80) * NX + 80
                assert data[row:row + 96] == bytes(small[(y * 96 + z) * 96:][:96]).replace(b'\x2f', b'\x39'), (
                    'an older world changed', y, z)
        assert 1 in data[32:GRID_END] and 8 in data[32:GRID_END] and 39 in data[32:GRID_END], 'no land around an older world'
        x, y, z, yaw = struct.unpack_from('<4f', data, 8)
        assert abs(x - 100.5) < .01 and abs(y - 38.4) < .02 and abs(z - 90.5) < .01 and yaw == .5, ('moved', x, y, z)
        assert state(data)[:2] == (1, 2) and gear(data) == (11, 1, 1, 0, 2) and bag(data, 45) == 45, 'an older bag or gear changed'

    boot(older)

    # A visitor only comes at night, and only where they are wanted. Left alone, it bumps you.
    # At this food level hearts neither come back nor drain, so only a bump changes them.
    blocks = bytearray(NY * NZ * NX)
    for z in range(30, 60):
        for x in range(30, 60):
            blocks[(6 * NZ + z) * NX + x] = 2
    for wanted in (1, 0):
        saved_as.write_bytes(world(blocks, 45.5, 8.401, 45.5, 0, 0, 3, survival=(1, 0, 10, 3), gear=(10, wanted, 0, 0, 0)))

        def visitors(keys, qmp):
            def health():
                keys('f5')
                return state(read(saved_as))[2]

            load(keys)
            time.sleep(1)
            keys('ret')
            time.sleep(25)
            assert health() == 10, 'something hurt you by day'
            keys('n')
            if wanted:
                wait_for(lambda: health() < 10, 'a visitor comes and bumps you', timeout=120)
            else:
                time.sleep(60)
                assert health() == 10, 'a visitor came to a quiet world'
            keys('q')

        boot(visitors)

    for old in folder.glob('*'):
        old.unlink()
    saved.write_bytes(b'not a valid garden')

    def corrupt(keys, qmp):
        load(keys)
        time.sleep(1)
        keys('esc', 'q', 'd', 'a', 't', 'e', 'spc', 'shift-dot', 'spc', 's', 'a', 'f', 'e', 'dot', 't', 'x', 't', 'ret')
        wait_for(lambda: (disk / 'home/safe.txt').exists(), 'unreadable save returns to the title')
        assert saved.read_bytes() == b'not a valid garden', 'unreadable garden was overwritten'

    boot(corrupt)
    print('mine: title, new/load/delete menus, seed typing, reproducible/separate/random seeded worlds, building materials, cutout/slab edits, expanded coordinates, lantern links/safe landings, bedrock floor/four walls, picker/cancel, matching, map, zoom/reach, time of day, caves and ores in new worlds, recipes on every garden page, doors, ladders, fences, flowing water, survival mining/food/crafting/animals, treasure, weapons and coat, night visitors, save/load, automatic half steps/headroom/full-height jumps, sprint/sneak, jump/land, ledge drop, keyboard handoff and bad-save protection passed')
    print('Disposable disk and firmware log:', work)


if __name__ == '__main__':
    main()
