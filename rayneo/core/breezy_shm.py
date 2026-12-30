"""RayNeo v5 protocol writer. Keep the inode stable for KWin's file watcher."""
import os,stat,struct,time,fcntl
from functools import reduce
from operator import xor
from .tracking import I

PATH='/dev/shm/breezy_desktop_imu'
HEADER=struct.Struct('<BB4f2IffBB')
POSE=struct.Struct('<B16f3fQ16f')
assert HEADER.size+POSE.size+1==186

def frame(history,follow,enabled,epoch_ms=None):
    if epoch_ms is None: epoch_ms=time.time_ns()//1000000
    rows=list(history)
    if not rows: rows=[(0.,I,I)]
    while len(rows)<3:
        t,origin,view=rows[-1]
        rows.append((t-1/120,origin,view))
    # Relative times remain precise even in a long running session.
    ref=rows[0][0]
    gap=max(1,round((ref-rows[1][0])*1000))
    prior=max(gap+1,round((ref-rows[2][0])*1000))
    stamps=(1000.,1000.-gap,1000.-prior,0.)
    def poses(index):
        return tuple(v for row in rows for v in row[index])+stamps
    header=HEADER.pack(5,enabled,0,0,0,0,1920,1080,43.,.05,0,0)
    payload=POSE.pack(follow,*poses(1),0.,0.,0.,epoch_ms,*poses(2))
    data=header+payload
    return data+bytes([reduce(xor,data[113:185])])

class Writer:
    def __init__(self,path=PATH):
        self.fd=os.open(path,os.O_WRONLY|os.O_CREAT|os.O_NOFOLLOW|os.O_CLOEXEC|os.O_NONBLOCK,0o600)
        info=os.fstat(self.fd)
        if not stat.S_ISREG(info.st_mode) or info.st_uid!=os.getuid() or info.st_nlink!=1:
            os.close(self.fd)
            raise PermissionError('File sensore occupato o non valido')
        fcntl.flock(self.fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
        os.fchmod(self.fd,0o600)
        os.ftruncate(self.fd,186)
        self.active=False
        self.off()
    def write(self,data):
        if os.pwrite(self.fd,data,0)!=186: raise OSError('Incomplete IMU write')
        self.active=bool(data[1])
    def off(self):
        self.write(frame([],False,False))
    def close(self):
        self.off()
        os.close(self.fd)
