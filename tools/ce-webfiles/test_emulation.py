"""Run actual ARM CE PE against simulated sockets/filesystem. No device or network access."""
from pathlib import Path
import hashlib, json, struct
from urllib.parse import quote
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
from build import ce
ELF, BASE = ce.ELF, ce.BASE

HERE = Path(__file__).resolve().parent
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
STOP, STUB, STACK, HEAP = 0x700000, 0x710000, 0x800000, 0x900000
ROOT = '\\Hard Disk2\\firmware'
TOKEN = '0123456789abcdef0123456789abcdef'

class Machine:
    def __init__(self, base):
        self.base = base
        self.syms = ELF(HERE/'generated/webfiles.elf').symbols()
        pe = pefile.PE(str(HERE/'generated/WebFiles.exe')); pe.relocate_image(base)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.uc.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095)
        self.uc.mem_write(base, pe.get_memory_mapped_image())
        self.uc.mem_map(STOP, 0x20000); self.uc.mem_map(STACK, 0x40000); self.uc.mem_map(HEAP, 0x100000)
        report = json.loads((HERE/'generated/build-report.json').read_text())
        names = {v:k for k,v in report['imports'].items()}
        self.api = {}
        for i, imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
            a = STUB+i*4; self.api[a] = names[imp.ordinal]
            self.uc.mem_write(imp.address, struct.pack('<I', a))
        self.dynamic = {}
        for i, name in enumerate(('recv','send','closesocket','socket','bind','listen','accept','setsockopt','WSAStartup','WSACleanup','WSAGetLastError','select','shutdown','ioctlsocket')):
            a = STUB+0x1000+i*4; self.api[a] = name
            self.dynamic[name] = a
            symbol = {'recv':'pRecv','send':'pSend','closesocket':'pClose','socket':'pSocket','bind':'pBind','listen':'pListen','accept':'pAccept','setsockopt':'pSetSockOpt','WSAStartup':'pStartup','WSACleanup':'pCleanup','select':'pSelect','shutdown':'pShutdown','ioctlsocket':'pIoctl','WSAGetLastError':'pWsaError'}.get(name)
            if symbol in self.syms: self.putint(symbol, a)
        self.putbytes('token', TOKEN.encode()+b'\0')
        self.error = 0; self.calls = []; self.input = b''; self.output = bytearray()
        self.recv_limit = 4096; self.send_limit = 4096; self.cancel_after = None
        self.nodes = {ROOT:16, ROOT+'\\sub':16, ROOT+'\\hello.txt':0}
        self.contents = {ROOT+'\\hello.txt':b'hello\r\n\x00binary'}
        self.handles = {}; self.searches = {}; self.next_handle = 100; self.heap_next = HEAP
        self.faults = {}
        self.ticks = 1234
        self.uc.hook_add(UC_HOOK_CODE, self.hook)
    def addr(self, name): return self.syms[name][0]+self.base-BASE
    def putint(self, name, value): self.uc.mem_write(self.addr(name), struct.pack('<I',value))
    def putbytes(self, name, value): self.uc.mem_write(self.addr(name),value)
    def arg(self, i): return self.uc.reg_read(REGS[i]) if i<4 else struct.unpack('<I',self.uc.mem_read(self.uc.reg_read(UC_ARM_REG_SP)+4*(i-4),4))[0]
    def wstr(self, p):
        b=bytearray()
        for i in range(2048):
            c=bytes(self.uc.mem_read(p+2*i,2))
            if c==b'\0\0': return b.decode('utf-16le')
            b.extend(c)
        raise AssertionError('Unterminated wide string')
    def newhandle(self, value):
        h=self.next_handle; self.next_handle+=1; self.handles[h]=value; return h
    def finddata(self,p,path):
        b=bytearray(560); struct.pack_into('<I',b,0,self.nodes[path]); struct.pack_into('<I',b,32,len(self.contents.get(path,b'')))
        n=path.rsplit('\\',1)[-1].encode('utf-16le'); b[40:40+len(n)]=n; self.uc.mem_write(p,bytes(b))
    def hook(self, uc, addr, size, data):
        if addr==STOP: uc.emu_stop(); return
        if addr not in self.api: return
        n=self.api[addr]; a=lambda i:self.arg(i); ret=1
        if n=='GetLastError': ret=self.error
        elif n=='InterlockedExchange':
            ret=struct.unpack('<I',uc.mem_read(a(0),4))[0];uc.mem_write(a(0),struct.pack('<I',a(1)))
        elif n=='SetLastError': self.error=a(0); ret=0
        elif n=='recv':
            self.calls.append((n,a(2)))
            if self.cancel_after is not None and len([c for c in self.calls if c[0]=='recv'])>=self.cancel_after: self.putint('stopFlag',1)
            count=min(len(self.input),a(2),self.recv_limit)
            if count: uc.mem_write(a(1),self.input[:count]);self.input=self.input[count:]
            ret=count
            if self.faults.pop('recv_wouldblock',False):
                self.input=bytes(uc.mem_read(a(1),count))+self.input;ret=0xffffffff
        elif n=='send':
            count=min(a(2),self.send_limit); self.output.extend(uc.mem_read(a(1),count));ret=count
        elif n in ('closesocket','WSACleanup'): self.calls.append((n,a(0)))
        elif n=='GetTickCount': self.ticks+=10;ret=self.ticks
        elif n=='setsockopt':
            self.calls.append((n,a(0),a(2),struct.unpack('<I',uc.mem_read(a(3),4))[0]));ret=0
        elif n=='shutdown': self.calls.append((n,a(0),a(1)));ret=0
        elif n=='select':
            fd=a(1) or a(2)
            assert struct.unpack('<I',uc.mem_read(fd,4))[0]==1
            wait=struct.unpack('<ii',uc.mem_read(a(4),8))
            sock=struct.unpack('<I',uc.mem_read(fd+4,4))[0]
            self.calls.append((n,sock,wait))
            if sock==8:
                if self.faults.pop('accept_ready',False):ret=1
                else:self.putint('stopFlag',1);ret=0
            else:
                assert wait[0]==0 and 0<wait[1]<=250000
                ret=1 if a(2) else int(bool(self.input))
        elif n=='WSAGetLastError':ret=self.faults.get('wsa_error',10035)
        elif n=='ioctlsocket':
            assert a(1)==0x8004667e
            assert struct.unpack('<I',uc.mem_read(a(2),4))[0]==1
            self.calls.append((n,a(0)));ret=0
        elif n=='LoadLibraryW': self.calls.append((n,self.wstr(a(0))));ret=44
        elif n=='GetProcAddressW': ret=self.dynamic[self.wstr(a(1))]
        elif n=='FreeLibrary': self.calls.append((n,a(0)));ret=1
        elif n=='WSAStartup': ret=0
        elif n=='socket': ret=8
        elif n=='accept': ret=7
        elif n in ('bind','listen'): ret=0
        elif n=='PostMessageW': self.calls.append((n,a(1)));ret=1
        elif n=='LocalAlloc': ret=self.heap_next; self.heap_next+=(a(1)+15)&~15
        elif n=='LocalFree': ret=0
        elif n=='GetFileAttributesW':
            p=self.wstr(a(0));ret=self.nodes.get(p,0xffffffff)
            if ret==0xffffffff:self.error=2
        elif n=='CreateFileW':
            p=self.wstr(a(0)); mode=a(4);self.calls.append((n,p,mode))
            if mode==1 and p in self.nodes: ret=0xffffffff;self.error=80
            elif mode==3 and p not in self.nodes: ret=0xffffffff;self.error=2
            elif p in self.nodes and self.nodes[p]&16: ret=0xffffffff;self.error=5
            elif self.faults.get('create'): ret=0xffffffff;self.error=5
            else:
                if mode in (1,2):self.nodes[p]=0;self.contents[p]=b''
                ret=self.newhandle([p,0])
        elif n=='ReadFile':
            path,pos=self.handles[a(0)]; b=self.contents[path][pos:pos+a(2)];uc.mem_write(a(1),b);uc.mem_write(a(3),struct.pack('<I',len(b)));self.handles[a(0)][1]+=len(b)
        elif n=='WriteFile':
            path,pos=self.handles[a(0)];count=min(a(2),self.faults.get('write_limit',a(2)))
            if self.faults.get('write_fail'):ret=0;count=0;self.error=29
            old=self.contents[path];self.contents[path]=old[:pos]+bytes(uc.mem_read(a(1),count))+old[pos+count:];self.handles[a(0)][1]+=count
            uc.mem_write(a(3),struct.pack('<I',count));self.calls.append((n,path,count))
        elif n=='GetFileSize':
            ret=len(self.contents[self.handles[a(0)][0]])
            if a(1):uc.mem_write(a(1),struct.pack('<I',0))
        elif n=='FlushFileBuffers':
            if self.faults.get('flush'):ret=0;self.error=29
        elif n=='CloseHandle': self.handles.pop(a(0),None)
        elif n=='MoveFileW':
            src,dst=self.wstr(a(0)),self.wstr(a(1));self.calls.append((n,src,dst))
            if dst in self.nodes:ret=0;self.error=183
            elif self.faults.get('move'):ret=0;self.error=5
            else:self.nodes[dst]=self.nodes.pop(src);self.contents[dst]=self.contents.pop(src,b'')
        elif n in ('DeleteFileW','RemoveDirectoryW'):
            p=self.wstr(a(0));self.calls.append((n,p))
            if p not in self.nodes:ret=0;self.error=2
            elif n=='RemoveDirectoryW' and any(x.startswith(p+'\\') for x in self.nodes):ret=0;self.error=145
            else:self.nodes.pop(p);self.contents.pop(p,None)
        elif n=='CreateDirectoryW':
            p=self.wstr(a(0));self.calls.append((n,p))
            if p in self.nodes:ret=0;self.error=183
            else:self.nodes[p]=16
        elif n=='FindFirstFileW':
            p=self.wstr(a(0));prefix=p[:-1]; rows=[x for x in self.nodes if x.startswith(prefix) and '\\' not in x[len(prefix):]]
            if self.faults.get('enumeration'):ret=0xffffffff;self.error=5
            elif not rows:ret=0xffffffff;self.error=2
            else:ret=self.newhandle(None);self.searches[ret]=rows[1:];self.finddata(a(1),rows[0])
        elif n=='FindNextFileW':
            rows=self.searches[a(0)]
            if rows:self.finddata(a(1),rows.pop(0))
            else:ret=0;self.error=18
        elif n=='FindClose':self.searches.pop(a(0),None);self.handles.pop(a(0),None)
        elif n=='ExitThread': uc.emu_stop();return
        elif n=='PostQuitMessage':self.calls.append((n,a(0)))
        elif n in ('Sleep','SystemIdleTimerReset'): pass
        else: raise AssertionError('Unimplemented CE API '+n)
        uc.reg_write(UC_ARM_REG_R0,ret&0xffffffff);uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
    def call(self, name, *args):
        self.uc.reg_write(UC_ARM_REG_SP,STACK+0x3f000);self.uc.reg_write(UC_ARM_REG_LR,STOP)
        for i,r in enumerate(REGS): self.uc.reg_write(r,args[i] if i<len(args) else 0)
        self.uc.emu_start(self.addr(name),STOP+4,count=12000000)
        assert self.uc.reg_read(UC_ARM_REG_PC)==STOP, 'Instruction limit reached'
        return self.uc.reg_read(UC_ARM_REG_R0)
    def request(self, path, method='GET', body=b'', headers=()):
        b=(method+' '+path+' HTTP/1.1\r\nHost: 192.168.1.2:8080\r\n').encode()
        if method=='POST' and not any(h.lower().startswith('content-length:') for h in headers):b+=f'Content-Length: {len(body)}\r\n'.encode()
        b+=b''.join(h.encode()+b'\r\n' for h in headers)+b'\r\n'+body
        return self.raw(b)
    def raw(self,b):
        self.input=b;self.output=bytearray();self.call('handleClient',7)
        out=bytes(self.output); assert out.startswith(b'HTTP/1.'), repr(out[:200])
        head,body=out.split(b'\r\n\r\n',1);return int(head.split()[1]),body

