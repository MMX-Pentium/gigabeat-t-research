"""Execute the built ARM PE with simulated CE and Winsock APIs.

This drives the real TFTP state machine compiled into TftpServer.exe. It is
not device validation: the sockets, filesystem, threads and window manager
are Python stand-ins. A client is modelled on the other side of each
transfer so that the RRQ/WRQ exchanges can be checked byte for byte.
"""
from pathlib import Path
import hashlib, json, struct
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
from build import ELF, BASE

HERE = Path(__file__).resolve().parent
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
STOP, STUB, STACK = 0x700000, 0x710000, 0x800000
WS2 = ['WSAStartup', 'WSAGetLastError', 'socket', 'bind', 'connect', 'send', 'recv',
       'recvfrom', 'select', 'closesocket', 'htons', 'ntohs', 'getsockname']
WS2_SLOTS = {'pStartup': 'WSAStartup', 'pWsError': 'WSAGetLastError', 'pSocket': 'socket', 'pBind': 'bind',
             'pConnect': 'connect', 'pSend': 'send', 'pRecv': 'recv', 'pRecvFrom': 'recvfrom', 'pSelect': 'select',
             'pClose': 'closesocket', 'pHtons': 'htons', 'pNtohs': 'ntohs', 'pSockName': 'getsockname'}
INVALID = 0xffffffff
CREATE_ALWAYS, OPEN_EXISTING = 2, 3


def rrq(name, mode='octet', opts=None):
    out = struct.pack('>H', 1) + name.encode() + b'\0' + mode.encode() + b'\0'
    for key, value in (opts or {}).items():
        out += key.encode() + b'\0' + str(value).encode() + b'\0'
    return out


def wrq(name, mode='octet', opts=None):
    out = struct.pack('>H', 2) + name.encode() + b'\0' + mode.encode() + b'\0'
    for key, value in (opts or {}).items():
        out += key.encode() + b'\0' + str(value).encode() + b'\0'
    return out


def data_packet(block, payload):
    return struct.pack('>HH', 3, block) + payload


def parse_opts(blob):
    parts = blob.split(b'\0')
    out = {}
    for i in range(0, len(parts) - 1, 2):
        if parts[i]:
            out[parts[i].decode()] = parts[i + 1].decode()
    return out


