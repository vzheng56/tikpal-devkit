#!/usr/bin/env python3
"""Drive a Yay device over its USB console while developing (docs/design/yay-device.md 12.5).

Only reads and writes the serial port: it never enters download mode, never resets the chip on purpose and never
erases anything. Opening the port may restart the device once; that changes no data.

  yay_dev.py --help                                      (this, without opening a port)
  yay_dev.py [--port P] info | heap | logs [seconds] [prefix ...]
  yay_dev.py tap | double | hold <ms> | say <seconds> [text]       (development builds, CONFIG_YAY_DEV)
  yay_dev.py state | server <url>                        (main firmware, development builds)
  yay_dev.py action '<json>'                             (a server action, through mock-voice-server.ts: POST to
                                                          127.0.0.1:8789/action, to every device connected to it,
                                                          e.g. `yay server usb` and a bridge; not the serial port)
  yay_dev.py launch <slug> ['<json>'] | switch <slot 1-3> | exit | recovery
  yay_dev.py install --slot <1-3> <build dir or .bin> [--slug s] [--open]
  yay_dev.py snap <out.png>
  yay_dev.py motion-log <seconds> <out.csv>             (firmware with yaykit_motion's console: `motion log`, saved
                                                          as CSV for yaykit_motion/test/motion)
  yay_dev.py batt-log <out.txt>                          (main firmware, development builds: the bench's discharge
                                                          log, `yay battery log dump`, copied off the TF card over USB:
                                                          missing lines counted, the counts checked, pulled again once)
  yay_dev.py rec <ms> <out.wav> [raw|plain|nsonly]       (main firmware: the audio front end's output, or raw TDM)
  yay_dev.py clip <16 kHz mono wav> | firstword [trials] [full|plain|nsonly] [last.wav]
                                                         (main firmware, development builds: the first-word
                                                          test plays the clip through the speaker)
  yay_dev.py pip-load <yay_pip.ykres>                    (Yay 0.1.18 development builds: Pip's place's file
                                                          over USB, checked, hung and written: no network needed)
  yay_dev.py half-load <set folder>                      (Yay 0.3.8 development builds: a chest-up set as
                                                          yay/tools/half_set.py cuts it, its set.json and pictures,
                                                          into `models`' half area as development's own, written at
                                                          the next rest; shown by `yay badge half home on` and
                                                          `yay badge who half`)
  yay_dev.py half-load <half.jpg> [<blink.jpg> x y w h]  (only ready and its closed-eye patch, the same way)
  yay_dev.py bridge [host:port] [seconds]                (main firmware, development builds, `yay server usb`:
                                                          the session over USB to mock-voice-server.ts)
  yay_dev.py run '<console line>' [seconds]
  yay_dev.py wifi-join [ssid]                            (a fallback to the App's setup: lists the networks when no
                                                          SSID is given, asks for the password without showing it)
  yay_dev.py wifi-forget

`install` goes through the recovery (factory), which has the USB install protocol: it asks the running app for
the recovery, streams the image into the slot, then restarts (the recovery hands over to Yay) or, with --open,
boots the slot. Slots are numbered 1-3 as on the device (slot 1 is Yay).
"""
import base64, glob, json, os, struct, sys, time, zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'launcher', 'tools'))
from install_usb import Console, install  # noqa: E402

PREFIXES = ('YAYKIT_', 'YAY_', 'YK_', 'TEMPLATE_', 'PARTY_', 'HB_', 'BREATHE_', 'TR_', 'HEAP', 'SNAP_ERROR')


def default_port():
    # The Mac sometimes re-enumerates the USB link for a second or two after the previous command closed it.
    deadline = time.time() + 5
    while True:
        ports = sorted(glob.glob('/dev/cu.usbmodem*')) or sorted(glob.glob('/dev/ttyACM*'))
        if ports:
            return ports[0]
        if time.time() > deadline:
            sys.exit('no USB device found; pass --port')
        time.sleep(0.2)