def run(base):
    results=[]
    def check(name, fn):
        m=Machine(base);fn(m);results.append(name)
    def url(route,extra=''):
        # Published paths are relative to the virtual root containing both disks.
        if '&path=' in extra:
            extra=extra.replace('&path=','&path=Hard%20Disk2%2Ffirmware',1)
            start=extra.index('&path=')+len('&path=Hard%20Disk2%2Ffirmware')
            if start<len(extra) and extra[start]!='&':extra=extra[:start]+'%2F'+extra[start:]
        return route+'?token='+TOKEN+extra
    def status(m,path,code,**kwargs):assert m.request(path,**kwargs)[0]==code
    def home(m):
        code,b=m.request(url('/'));assert code==200 and b'upload' in b.lower()
    check('Authenticated browser page',home)
    def listing(m):
        code,b=m.request(url('/list','&path='));assert code==200;assert b'hello.txt' in b and b'sub' in b
    check('Root listing uses real file enumeration',listing)
    def listing_failure(m):
        m.faults['enumeration']=True
        code,b=m.request(url('/list','&path='))
        assert code==403 and json.loads(b)['code']==5
    check('Directory enumeration failure is reported instead of a misleading empty listing',listing_failure)
    def download(m):
        code,b=m.request(url('/download','&path=hello.txt'));assert code==200 and b==m.contents[ROOT+'\\hello.txt']
    check('Binary download preserves NUL and CRLF',download)
    def upload(m):
        before=set(m.nodes);code,b=m.request(url('/upload','&path=sub&name=new.bin'),'POST',b'\0\x01new\r\n');assert code==200;assert m.contents[ROOT+'\\sub\\new.bin']==b'\0\x01new\r\n';assert set(m.nodes)==before|{ROOT+'\\sub\\new.bin'}
    check('Upload commits completed binary into requested directory',upload)
    def rename(m):
        status(m,url('/rename','&path=hello.txt&name=renamed.txt'),200,method='POST');assert ROOT+'\\hello.txt' not in m.nodes and ROOT+'\\renamed.txt' in m.nodes
    check('Rename within parent directory',rename)
    def delete(m):
        status(m,url('/delete','&path=hello.txt'),200,method='POST');assert ROOT+'\\hello.txt' not in m.nodes
    check('Delete selected file',delete)
    def mkdir(m):
        status(m,url('/mkdir','&path=sub&name=child'),200,method='POST');assert m.nodes[ROOT+'\\sub\\child']==16
    check('Create directory',mkdir)
    for route in ('/list','/download','/upload','/rename','/delete','/mkdir'):
        check('Unauthorized '+route,lambda m,r=route:status(m,r+'?path=hello.txt&name=x',403,method='POST' if r in ('/upload','/rename','/delete','/mkdir') else 'GET'))
    for value in ('../hello.txt','%2e%2e%2fhello.txt','%5cHard%20Disk%5cnk.bin','a%00b','%ff','%c0%af','a%2fb%2f..','a%5cb','a%3ab'):
        check('Reject invalid path '+value,lambda m,v=value:status(m,url('/download','&path='+v),400))
    def partial(m):
        m.recv_limit=7;m.send_limit=5
        code,_=m.request(url('/upload','&path=sub&name=fragment.bin'),'POST',b'0123456789'*10);assert code==200;assert m.contents[ROOT+'\\sub\\fragment.bin']==b'0123456789'*10
        code,b=m.request(url('/download','&path=sub/fragment.bin'));assert code==200 and b==b'0123456789'*10
    check('Fragmented socket receives and sends',partial)
    def existing(m):
        before=m.contents[ROOT+'\\hello.txt'];code,_=m.request(url('/upload','&path=&name=hello.txt'),'POST',b'overwrite');assert code in (409,500) and m.contents[ROOT+'\\hello.txt']==before
    check('Upload never overwrites existing file',existing)
    for value in ('-1','1\r\nContent-Length: 1','garbage'):
        check('Invalid length '+repr(value),lambda m,v=value:status(m,url('/upload','&path=&name=x'),400,method='POST',body=b'x',headers=('Content-Length: '+v,)))
    check('Oversized upload rejected',lambda m:status(m,url('/upload','&path=&name=x'),400,method='POST',headers=('Content-Length: 536870913',)))
    def abort(m):
        before=set(m.nodes);m.input=('POST '+url('/upload','&path=&name=incomplete')+' HTTP/1.1\r\nHost: x\r\nContent-Length: 20\r\n\r\nshort').encode();m.call('handleClient',7);assert set(m.nodes)==before
    check('Disconnected upload cleans temporary file',abort)
    def failure(m):
        before=set(m.nodes);m.faults['flush']=True;code,_=m.request(url('/upload','&path=&name=unflushed'),'POST',b'x');assert code>=400 and set(m.nodes)==before
    check('Flush failure does not publish upload',failure)
    def cancel(m):
        m.recv_limit=8;m.cancel_after=2;m.input=('POST '+url('/upload','&path=&name=cancelled')+' HTTP/1.1\r\nHost: x\r\nContent-Length: 20\r\n\r\n'+'x'*20).encode();m.call('handleClient',7);assert ROOT+'\\cancelled' not in m.nodes
    check('Cancellation stops incomplete request',cancel)
    check('Cross-origin mutation refused',lambda m:status(m,url('/delete','&path=hello.txt'),403,method='POST',headers=('Origin: http://attacker.example',)))
    check('Same-origin mutation accepted',lambda m:status(m,url('/mkdir','&path=&name=allowed'),200,method='POST',headers=('Origin: http://192.168.1.2:8080',)))
    def wrong_token(m):
        before=dict(m.nodes);status(m,'/delete?token='+('f'*32)+'&path=hello.txt',403,method='POST');assert m.nodes==before
    check('Wrong token cannot mutate files',wrong_token)
    def nonempty(m):
        m.nodes[ROOT+'\\sub\\child']=0;m.contents[ROOT+'\\sub\\child']=b'x';code,_=m.request(url('/delete','&path=sub'),'POST');assert code>=400 and ROOT+'\\sub\\child' in m.nodes
    check('Directory deletion is nonrecursive',nonempty)
    for route in ('/upload','/mkdir','/rename'):
        check('Reject invalid basename '+route,lambda m,r=route:status(m,url(r,'&path=hello.txt&name=..'),400,method='POST'))
    def japanese(m):
        code,_=m.request(url('/upload','&path=&name=%E6%97%A5%E6%9C%AC.bin'),'POST',b'UTF8');assert code==200 and m.contents[ROOT+'\\日本.bin']==b'UTF8'
        code,b=m.request(url('/list','&path='));assert code==200 and '日本.bin' in b.decode('utf8')
    check('UTF8 Japanese upload and listing',japanese)
    def volumes(m):
        code,b=m.request('/list?token='+TOKEN+'&path=');assert code==200;assert b'Hard Disk' in b and b'Hard Disk2' in b
    check('Virtual root lists only published disks',volumes)
    for path in ('Windows/nk.bin','Hard%20DiskExtra/file','Hard%20Disk2/../Windows/file','%2FHard%20Disk2/file'):
        check('Reject unpublished or escaping root '+path,lambda m,p=path:status(m,'/download?token='+TOKEN+'&path='+p,400))
    def hd(m):
        m.nodes['\\Hard Disk']=16;m.nodes['\\Hard Disk\\nk.bin']=0;m.contents['\\Hard Disk\\nk.bin']=b'ROM';code,b=m.request('/download?token='+TOKEN+'&path=Hard%20Disk%2Fnk.bin');assert code==200 and b==b'ROM'
    check('Hard Disk root binary download',hd)
    def shortwrite(m):
        before=set(m.nodes);m.faults['write_limit']=2;code,_=m.request(url('/upload','&path=&name=short'),'POST',b'12345');assert code>=400 and set(m.nodes)==before
    check('Short file write refuses publication and cleans temporary',shortwrite)
    def empty_upload(m):
        code,_=m.request(url('/upload','&path=&name=empty.bin'),'POST');assert code==200 and m.contents[ROOT+'\\empty.bin']==b''
    check('Zero-length upload creates empty file',empty_upload)
    def rename_existing(m):
        m.nodes[ROOT+'\\other.txt']=0;m.contents[ROOT+'\\other.txt']=b'untouched';code,_=m.request(url('/rename','&path=hello.txt&name=other.txt'),'POST');assert code==409 and m.contents[ROOT+'\\other.txt']==b'untouched' and ROOT+'\\hello.txt' in m.nodes
    check('Rename refuses existing destination',rename_existing)
    def empty_directory(m):
        status(m,url('/delete','&path=sub'),200,method='POST');assert ROOT+'\\sub' not in m.nodes
    check('Delete empty directory',empty_directory)
    for fault in ('write_fail','move'):
        def failed(m,f=fault):
            before=set(m.nodes);m.faults[f]=True;code,_=m.request(url('/upload','&path=&name=failed.bin'),'POST',b'payload');assert code>=400 and set(m.nodes)==before
        check('Failed upload '+fault+' cleans temporary',failed)
    def shutdown(m):
        m.putint('client',7);m.putint('listener',8);m.call('proc',9,2,0,0);m.call('proc',9,2,0,0)
        assert m.calls.count(('closesocket',7))==1 and m.calls.count(('closesocket',8))==1 and ('PostQuitMessage',0) in m.calls
        for name in ('client','listener'):assert struct.unpack('<I',m.uc.mem_read(m.addr(name),4))[0]==0xffffffff
        assert struct.unpack('<I',m.uc.mem_read(m.addr('stopFlag'),4))[0]==1
    check('Window destruction stops worker and closes both sockets',shutdown)
    for route in ('delete','rename'):
        for disk in ('Hard%20Disk','Hard%20Disk2'):
            def protect(m,r=route,d=disk):
                before=set(m.nodes);code,_=m.request('/'+r+'?token='+TOKEN+'&path='+d+'&name=oops','POST');assert code>=400 and set(m.nodes)==before
            check('Protect volume root '+route+' '+disk,protect)
    check('Reject transfer encoding',lambda m:status(m,url('/upload','&path=&name=x'),400,method='POST',headers=('Transfer-Encoding: chunked',)))
    check('Duplicate token rejected',lambda m:status(m,url('/list','&path=&token='+TOKEN),403))
    check('Duplicate path rejected',lambda m:status(m,url('/list','&path=&path=Hard%20Disk'),400))
    def nul_header(m):
        b=('GET '+url('/list','&path=')+' HTTP/1.1\r\nHost: x').encode()+b'\0evil\r\n\r\n';assert m.raw(b)[0]==400
    check('Embedded NUL in raw header rejected',nul_header)
    def poll_stop(m):
        m.call('serve',0)
        assert ('select',8,(0,250000)) in m.calls
        assert m.calls.count(('closesocket',8))==1
        assert ('FreeLibrary',44) in m.calls
    check('Listener polls and stops without blocking accept',poll_stop)
    def drain(m):
        m.input=b'x'*100000
        m.call('finishClient',7)
        assert ('shutdown',7,1) in m.calls
        assert not any(c[0]=='setsockopt' for c in m.calls)
        assert 0<len(m.input)<100000 and 100000-len(m.input)<=65536
        assert not any(c[0]=='closesocket' for c in m.calls)
    check('Response shutdown drains a bounded amount of unread body',drain)
    def long_name(m):
        name='日'*100+'.bin'
        code,_=m.request(url('/upload','&path=&name='+quote(name)), 'POST', b'long')
        assert code==200 and m.contents[ROOT+'\\'+name]==b'long'
        assert not any(c[0]=='setsockopt' for c in m.calls)
    check('Long Japanese URL and upload timeout',long_name)
    def idle(m):
        m.input=b'';m.call('handleClient',7)
        assert m.ticks>=2000 and not m.output
        assert not any(c[0]=='recv' for c in m.calls)
    check('Idle header connection expires without unsupported socket options',idle)
    def stalled_body(m):
        before=set(m.nodes)
        m.input=('POST '+url('/upload','&path=&name=stalled.bin')+' HTTP/1.1\r\nHost: x\r\nContent-Length: 20\r\n\r\nshort').encode()
        m.call('handleClient',7)
        assert m.ticks>=15000 and set(m.nodes)==before
    check('Stalled nonblocking upload expires and removes temporary file',stalled_body)
    def accepted(m):
        m.faults['accept_ready']=True;m.faults['recv_wouldblock']=True
        m.input=b'GET / HTTP/1.1\r\nHost: x\r\n\r\n'
        m.call('serve',0)
        assert ('ioctlsocket',7) in m.calls
        assert bytes(m.output).startswith(b'HTTP/1.1 200')
        assert m.calls.count(('closesocket',7))==1
        assert not any(c[0]=='setsockopt' for c in m.calls)
    check('Accepted nonblocking connection retries WSAEWOULDBLOCK and serves browser',accepted)
    return results

if __name__=='__main__':
    checks=[]
    for base in (BASE,0x210000):
        for name in run(base):print(f'PASS {base:#x} {name}');checks.append({'base':hex(base),'name':name})
    report={'passed':len(checks),'checks':checks,'sha256':hashlib.sha256((HERE/'generated/WebFiles.exe').read_bytes()).hexdigest(),'limitations':'Simulated CE APIs, filesystem and sockets; no real MET802 networking or storage verification.'}
    (HERE/'generated/test-report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    print(f'{len(checks)} checks passed; actual ARM PE at two load addresses; physical device untested')
