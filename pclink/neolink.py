#!/usr/bin/env python3
"""neolink.py - drive a Neo6502 over its USB port (firmware "PC link").

When the Neo6502's USB port is plugged into this PC at power-on, the firmware
becomes a USB serial device (2E8A:000A, "Neo6502 PC link") instead of a USB
host. Through it this tool types keys, takes exact screenshots, resets the
board, reboots it into BOOTSEL for flashing, and serves a FAT disk image that
the Neo uses as its USB stick.

  neolink.py serve [--disk neodisk.img]    the daemon (keep it running)
  neolink.py type 'words'                  type text, Enter at the end
  neolink.py type -n 'abc'                 ... without Enter
  neolink.py key Esc [down|up|tap]         a key by name (HID code), tap default
  neolink.py shot out.png                  screenshot (320x240, exact pixels)
  neolink.py shot out.raw                  ... as bytes: 768 of palette, 76800 of pixels
  neolink.py reset                         restart the Neo6502
  neolink.py bootsel                       reboot into the USB bootloader
  neolink.py flash firmware.uf2            BOOTSEL, load, run (needs picotool)
  neolink.py status

The disk image is a normal FAT image: put files on it with mtools, e.g.
  mcopy -o -i neodisk.img taliforth-neo6502.neo ::autoexec.neo
(best while the Neo is reset or not reading it).
"""
import argparse, glob, json, os, socket, struct, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
SOCK = os.path.join(HERE, 'neolink.sock')

HID = {  # key names -> USB HID usage codes
    'esc': 41, 'escape': 41, 'enter': 40, 'return': 40, 'backspace': 42, 'tab': 43,
    'space': 44, 'right': 79, 'left': 80, 'down': 81, 'up': 82, 'delete': 76,
    'insert': 73, 'home': 74, 'end': 77, 'pageup': 75, 'pagedown': 78,
}
for i in range(12):
    HID['f%d' % (i + 1)] = 58 + i
MODS = {'ctrl': 0x01, 'shift': 0x02, 'alt': 0x04}

# ---------------------------------------------------------------- daemon --

def find_port():
    for p in sorted(glob.glob('/dev/ttyACM*')):
        try:
            info = subprocess.check_output(['udevadm', 'info', p], text=True, stderr=subprocess.DEVNULL)
        except Exception:
            continue
        if 'Neo6502' in info and 'ID_VENDOR_ID=2e8a' in info:
            return p
    return None


class Link:
    def __init__(self, disk):
        self.disk = disk
        self.ser = None
        self.wlock = threading.Lock()
        self.frame = None
        self.frame_event = threading.Event()
        self.hello = None
        self.log = []

    def note(self, msg):
        line = time.strftime('%H:%M:%S ') + msg
        print(line, flush=True)
        self.log = (self.log + [line])[-50:]

    def send(self, data):
        with self.wlock:
            if self.ser is None:
                raise IOError('Neo6502 not connected')
            self.ser.write(data)

    def disk_size(self):
        if not self.disk or not os.path.exists(self.disk):
            return 0
        return os.path.getsize(self.disk) // 512

    def read_exact(self, n):
        buf = b''
        while len(buf) < n:
            chunk = self.ser.read(n - len(buf))
            if not chunk:
                raise IOError('timeout')
            buf += chunk
        return buf

    def handle(self, kind):
        if os.environ.get('NEOLINK_DEBUG'):
            self.note('packet %r' % kind)
        if kind == b'S':
            self.send(b'\xffs' + struct.pack('<I', self.disk_size()))
        elif kind == b'R':
            lba, count = struct.unpack('<IH', self.read_exact(6))
            with open(self.disk, 'rb') as f:
                f.seek(lba * 512)
                data = f.read(count * 512).ljust(count * 512, b'\0')
            self.send(b'\xffd' + struct.pack('<H', len(data)) + data)
        elif kind == b'W':
            lba, count = struct.unpack('<IH', self.read_exact(6))
            data = self.read_exact(count * 512)
            ok = 0
            try:
                with open(self.disk, 'r+b') as f:
                    f.seek(lba * 512)
                    f.write(data)
            except OSError:
                ok = 1
            self.send(b'\xffw' + bytes([ok]))
        elif kind == b'F':
            pal = self.read_exact(768)
            pix = self.read_exact(320 * 240)
            self.frame = (pal, pix)
            self.frame_event.set()
        elif kind == b'H':
            self.hello = self.read_exact(1).decode()
        else:
            self.note('unknown packet %r' % kind)

    def run(self):
        while True:
            port = find_port()
            if not port:
                time.sleep(0.1)
                continue
            try:
                import serial
                self.ser = serial.Serial(port, 115200, timeout=2)
                self.ser.dtr = True
                self.note('connected on %s' % port)
                self.send(b'\xffh' + b'\xffs' + struct.pack('<I', self.disk_size()))  # hello, and the disk
                while True:
                    b = self.ser.read(1)
                    if not b:
                        continue
                    if b != b'\xff':
                        if os.environ.get('NEOLINK_DEBUG'):
                            self.note('stray byte %r' % b)
                        continue
                    self.handle(self.read_exact(1))
            except Exception as e:
                self.note('disconnected (%s)' % e)
                try:
                    self.ser.close()
                except Exception:
                    pass
                self.ser = None
                time.sleep(0.5)

    # client commands
    def cmd(self, req):
        c = req['cmd']
        if c == 'status':
            return {'connected': self.ser is not None, 'port': self.ser.port if self.ser else None,
                    'firmware': self.hello, 'disk': self.disk, 'sectors': self.disk_size(), 'log': self.log[-10:]}
        if c == 'type':
            data = req['text'].replace('\n', '\r').encode('latin-1')
            self.send(data.replace(b'\xff', b''))
            return {'ok': True}
        if c == 'key':
            code, mods, how = req['code'], req['mods'], req['how']
            if how in ('down', 'tap'):
                self.send(b'\xffk' + bytes([1, code, mods]))
            if how == 'tap':
                time.sleep(0.05)
            if how in ('up', 'tap'):
                self.send(b'\xffk' + bytes([0, code, 0]))
            return {'ok': True}
        if c == 'shot':
            self.frame_event.clear()
            self.send(b'\xfff')
            if not self.frame_event.wait(10):
                return {'error': 'no screen dump'}
            pal, pix = self.frame
            if req['file'].endswith('.raw'):                    # the bytes as they came: palette, pixels
                with open(req['file'], 'wb') as f:
                    f.write(pal + pix)
                return {'ok': True, 'file': req['file']}
            from PIL import Image
            img = Image.frombytes('P', (320, 240), pix)
            img.putpalette(pal)
            img.convert('RGB').save(req['file'])
            return {'ok': True, 'file': req['file']}
        if c == 'reset':
            self.send(b'\xffr')
            return {'ok': True}
        if c == 'bootsel':
            self.send(b'\xffb')
            return {'ok': True}
        return {'error': 'unknown command'}