class Machine:
    def __init__(self, base):
        self.base = base
        self.syms = ELF(HERE / 'generated/tftpd.elf').symbols()
        pe = pefile.PE(str(HERE / 'generated/TftpServer.exe'))
        pe.relocate_image(base)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.uc.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage + 4095) & ~4095)
        self.uc.mem_write(base, pe.get_memory_mapped_image())
        self.uc.mem_map(STOP, 0x20000)
        self.uc.mem_map(STACK, 0x20000)
        self.api = {}
        ordinal = {v: k for k, v in json.loads((HERE / 'generated/build-report.json').read_text())['imports'].items()}
        for i, imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
            addr = STUB + i * 4
            self.api[addr] = ordinal[imp.ordinal]
            self.uc.mem_write(imp.address, struct.pack('<I', addr))
        assert len(pe.DIRECTORY_ENTRY_IMPORT) == 1 and pe.DIRECTORY_ENTRY_IMPORT[0].dll.decode().lower() == 'coredll.dll'
        self.dynamic = {}
        for i, name in enumerate(WS2):
            addr = STUB + 0x1000 + i * 4
            self.dynamic[name] = addr
            self.api[addr] = 'ws:' + name
        self.error, self.log = 0, []
        self.nodes, self.files = {}, {}
        self.opened, self.fpos = {}, {}
        self.next_handle, self.next_socket = 55, 100
        self.socks, self.peers = set(), {}
        self.queue, self.select_script = [], []
        self.duplicate, self.threads = False, []
        self.searches, self.next_search = {}, 44
        self.root()
        for slot, proc in WS2_SLOTS.items():
            self.uc.mem_write(self.address(slot), struct.pack('<I', self.dynamic[proc]))
        self.uc.hook_add(UC_HOOK_CODE, self.hook)

    # ---- fixtures ----
    def root(self):
        self.nodes['\\'] = 16
        for d in ['\\Hard Disk', '\\Hard Disk2', '\\Hard Disk2\\firmware', '\\Windows']:
            self.nodes[d] = 16
        self.files['\\Hard Disk\\nk.bin'] = bytes(range(256)) * 6
        self.files['\\Hard Disk2\\note.txt'] = b'hello world'
        self.files['\\Hard Disk2\\firmware\\CEScript'] = b'AC_OFFLINE_FRUP_START\r\n'
        self.nodes['\\Hard Disk\\nk.bin'] = 0
        self.nodes['\\Hard Disk2\\note.txt'] = 0
        self.nodes['\\Hard Disk2\\firmware\\CEScript'] = 0

    # ---- unicorn plumbing ----
    def address(self, name):
        return self.syms[name][0] + self.base - BASE

    def arg(self, n):
        if n < 4:
            return self.uc.reg_read(REGS[n])
        return struct.unpack('<I', self.uc.mem_read(self.uc.reg_read(UC_ARM_REG_SP) + (n - 4) * 4, 4))[0]

    def string(self, p):
        out = bytearray()
        for i in range(1024):
            ch = bytes(self.uc.mem_read(p + i * 2, 2))
            if ch == b'\0\0':
                return out.decode('utf-16le')
            out.extend(ch)
        raise AssertionError('Unterminated CE string')

    def blob(self, p, n):
        return bytes(self.uc.mem_read(p, n))

    def put_find(self, p, full):
        name = full.rsplit('\\', 1)[-1].encode('utf-16le')
        b = bytearray(560)
        struct.pack_into('<I', b, 0, self.nodes[full])
        struct.pack_into('<I', b, 28, 0)
        struct.pack_into('<I', b, 32, len(self.files.get(full, b'')))
        b[40:40 + len(name)] = name
        self.uc.mem_write(p, bytes(b))

    def children(self, base):
        if base in ('', '\\'):
            return [p for p in self.nodes if p != '\\' and p.count('\\') == 1]
        return [p for p in self.nodes if p.startswith(base + '\\') and '\\' not in p[len(base) + 1:]]

    def call(self, function, *args):
        self.uc.reg_write(UC_ARM_REG_SP, STACK + 0x1f000)
        self.uc.reg_write(UC_ARM_REG_LR, STOP)
        for i, r in enumerate(REGS):
            self.uc.reg_write(r, args[i] if i < len(args) else 0)
        self.uc.emu_start(self.address(function), STOP + 4, count=4000000)
        assert self.uc.reg_read(UC_ARM_REG_PC) in (STOP, *self.api), 'Instruction budget exhausted'

    # ---- network helpers ----
    def serve(self, packet):
        req, peer = STACK + 0x1000, STACK + 0x2000
        self.uc.mem_write(req, packet)
        self.uc.mem_write(peer, struct.pack('<HH4B8B', 2, 0x9c40, 192, 168, 1, 9, 0, 0, 0, 0, 0, 0, 0, 0))
        self.call('serve', req, len(packet), peer)

    def kinds(self, op):
        return [x for x in self.log if x[0] == op]

    def sent(self):
        return [(x[1], x[2]) for x in self.log if x[0] == 'DATA']

    def oack(self):
        for x in self.log:
            if x[0] == 'OACK':
                return parse_opts(x[1])
        return None

    def errors(self):
        return [(x[1], x[2]) for x in self.log if x[0] == 'ERROR']

    def files_written(self):
        return [x[1] for x in self.log if x[0] == 'WRITE']

    # ---- CE and Winsock stubs ----
    def hook(self, uc, addr, size, data):
        if addr == STOP:
            uc.emu_stop()
            return
        if addr not in self.api:
            return
        name = self.api[addr]
        ret = 1
        a = [self.arg(i) for i in range(8)]
        if name == 'GetLastError':
            ret = self.error
        elif name == 'ws:WSAStartup':
            ret = 0
        elif name == 'ws:WSAGetLastError':
            ret = 0
        elif name == 'ws:socket':
            self.next_socket += 1
            self.socks.add(self.next_socket)
            ret = self.next_socket
        elif name == 'ws:bind':
            ret = 0
        elif name == 'ws:connect':
            self.peers[a[0]] = a[1]
            ret = 0
        elif name == 'ws:send':
            pkt = self.blob(a[1], a[2])
            self.on_send(pkt)
            ret = a[2]
        elif name == 'ws:recv':
            if not self.queue:
                ret = -1
            else:
                pkt = self.queue.pop(0)
                self.uc.mem_write(a[1], pkt)
                ret = len(pkt)
        elif name == 'ws:recvfrom':
            ret = -1
        elif name == 'ws:select':
            ret = self.select_script.pop(0) if self.select_script else (1 if self.queue else 0)
        elif name == 'ws:closesocket':
            self.log.append(('CLOSE', a[0]))
            ret = 0
        elif name in ('ws:htons', 'ws:ntohs'):
            v = a[0] & 0xffff
            ret = ((v & 0xff) << 8) | ((v >> 8) & 0xff)
        elif name == 'ws:getsockname':
            self.uc.mem_write(a[1], struct.pack('<HH4B8B', 2, 0, 192, 168, 1, 50, 0, 0, 0, 0, 0, 0, 0, 0))
            ret = 0
        elif name == 'CreateFileW':
            path = self.string(a[0])
            self.log.append(('CREATE', path, a[4]))
            if path in self.nodes and self.nodes[path] & 16:
                self.error = 5
                ret = INVALID
            elif a[4] == CREATE_ALWAYS:
                self.next_handle += 1
                self.opened[self.next_handle] = path
                self.fpos[self.next_handle] = 0
                self.nodes[path] = 0
                self.files[path] = b''
                ret = self.next_handle
            elif path in self.files:
                self.next_handle += 1
                self.opened[self.next_handle] = path
                self.fpos[self.next_handle] = 0
                ret = self.next_handle
            else:
                self.error = 2
                ret = INVALID
        elif name == 'ReadFile':
            handle, buf, want, done = a[0], a[1], a[2], a[3]
            chunk = self.files[self.opened[handle]][self.fpos[handle]:self.fpos[handle] + want]
            self.fpos[handle] += len(chunk)
            self.uc.mem_write(buf, chunk)
            self.uc.mem_write(done, struct.pack('<I', len(chunk)))
            ret = 1
        elif name == 'WriteFile':
            handle, buf, want, done = a[0], a[1], a[2], a[3]
            self.files[self.opened[handle]] += self.blob(buf, want)
            self.uc.mem_write(done, struct.pack('<I', want))
            self.log.append(('WRITE', self.opened[handle], want))
            ret = 1
        elif name == 'GetFileSize':
            self.uc.mem_write(a[1], struct.pack('<I', 0))
            ret = len(self.files.get(self.opened[a[0]], b''))
        elif name == 'GetFileAttributesW':
            path = self.string(a[0])
            ret = self.nodes.get(path, INVALID)
            self.log.append(('ATTR', path, ret))
            if ret == INVALID:
                self.error = 2
        elif name == 'FindFirstFileW':
            pattern = self.string(a[0])
            base = pattern[:-2] if pattern.endswith('\\*') else pattern
            items = sorted(self.children(base))
            if items:
                self.next_search += 1
                self.searches[self.next_search] = items
                self.put_find(a[1], items.pop(0))
                ret = self.next_search
            else:
                self.error = 2
                ret = INVALID
        elif name == 'FindNextFileW':
            items = self.searches.get(a[0], [])
            if items:
                self.put_find(a[1], items.pop(0))
                ret = 1
            else:
                self.error = 18
                ret = 0
        elif name == 'FindClose':
            self.searches.pop(a[0], None)
            ret = 1
        elif name == 'DeleteFileW':
            path = self.string(a[0])
            self.log.append(('DELETE', path))
            self.files.pop(path, None)
            self.nodes.pop(path, None)
            ret = 1
        elif name == 'CloseHandle':
            self.opened.pop(a[0], None)
            self.fpos.pop(a[0], None)
            ret = 1
        elif name == 'CreateEventW':
            title = self.string(a[3]) if a[3] else ''
            if title:
                self.log.append(('CreateEventW', title))
                self.error = 183 if self.duplicate else 0
                ret = 11
            else:
                ret = 22
        elif name == 'CreateThread':
            fname = None
            for k, v in self.syms.items():
                if v[0] + self.base - BASE == a[2]:
                    fname = k
            self.threads.append(fname)
            ret = 34
        elif name == 'WaitForSingleObject':
            ret = 0 if a[1] == 0xffffffff else 258
        elif name == 'EventModify':
            self.log.append(('EventModify', a[0], a[1]))
            ret = 1
        elif name == 'GetSystemMetrics':
            ret = 240 if a[0] == 0 else 320
        elif name == 'CreateWindowExW':
            self.log.append(('CreateWindowExW', a[6], a[7]))
            ret = 9
        elif name == 'ShowWindow':
            self.log.append(('ShowWindow', a[0], a[1]))
            ret = 1
        elif name == 'FindWindowW':
            self.log.append(('FindWindowW', self.string(a[0])))
            ret = 9
        elif name == 'PostMessageW':
            self.log.append(('PostMessageW', a[0], a[1]))
            ret = 1
        elif name == 'GetMessageW':
            ret = 0
        elif name == 'LoadLibraryW':
            self.log.append(('LoadLibraryW', self.string(a[0])))
            ret = 44
        elif name == 'GetProcAddressW':
            proc = self.string(a[1])
            assert proc in self.dynamic, proc
            self.log.append(('GetProcAddressW', proc))
            ret = self.dynamic[proc]
        elif name == 'ExitThread':
            self.log.append(('ExitThread', a[0]))
            uc.emu_stop()
            return
        elif name in ('InvalidateRect', 'DestroyWindow', 'RegisterClassW', 'SetFocus', 'SetForegroundWindow',
                      'TranslateMessage', 'DispatchMessageW', 'PostQuitMessage', 'DefWindowProcW', 'SelectObject',
                      'DeleteObject', 'FillRect', 'BeginPaint', 'EndPaint', 'SetBkMode', 'SetTextColor', 'DrawTextW',
                      'SystemIdleTimerReset', 'Sleep', 'CreateSolidBrush', 'GetStockObject', 'GetClientRect'):
            self.log.append((name,))
        uc.reg_write(UC_ARM_REG_R0, ret & 0xffffffff)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def on_send(self, pkt):
        op = struct.unpack('>H', pkt[:2])[0]
        if op == 3:
            block = struct.unpack('>H', pkt[2:4])[0]
            self.log.append(('DATA', block, pkt[4:]))
            self.queue.append(struct.pack('>HH', 4, block))
        elif op == 6:
            self.log.append(('OACK', pkt[2:]))
            self.queue.append(struct.pack('>HH', 4, 0))
        elif op == 4:
            self.log.append(('ACK', struct.unpack('>H', pkt[2:4])[0]))
        elif op == 5:
            code = struct.unpack('>H', pkt[2:4])[0]
            self.log.append(('ERROR', code, pkt[4:].split(b'\0')[0].decode('ascii', 'replace')))