def lines(con, seconds, prefixes=PREFIXES):
    """Yields (seconds since start, line) for lines that contain one of the prefixes."""
    t0 = time.time()
    while time.time() - t0 < seconds:
        try:
            raw = con.s.readline()
        except Exception:
            try:
                con.s.close()
            except Exception:
                pass
            con.connect(time.time() + max(1, seconds - (time.time() - t0)))
            continue
        text = raw.decode('utf-8', 'replace').strip()
        if text and (not prefixes or any(p in text for p in prefixes)):
            yield time.time() - t0, text


def send(con, text):
    con.s.write(('\r\n' + text + '\r\n').encode())


def run(con, text, seconds=3, prefixes=PREFIXES):
    send(con, text)
    for t, line in lines(con, seconds, prefixes):
        print(f'{t * 1000:7.0f} {line}', flush=True)


def wait_for(con, marker, seconds):
    for _, line in lines(con, seconds, None):
        if marker in line:
            return line
    return None


def cmd_wifi_join(con, ssid=None):
    """Joins a Wi-Fi network. The password is typed here without echo (getpass) and goes to the device only as
    `yk cmd wifi.join -`'s argument line, which the device reads itself: never echoed, never in its console history,
    never logged. Nothing here prints or stores it, and it is not on the command line (shell history). Run it in
    your own terminal, with nothing else holding the serial port (no bridge)."""
    import getpass
    if not ssid:
        run(con, 'wifi scan', 8, ('YK_WIFI_AP', 'YK_WIFI_SCAN'))
        ssid = input('Wi-Fi name (SSID): ').strip()
    if not ssid:
        sys.exit('no SSID')
    password = getpass.getpass(f'Password for {ssid} (not shown; just Enter for an open network): ')
    args = {'ssid': ssid}
    if password:
        args['password'] = password
    payload = (json.dumps(args, ensure_ascii=False, separators=(',', ':')) + '\n').encode()
    del password, args
    con.s.reset_input_buffer()
    send(con, 'yk cmd wifi.join -')
    if not wait_for(con, 'YK_ARGS', 5):
        sys.exit('the device did not ask for the network (a firmware without the Yaykit Link console?)')
    con.s.write(payload)
    del payload
    reply = None
    for _, line in lines(con, 20, ('YK_OK', 'YK_ERR')):
        reply = line
        break
    print(reply or 'no answer from the device', flush=True)
    if not reply or not reply.startswith('YK_OK'):
        sys.exit(1)
    # Follow the connection for a while, then the status (state, SSID, signal, address).
    for t, line in lines(con, 15, ('YK_WIFI', 'YAY_NET', 'wifi')):
        print(f'{t * 1000:7.0f} {line}', flush=True)
    run(con, 'wifi', 2, ('YK_WIFI',))


def image_of(path):
    """(bytes, slug) from a build directory (project_description.json) or a .bin."""
    if os.path.isdir(path):
        desc = json.load(open(os.path.join(path, 'project_description.json')))
        data = open(os.path.join(path, desc['app_bin']), 'rb').read()
        name = desc['project_name']
    else:
        data = open(path, 'rb').read()
        name = data[0x50:0x70].split(b'\0')[0].decode()  # esp_app_desc_t (at 0x20) .project_name (at +0x30)
    slug = name[7:] if name.startswith('yaykit_') else name
    return data, slug.replace('_', '-')