def serve(args):
    link = Link(os.path.abspath(args.disk) if args.disk else None)
    threading.Thread(target=link.run, daemon=True).start()
    if os.path.exists(SOCK):
        os.unlink(SOCK)
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    srv.bind(SOCK)
    srv.listen(4)
    link.note('serving %s, disk %s' % (SOCK, link.disk))

    def client(conn):
        with conn:
            try:
                req = json.loads(conn.makefile().readline())
                ans = link.cmd(req)
            except Exception as e:
                ans = {'error': str(e)}
            conn.sendall((json.dumps(ans) + '\n').encode())

    while True:
        conn, _ = srv.accept()
        threading.Thread(target=client, args=(conn,), daemon=True).start()

# ---------------------------------------------------------------- client --

def ask(req, timeout=20):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    try:
        s.connect(SOCK)
    except OSError:
        sys.exit('neolink daemon not running: neolink.py serve --disk neodisk.img')
    s.sendall((json.dumps(req) + '\n').encode())
    ans = json.loads(s.makefile().readline())
    if 'error' in ans:
        sys.exit('neolink: ' + ans['error'])
    return ans


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('serve'); p.add_argument('--disk', default=os.path.join(HERE, 'neodisk.img'))
    p = sub.add_parser('type'); p.add_argument('text'); p.add_argument('-n', action='store_true', help='no Enter')
    p = sub.add_parser('key'); p.add_argument('name'); p.add_argument('how', nargs='?', default='tap',
                                                                     choices=['tap', 'down', 'up'])
    p = sub.add_parser('shot'); p.add_argument('file')
    sub.add_parser('reset'); sub.add_parser('bootsel'); sub.add_parser('status')
    p = sub.add_parser('flash'); p.add_argument('uf2')
    a = ap.parse_args()

    if a.cmd == 'serve':
        serve(a)
    elif a.cmd == 'type':
        ask({'cmd': 'type', 'text': a.text + ('' if a.n else '\r')})
    elif a.cmd == 'key':
        parts = a.name.lower().split('+')
        mods = sum(MODS[m] for m in parts[:-1])
        name = parts[-1]
        if name in HID:
            code = HID[name]
        elif len(name) == 1 and name.isalpha():
            code = 4 + ord(name) - ord('a')
        elif len(name) == 1 and name.isdigit():
            code = 39 if name == '0' else 30 + int(name) - 1
        else:
            sys.exit('unknown key ' + a.name)
        ask({'cmd': 'key', 'code': code, 'mods': mods, 'how': a.how})
    elif a.cmd == 'shot':
        print(ask({'cmd': 'shot', 'file': os.path.abspath(a.file)})['file'])
    elif a.cmd == 'flash':
        # BOOTSEL over the link (or through the reset interface if the daemon is not
        # running), wait for the bootloader, then load, verify and run. picotool's
        # own -f cannot follow the board: its bootloader reports another serial.
        def in_bootsel():
            return subprocess.call(['lsusb', '-d', '2e8a:0003'], stdout=subprocess.DEVNULL) == 0
        if not in_bootsel():
            try:
                ask({'cmd': 'bootsel'})
            except SystemExit:
                subprocess.call(['picotool', 'reboot', '-f', '-u'], stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
            for _ in range(100):
                if in_bootsel():
                    break
                time.sleep(0.1)
            else:
                sys.exit('neolink: the board did not enter BOOTSEL')
            time.sleep(0.5)
        sys.exit(subprocess.call(['picotool', 'load', '-v', '-x', a.uf2]))
    else:
        print(json.dumps(ask({'cmd': a.cmd}), indent=1))


if __name__ == '__main__':
    main()
