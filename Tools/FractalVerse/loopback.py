"""Private test UDP relay through the WSL stdio pipe. Preserve one socket per UE client."""
import os, selectors, socket, struct, subprocess, sys, threading
from pathlib import Path

def send(out, port, data):
    out.write(struct.pack("!HH",port,len(data))+data)
    out.flush()

def recv(stream):
    h=stream.read(4)
    if not h: raise EOFError
    port,n=struct.unpack("!HH",h)
    return port,stream.read(n)

if sys.platform=="linux":
    peers={}
    sel=selectors.DefaultSelector()
    def read(n):
        buf=b""
        while len(buf)<n:
            chunk=os.read(0,n-len(buf))
            if not chunk: raise EOFError
            buf+=chunk
        return buf
    sel.register(0,selectors.EVENT_READ)
    try:
        while True:
            for key,_ in sel.select():
                if key.fd==0:
                    port,n=struct.unpack("!HH",read(4))
                    data=read(n)
                    if port not in peers:
                        if len(peers)>=128: continue
                        s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
                        s.connect(("127.0.0.1",17883))
                        sel.register(s,selectors.EVENT_READ,port)
                        peers[port]=s
                    try: peers[port].send(data)
                    except ConnectionRefusedError: pass
                else:
                    try: send(sys.stdout.buffer,key.data,key.fileobj.recv(65535))
                    except ConnectionRefusedError: pass
    except (EOFError,BrokenPipeError): pass
else:
    sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1",17883))
    with subprocess.Popen(["wsl.exe","-d","Ubuntu","--exec","python3","-I",Path(__file__).name],
            cwd=Path(__file__).parent,stdin=subprocess.PIPE,stdout=subprocess.PIPE,creationflags=subprocess.CREATE_NO_WINDOW) as proc:
        def responses():
            try:
                while True:
                    port,data=recv(proc.stdout)
                    sock.sendto(data,("127.0.0.1",port))
            except EOFError: sock.close()
        threading.Thread(target=responses,daemon=True).start()
        while True:
            try: data,addr=sock.recvfrom(65535)
            except ConnectionResetError: continue
            send(proc.stdin,addr[1],data)