def tests(base):
    results = []

    def check(name, fn):
        m = Machine(base)
        fn(m)
        results.append(name)

    def push(m, block, payload):
        m.queue.append(data_packet(block, payload))

    def rrq_single(m):
        m.serve(rrq('Hard Disk2/note.txt'))
        assert m.sent() == [(1, b'hello world')]
        assert m.kinds('CLOSE'), 'transfer socket leaks'
    check('RRQ of one short block sends DATA 1 and closes the socket', rrq_single)

    def rrq_multi(m):
        m.files['\\Hard Disk2\\big.bin'] = b'A' * 1200
        m.nodes['\\Hard Disk2\\big.bin'] = 0
        m.serve(rrq('Hard Disk2/big.bin'))
        assert [(b, len(p)) for b, p in m.sent()] == [(1, 512), (2, 512), (3, 176)]
    check('RRQ of a multi-block file walks DATA 1..N with a short tail', rrq_multi)

    def rrq_blksize(m):
        m.files['\\Hard Disk2\\big.bin'] = b'B' * 1200
        m.nodes['\\Hard Disk2\\big.bin'] = 0
        m.serve(rrq('Hard Disk2/big.bin', opts={'blksize': 1024, 'tsize': 0}))
        assert m.oack() == {'blksize': '1024', 'tsize': '1200'}, m.oack()
        assert [(b, len(p)) for b, p in m.sent()] == [(1, 1024), (2, 176)]
    check('RRQ blksize/tsize options are acknowledged and honoured', rrq_blksize)

    def rrq_blksize_clamp(m):
        m.files['\\Hard Disk2\\note.txt'] = b'hello world'
        m.serve(rrq('Hard Disk2/note.txt', opts={'blksize': 70000}))
        assert m.oack() == {'blksize': '8192'}, m.oack()
    check('Unservable blksize is clamped to the server maximum', rrq_blksize_clamp)

    def rrq_tsize_only(m):
        m.serve(rrq('Hard Disk2/note.txt', opts={'tsize': 0}))
        assert m.oack() == {'tsize': '11'}, m.oack()
        assert m.sent() == [(1, b'hello world')]
    check('RRQ tsize-only negotiation reports the real file size', rrq_tsize_only)

    def rrq_missing(m):
        m.serve(rrq('Hard Disk2/nope.bin'))
        assert m.errors() and m.errors()[0][0] == 1 and not m.sent()
    check('RRQ of a missing file answers ERROR 1', rrq_missing)

    def rrq_traversal(m):
        m.serve(rrq('..\\..\\Windows\\x'))
        assert m.errors() and m.errors()[0][0] == 2
        assert not [x for x in m.log if x[0] == 'CREATE']
    check('Parent traversal is refused before any file is opened', rrq_traversal)

    def rrq_drive(m):
        m.serve(rrq('C:/Windows/x'))
        assert m.errors() and m.errors()[0][0] == 2
    check('Drive-letter style names are refused', rrq_drive)

    def rrq_directory(m):
        m.serve(rrq('Hard Disk2'))
        text = b''.join(p for _, p in m.sent())
        assert b'note.txt' in text and b'firmware' in text, text
    check('Requesting a directory returns a listing of that directory', rrq_directory)

    def rrq_root(m):
        m.serve(rrq(''))
        text = b''.join(p for _, p in m.sent())
        assert b'\\Hard Disk2' in text and b'\\Windows' in text, text
    check('Empty name returns the root directory listing', rrq_root)

    def rrq_index(m):
        m.serve(rrq('INDEX'))
        text = b''.join(p for _, p in m.sent())
        assert b'\\Hard Disk\\nk.bin' in text and b'\\Hard Disk2\\firmware\\CEScript' in text, text
    check('INDEX walks the whole root recursively', rrq_index)

    def rrq_retransmit(m):
        m.select_script = [0]
        m.serve(rrq('Hard Disk2/note.txt'))
        assert len(m.sent()) == 2 and m.sent()[1][1] == b'hello world'
    check('Lost ACK triggers a retransmission of the same DATA block', rrq_retransmit)

    def wrq_write(m):
        push(m, 1, b'hello world')
        m.serve(wrq('Hard Disk2/new.txt'))
        assert m.files['\\Hard Disk2\\new.txt'] == b'hello world'
        assert [b for b in [x[1] for x in m.log if x[0] == 'ACK']] == [0, 1]
    check('WRQ ACK 0 then DATA 1 is written to the requested path', wrq_write)

    def wrq_blksize(m):
        push(m, 1, b'C' * 1024)
        push(m, 2, b'C' * 176)
        m.serve(wrq('Hard Disk2/new.bin', opts={'blksize': 1024}))
        assert m.oack() == {'blksize': '1024'}, m.oack()
        assert len(m.files['\\Hard Disk2\\new.bin']) == 1200
        assert [x[1] for x in m.log if x[0] == 'ACK'] == [1, 2]
    check('WRQ honours a negotiated blksize across several blocks', wrq_blksize)

    def wrq_traversal(m):
        push(m, 1, b'x')
        m.serve(wrq('..\\evil.bin'))
        assert m.errors() and m.errors()[0][0] == 2
        assert not m.files_written()
    check('WRQ traversal is refused and no file is created', wrq_traversal)

    def wrq_partial_cleanup(m):
        m.select_script = [0, 0, 0, 0, 0, 0]
        m.serve(wrq('Hard Disk2\\lost.bin'))
        assert not m.queue, 'client data left unread'
        assert 'DELETE' in [x[0] for x in m.log] and '\\Hard Disk2\\lost.bin' not in m.files
    check('Aborted WRQ deletes the partial file', wrq_partial_cleanup)

    def entry_hidden(m):
        m.call('entry')
        assert ('CreateWindowExW', 240, 320) in m.log
        assert not [x for x in m.log if x[0] == 'ShowWindow' and x[2] == 5]
        assert ('ExitThread', 0) in m.log
        assert m.threads == ['worker_main']
    check('Startup builds a hidden window, starts one worker and exits cleanly', entry_hidden)

    def duplicate(m):
        m.duplicate = True
        m.call('entry')
        assert ('FindWindowW', 'GigabeatTftpServer') in m.log
        assert [x for x in m.log if x[0] == 'PostMessageW' and x[2] == 0x8002]
        assert not [x for x in m.log if x[0] == 'CreateWindowExW']
        assert m.threads == []
    check('Second launch reveals the resident window without new threads', duplicate)

    return results


if __name__ == '__main__':
    report = {'scope': 'Actual ARM PE with simulated CE/Winsock APIs; sockets, files, threads and window manager are stand-ins. '
                      'Real WiFi, DHCP, ROM filesystem access and device timing remain unverified. No device access.',
              'sha256': hashlib.sha256((HERE / 'generated/TftpServer.exe').read_bytes()).hexdigest(), 'runs': []}
    for base in (0x10000, 0x210000):
        cases = tests(base)
        report['runs'].append({'image_base': hex(base), 'passed': len(cases), 'cases': cases})
    report['passed'] = sum(len(x['cases']) for x in report['runs'])
    (HERE / 'generated/emulation-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))