def cmd_install(con, args):
    slot = int(args[args.index('--slot') + 1])
    rest = [a for i, a in enumerate(args) if a not in ('--slot', '--open', '--slug') and args[i - 1] not in ('--slot', '--slug')]
    data, slug = image_of(rest[0])
    if '--slug' in args:
        slug = args[args.index('--slug') + 1]
    info = con.info()
    switched = not info or info['app']['slug'] != 'launcher'
    if switched:
        send(con, 'app recovery')
        if not wait_for(con, 'YAYKIT_LAUNCHER_READY', 20):
            sys.exit('the recovery did not start')
    print(f'installing {slug} ({len(data)} bytes) into slot {slot}', flush=True)
    # The recovery settled first: just started, at least 10 s (its first seconds, Wi-Fi's, are its console's busiest:
    # an install begun 0.5 s in lost a YK_ACK twice on 新四号机, 11-18); then its Wi-Fi up or 3 s quiet, 20 s at most.
    result = install(con, slot - 1, data, slug, settle=(10 if switched else 0, 3, 20))
    print(json.dumps(result), flush=True)
    if not str(result.get('result', '')).startswith('YK_INSTALL OK'):
        sys.exit(1)
    run(con, f'yk cmd launcher.switch {{"slot":{slot - 1}}}' if '--open' in args else 'reboot', 8)


def snap_once(con):
    """One `snap`: (w, h, stride, RGB565 bytes), or None when a line was damaged or missing."""
    con.s.reset_input_buffer()
    send(con, 'snap')
    w = h = stride = 0
    data = bytearray()
    seq = bad = 0
    deadline = time.time() + 60
    while time.time() < deadline:
        line = con.s.readline().decode('ascii', 'replace').strip()
        if line.startswith('SNAP_BEGIN'):
            _, w, h, stride, _ = line.split()
            w, h, stride = int(w), int(h), int(stride)
        elif line == 'SNAP_END':
            break
        elif line.startswith('SNAP_ERROR'):
            sys.exit(line)
        elif w and line.startswith('SN '):
            # "SN <seq> <base64>"; anything else is another task's log line printed in between
            parts = line.split(' ')
            try:
                if len(parts) != 3 or int(parts[1]) != seq:
                    raise ValueError(line)
                data += base64.b64decode(parts[2], validate=True)
                seq += 1
            except Exception:
                bad += 1
        elif w and line and not seq:
            try:
                data += base64.b64decode(line, validate=True)  # firmware from before numbered lines
            except Exception:
                pass
    if not w or bad or len(data) < h * stride:
        print(f'snap: {bad} damaged lines, {len(data)} of {h * stride} bytes', file=sys.stderr)
        return None
    return w, h, stride, data


def cmd_motion_log(con, seconds, out):
    """`motion log <seconds>`: the numbered lines "MC <seq> <t_us,ax,ay,az,gx,gy,gz>" into a CSV with its header."""
    con.s.reset_input_buffer()
    send(con, f'motion log {seconds}')
    rows, seq, missing, begun = [], 0, 0, False
    deadline = time.time() + seconds + 15
    while time.time() < deadline:
        line = con.s.readline().decode('ascii', 'replace').strip()
        if 'MOTION_CSV_BEGIN' in line:
            begun = True
        elif begun and 'MOTION_CSV_END' in line:
            break
        elif begun and line.startswith('MC '):
            parts = line.split(' ')
            if len(parts) == 3 and parts[1].isdigit():
                missing += max(0, int(parts[1]) - seq)
                seq = int(parts[1]) + 1
                rows.append(parts[2])
            else:
                missing += 1  # another task's line broke this one
        elif 'MOTION not running' in line:
            sys.exit(line)
    with open(out, 'w') as f:
        f.write('t_us,ax,ay,az,gx,gy,gz\n' + ''.join(r + '\n' for r in rows))
    print(f'motion-log: {len(rows)} samples, {missing} missing -> {out}', file=sys.stderr)


def batt_log_once(con):
    """One `yay battery log dump`: batt_log.parse's result for the console's lines up to BATTLOG_END (2 minutes at most:
    a night's log is about 1,000 lines, a few seconds)."""
    # Only here: batt-log's own (beside this file, host tested), so the other commands run where it is not (开发包 1.13
    # and 1.14 had yay_dev.py without it: every `kit info`, `logs`, `snap` stopped at the import).
    import batt_log
    con.s.reset_input_buffer()
    send(con, 'yay battery log dump')
    lines = []
    deadline = time.time() + 120
    while time.time() < deadline:
        line = con.s.readline().decode('utf-8', 'replace').rstrip('\r\n')
        if line:
            lines.append(line)
        if line.startswith('BATTLOG_END') or line.startswith('BATTLOG_ERROR'):
            break
    return batt_log.parse(lines)


