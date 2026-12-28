# The PC side of docs/AMIGA_NETPLAY.md: answers each frame's datagram and checks its state hash.
import socket,struct,sys
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.bind(('127.0.0.1',19777));s.settimeout(1);n=0;H={}
import time;e=time.time()+float(sys.argv[1])
while time.time()<e:
    try:b,a=s.recvfrom(2048)
    except socket.timeout:continue
    m,f,h,_=struct.unpack('>4I',b);H[f]=h;n+=1;s.sendto(struct.pack('>4I',m,f,h,f^h),a)
ref=open(sys.argv[2],'rb').read()
print('PC server: frames received',n,', state hashes equal to the PC\'s own match:',sum(ref[f*8+4:f*8+8]==struct.pack('>I',h) for f,h in H.items()),'of',len(H))