def cmd_batt_log(con, out):
    """The bench's discharge log into `out`, line for line as on the card; pulled again once when it did not come
    whole, then given up with why."""
    for attempt in range(2):
        got = batt_log_once(con)
        if got['ok']:
            with open(out, 'w') as f:
                f.write(''.join(r + '\n' for r in got['rows']))
            print(f"batt-log: {len(got['rows'])} lines, {got['bytes']} bytes -> {out}", file=sys.stderr)
            return
        print(f"batt-log: try {attempt + 1}: {'; '.join(got['problems'])}", file=sys.stderr)
    sys.exit('batt-log: not copied whole twice: ' + '; '.join(got['problems']))


def cmd_snap(con, out):
    # A log line from another task can break one of the numbered lines: then the picture is taken again.
    for attempt in range(3):
        got = snap_once(con)
        if got:
            break
        print(f'snap: damaged, taking it again ({attempt + 1})', file=sys.stderr)
    else:
        sys.exit('snap: three damaged pictures in a row (something on the device is printing a lot)')
    w, h, stride, data = got
    rows = []
    for y in range(h):
        row = bytearray([0])
        for x in range(w):
            v = data[y * stride + x * 2] | data[y * stride + x * 2 + 1] << 8
            row += bytes(((v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
        rows.append(bytes(row))

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xFFFFFFFF)

    png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
           chunk(b'IDAT', zlib.compress(b''.join(rows), 9)) + chunk(b'IEND', b''))
    open(out, 'wb').write(png)
    print(out, w, h)


def read_wav(con, seconds, on_line=None):
    """Collects a WAV printed by yk_audio_print_wav(): numbered "AW <seq> <base64>" lines between AUDIO_WAV_BEGIN
    and AUDIO_WAV_END. Other lines go to on_line. Returns (bytes, damaged line count)."""
    data = bytearray()
    started = False
    seq = bad = 0
    deadline = time.time() + seconds
    while time.time() < deadline:
        line = con.s.readline().decode('ascii', 'replace').strip()
        if line.startswith('AUDIO_WAV_BEGIN'):
            started = True
        elif line == 'AUDIO_WAV_END':
            break
        elif started and line.startswith('AW '):
            # anything else is another task's log line printed in between
            parts = line.split(' ')
            try:
                if len(parts) != 3 or int(parts[1]) != seq:
                    raise ValueError(line)
                data += base64.b64decode(parts[2], validate=True)
                seq += 1
            except Exception:
                bad += 1
        elif line and on_line:
            on_line(line)
    return data, bad


def save_wav(out, data, bad):
    open(out, 'wb').write(data)
    print(out, len(data), 'bytes', f'({bad} damaged lines; the recording is unusable)' if bad else '')


def cmd_rec(con, ms, out, how=''):
    """Records with the main firmware's `audio rec` and saves the WAV it prints; prints its AUDIO_STAT line."""
    con.s.reset_input_buffer()
    send(con, f'audio rec {ms} {how}'.strip())
    data, bad = read_wav(con, int(ms) / 1000 + 60,
                         lambda line: print(line, flush=True) if line.startswith('AUDIO_STAT') else None)
    save_wav(out, data, bad)


def cmd_clip(con, path):
    """Loads a 16 kHz mono 16-bit WAV into the main firmware's PSRAM for `yay firstword` (development builds)."""
    import wave
    w = wave.open(path)
    if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (16000, 1, 2):
        sys.exit('the clip must be 16 kHz mono 16-bit (afconvert -f WAVE -d LEI16@16000 -c 1 in out.wav)')
    pcm = w.readframes(w.getnframes())
    con.s.reset_input_buffer()
    send(con, f'yay clip begin {len(pcm) // 2}')
    if not wait_for(con, 'YAY_CLIP begin', 5):
        sys.exit('no answer to `yay clip` (a development build of the main firmware?)')
    for at in range(0, len(pcm), 384):
        piece = base64.b64encode(pcm[at:at + 384]).decode()
        send(con, f'yay clip {at} {piece}')
        if not wait_for(con, f'YAY_CLIP at={at + len(pcm[at:at + 384])}', 5):
            sys.exit(f'clip upload stopped at byte {at}')
    send(con, 'yay clip end')
    print(wait_for(con, 'YAY_CLIP done', 5))


def cmd_pip_load(con, path):
    """Pip's place's file (the build's yay_pip.ykres) into a development Yay over USB (`yay pip put`): checked against
    the sha256 built into it, then hung and written into Pip's place as a fetched one is (Yay 0.1.18)."""
    data = open(path, 'rb').read()
    con.s.reset_input_buffer()
    send(con, 'yay pip put begin')
    if not wait_for(con, 'YAY_PIP put begin', 5):
        sys.exit('no answer to `yay pip put` (a development build of Yay 0.1.18 or later?)')
    step = 1536
    for at in range(0, len(data), step):
        piece = base64.b64encode(data[at:at + step]).decode()
        send(con, f'yay pip put {at} {piece}')
        if not wait_for(con, f'YAY_PIP put at={at + len(data[at:at + step])}', 5):
            sys.exit(f'stopped at byte {at}')
    send(con, 'yay pip put commit')
    print(wait_for(con, 'YAY_PIP fetched', 10) or wait_for(con, 'YAY_PIP put commit', 2) or 'no answer to commit')


HALF_ORDER = ('ready', 'blink.ready', 'listening', 'blink.listening', 'speaking', 'blink.speaking', 'greet',
              'blink.greet', 'mouth.slight', 'mouth.open')


def cmd_half_load(con, rest):
    """A chest-up set (R-001: 466 x 466 baseline JPEGs, ready 96 KB at most, the other three 64 KB; patches in 16 px
    steps) into a development Yay over USB (`yay badge half put`): what the platform sends with buddy.set's half and
    half.poses / half.mouth (开发文档 2.4, 2.5), before it does. The device keeps it as development's own, never the
    owner's own buddy. A folder: yay/tools/half_set.py's (set.json); a picture: ready alone, with its blink and box."""
    files = []  # (name, bytes, box)
    if os.path.isdir(rest[0]):
        meta = json.load(open(os.path.join(rest[0], 'set.json')))['files']
        for name in HALF_ORDER:
            if name in meta:
                f = meta[name]
                box = (f['x'], f['y'], f['w'], f['h']) if f.get('w') else None
                files.append((name, open(os.path.join(rest[0], f['file']), 'rb').read(), box))
    else:
        files.append(('ready', open(rest[0], 'rb').read(), None))
        if len(rest) >= 6:
            files.append(('blink.ready', open(rest[1], 'rb').read(), tuple(int(v) for v in rest[2:6])))
    con.s.reset_input_buffer()
    send(con, 'yay badge half put begin')
    if not wait_for(con, 'YAY_HALF put begin', 5):
        sys.exit('no answer to `yay badge half put` (a development build of Yay 0.3.8 or later?)')
    step = 1536
    for name, data, box in files:
        send(con, f'yay badge half put file {name} {len(data)}' + (' %d %d %d %d' % box if box else ''))
        if not wait_for(con, f'YAY_HALF put file {name} bytes={len(data)} ok=1', 5):
            sys.exit(f'{name}: not taken (its size, its box on the 16 px grid?)')
        for at in range(0, len(data), step):
            piece = base64.b64encode(data[at:at + step]).decode()
            send(con, f'yay badge half put {at} {piece}')
            if not wait_for(con, f'YAY_HALF put at={at + len(data[at:at + step])}', 5):
                sys.exit(f'{name}: stopped at byte {at}')
        print(f'{name}: {len(data)} bytes')
    send(con, 'yay badge half put commit')
    print(wait_for(con, 'YAY_HALF put commit', 5) or 'no answer to commit')


def cmd_firstword(con, trials, how='full', out=None):
    """Runs `yay firstword` and prints its lines; with out, saves the last trial's recording."""
    con.s.reset_input_buffer()
    send(con, f'yay firstword {trials} {how}' + (' dump' if out else ''))
    deadline = time.time() + int(trials) * 6 + 30
    summary = None
    while time.time() < deadline and not summary:
        line = con.s.readline().decode('utf-8', 'replace').strip()
        if line.startswith('YAY_FIRSTWORD'):
            print(line, flush=True)
            summary = line if line.startswith('YAY_FIRSTWORD_SUMMARY') else None
    if out and summary:
        save_wav(out, *read_wav(con, 60))


def cmd_bridge(con, target, seconds):
    """The development USB bridge (yaykit_session, `yay server usb`): the device's session frames ("YS> t|b <b64>"
    lines) go to the mock voice server's TCP port as "t|b <b64>" lines, and its lines come back as `ys t|b <b64>`.
    Also prints the device's YAY_ lines, timed, so it doubles as the log."""
    import socket, threading
    host, _, port = target.rpartition(':')
    sock = socket.create_connection((host or '127.0.0.1', int(port or 8788)))
    t0 = time.time()
    stop = threading.Event()
    lock = threading.Lock()

    def to_device(text):
        with lock:
            con.s.write((text + '\r\n').encode())

    def from_server():
        buf = b''
        while not stop.is_set():
            try:
                data = sock.recv(65536)
            except OSError:
                break
            if not data:
                break
            buf += data
            while b'\n' in buf:
                line, buf = buf.split(b'\n', 1)
                parts = line.decode().split(' ')
                if len(parts) == 2 and parts[0] in ('t', 'b'):
                    to_device(f'ys {parts[0]} {parts[1]}')
        stop.set()

    def from_stdin():
        # Console lines typed or piped in go to the device too: `(sleep 5; echo "yay say 3 你好") | yay_dev.py bridge`
        for line in sys.stdin:
            if line.strip():
                to_device(line.strip())

    con.s.reset_input_buffer()
    to_device('ys c')
    threading.Thread(target=from_server, daemon=True).start()
    if not sys.stdin.isatty():
        threading.Thread(target=from_stdin, daemon=True).start()
    deadline = t0 + float(seconds)
    try:
        while time.time() < deadline and not stop.is_set():
            raw = con.s.readline()
            if not raw:
                continue
            text = raw.decode('utf-8', 'replace').strip()
            at = text.find('YS> ')
            if at >= 0:
                kind, _, b64 = text[at + 4:].partition(' ')
                if kind in ('t', 'b') and b64:
                    sock.sendall(f'{kind} {b64}\n'.encode())
            elif any(p in text for p in PREFIXES) and not text.startswith('ys '):
                print(f'{(time.time() - t0) * 1000:8.0f} {text}', flush=True)
    finally:
        stop.set()
        try:
            to_device('ys d')
        except Exception:
            pass
        sock.close()


def cmd_action(body, address='127.0.0.1:8789'):
    """A server action (`app.open`, `app.install`, `volume.set`…) through the local mock-voice-server, as the platform
    sends one: its fields as JSON, the mock adds the id. The device's action.done is in the mock's log. The serial port
    is not opened: a bridge (`yay_dev.py bridge`) holds it while the device talks to the mock."""
    import urllib.error, urllib.request
    try:
        fields = json.loads(body)
    except ValueError:
        sys.exit("action '<json>': the action's fields, e.g. '{\"kind\":\"app.open\",\"slug\":\"language-buddy\"}'")
    request = urllib.request.Request(f'http://{address}/action', data=json.dumps(fields).encode(), method='POST')
    try:
        with urllib.request.urlopen(request, timeout=5) as answer:
            print(answer.read().decode().strip())
    except (urllib.error.URLError, OSError) as e:
        sys.exit(f'no mock-voice-server at {address} ({e}): node --import tsx yaykit/scripts/mock-voice-server.ts')


def main():
    args = sys.argv[1:]
    port = None
    if args[:1] == ['--port']:
        port, args = args[1], args[2:]
    if not args:
        sys.exit(__doc__)
    if args[0] in ('-h', '--help', 'help'):  # no port opened (devkit-check.ts toolProblems runs it on every export)
        print(__doc__)
        return
    if args[0] == 'action':  # the mock's HTTP, not the device's port
        return cmd_action(args[1] if len(args) > 1 else '')
    con = Console(port or default_port())
    time.sleep(0.3)
    cmd, rest = args[0], args[1:]
    if cmd == 'info':
        print(json.dumps(con.info(), ensure_ascii=False, indent=1))
    elif cmd == 'heap':
        run(con, 'heap', 2, ('HEAP',))
    elif cmd == 'logs':
        seconds = float(rest[0]) if rest else 30
        for t, line in lines(con, seconds, tuple(rest[1:]) or PREFIXES):
            print(f'{t * 1000:7.0f} {line}', flush=True)
    elif cmd in ('tap', 'double'):
        run(con, f'yay {cmd}', 2)
    elif cmd == 'hold':
        run(con, f'yay hold {rest[0]}', int(rest[0]) / 1000 + 2)
    elif cmd == 'say':
        run(con, 'yay say ' + ' '.join(rest), float(rest[0]) + 8)
    elif cmd in ('state', 'server'):
        run(con, ' '.join(['yay', cmd] + rest[:1]), 3)  # `yay state` takes nothing
    elif cmd == 'launch':
        run(con, 'yay launch ' + ' '.join(rest), 8)
    elif cmd == 'switch':  # slots 1-3 here; launcher.switch has always taken 0-2
        run(con, f'yk cmd launcher.switch {{"slot":{int(rest[0]) - 1}}}', 8)
    elif cmd == 'exit':
        run(con, 'yk cmd app.exit', 8)
    elif cmd == 'recovery':
        run(con, 'app recovery', 8)
    elif cmd == 'install':
        cmd_install(con, rest)
    elif cmd == 'snap':
        cmd_snap(con, rest[0])
    elif cmd == 'motion-log':
        cmd_motion_log(con, int(rest[0]), rest[1])
    elif cmd == 'batt-log':
        cmd_batt_log(con, rest[0])
    elif cmd == 'rec':
        cmd_rec(con, rest[0], rest[1], rest[2] if len(rest) > 2 else '')
    elif cmd == 'bridge':
        cmd_bridge(con, rest[0] if rest else '127.0.0.1:8788', rest[1] if len(rest) > 1 else 3600)
    elif cmd == 'clip':
        cmd_clip(con, rest[0])
    elif cmd == 'pip-load':
        cmd_pip_load(con, rest[0])
    elif cmd == 'half-load':
        cmd_half_load(con, rest)
    elif cmd == 'firstword':
        cmd_firstword(con, rest[0] if rest else '20', rest[1] if len(rest) > 1 else 'full',
                      rest[2] if len(rest) > 2 else None)
    elif cmd == 'wifi-join':
        cmd_wifi_join(con, ' '.join(rest) if rest else None)
    elif cmd == 'wifi-forget':
        run(con, 'wifi forget', 3, ('YK_WIFI',))
    elif cmd == 'run':
        run(con, rest[0], float(rest[1]) if len(rest) > 1 else 3, None)
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
