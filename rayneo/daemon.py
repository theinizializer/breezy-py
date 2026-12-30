#!/usr/bin/python3
"""RayNeo Desktop v5 for Breezy KWin. Private user socket, one sensor owner."""
import ctypes, json, os, math, signal, socket, struct, sys, threading, time, tempfile
from pathlib import Path
from core.imu import VID,PID,POLL_HZ
from core.tracking import Tracker,clip,deg
from core.breezy_shm import Writer,frame

configdir=Path(os.environ.get('XDG_CONFIG_HOME') or Path.home()/'.config')/'rayneo-desktop'
prefs=configdir/'breezy-local.json'
DEFAULTS=dict(follow=True,threshold=28,response_ms=210,compensate_drift=True,
    smooth_follow_track_yaw=True,smooth_follow_track_pitch=True,smooth_follow_track_roll=False,
    invert_x=False,invert_y=False,invert_z=False,use_pitch_adjustment_override=False,
    pitch_adjustment_degrees=-14.,neck_saver_horizontal_multiplier=1.,
    neck_saver_vertical_multiplier=1.,dead_zone_threshold_deg=0.)
LIMITS={'threshold':(1,45),'response_ms':(70,800),'pitch_adjustment_degrees':(-20,20),
    'neck_saver_horizontal_multiplier':(1,2.5),'neck_saver_vertical_multiplier':(1,2.5),
    'dead_zone_threshold_deg':(0,5)}

def valid(values):
    out={}
    for k,v in values.items():
        if k not in DEFAULTS: continue
        if k in LIMITS:
            if type(v) in (float,int) and math.isfinite(v): out[k]=clip(v,*LIMITS[k])
        elif type(v) is bool: out[k]=v
    return out

def load_config():
    cfg=DEFAULTS.copy()
    try:
        if prefs.exists():
            cfg.update(valid(json.loads(prefs.read_text())))
        else:
            old=json.loads((configdir/'config.json').read_text())
            cfg['follow']=old.get('mode','follow')=='follow'
    except (OSError,ValueError,AttributeError): pass
    return cfg

def save_config(cfg):
    configdir.mkdir(mode=0o700,parents=True,exist_ok=True)
    with tempfile.NamedTemporaryFile(mode='w',dir=configdir,delete=False) as f:
        json.dump(cfg,f,indent=2)
    os.replace(f.name,prefs)

class RayNeo:
    def __init__(self):
        self.lock=threading.RLock()
        self.stopping=threading.Event()
        self.reset=threading.Event()
        self.cfg=load_config()
        self.tr=Tracker()
        self.writer=Writer()
        self.enabled=False
        self.last=0.
        self.test_end=0.
        self.status='In attesa degli occhiali'
        self.count=0
        self.invalid=0
        self.issue=''
        self.last_node=''
        self.changes=[]
        self.first_request=True
        self.ready_reported=False
    def connected(self):
        return bool(self.last) and time.monotonic()-self.last<.45
    def activate(self,value,seconds=0):
        self.test_end=0.
        if value and not self.connected(): return False
        if value and not self.enabled: self.tr.recenter()
        self.enabled=value
        if seconds: self.test_end=time.monotonic()+seconds
        if not value: self.writer.off()
        return True
    def state(self):
        ok=self.connected()
        return dict(connected_device_brand='RayNeo' if ok else '',connected_device_model='Glass' if ok else '',
          connected_device_full_distance_cm=254.,connected_device_full_size_cm=200.11,
          connected_device_pose_has_position=False,connected_device_possible_imu_misalignment=True,
          breezy_desktop_smooth_follow_enabled=self.cfg['follow'],driver='RayNeo Desktop v5 · locale',
          status=self.status,usb_changes=len(self.changes),last_usb_issue=self.issue,connected=ok,enabled=self.enabled,streaming=self.writer.active,
          hz=round(self.tr.hz,1) if ok else 0.,samples=self.count,invalid=self.invalid,
          drift=round(deg(self.tr.drift.rate)*60,3),calibrating=self.tr.drift.manual,
          calibration=self.tr.drift.message,recenters=self.tr.recenters,following=self.tr.following)
    def dispatch(self,method,data):
        with self.lock:
            if method=='retrieve_driver_state':
                if self.first_request:
                    print('Prima richiesta di stato ricevuta')
                    self.first_request=False
                return self.state()
            if method=='retrieve_config':
                return dict(self.cfg,disabled=False,output_mode='external_only',
                    external_mode=['breezy_desktop'] if self.enabled else [])
            if method=='reset_driver':
                self.activate(False)
                self.reset.set()
                return True
            if method=='test_10s':
                if self.enabled: return False
                return self.activate(True,10)
            before=self.cfg.copy()
            if method=='write_config':
                self.cfg.update(valid(data))
                if 'external_mode' in data:
                    mode=data['external_mode']
                    on=(mode=='breezy_desktop' or mode==['breezy_desktop']) and not data.get('disabled')
                    if on!=self.enabled and not self.activate(on): return False
                if any(self.cfg[k]!=before[k] for k in ('pitch_adjustment_degrees','use_pitch_adjustment_override')):
                    self.tr.recenter()
            elif method=='write_control_flags':
                if data.get('recenter_screen'): self.tr.recenter()
                if data.get('calibrate_drift') and self.connected(): self.tr.drift.calibrate()
                if data.get('clear_drift'):
                    self.tr.drift.reset()
                    self.tr.recenter()
                if data.get('toggle_breezy_desktop_smooth_follow'): self.cfg['follow']=not self.cfg['follow']
                if 'enable_breezy_desktop_smooth_follow' in data:
                    self.cfg['follow']=bool(data['enable_breezy_desktop_smooth_follow'])
                if 'breezy_desktop_follow_threshold' in data:
                    self.cfg.update(valid(dict(threshold=data['breezy_desktop_follow_threshold'])))
                self.cfg.update(valid(data))
            else: return False
            if not self.cfg['compensate_drift'] and before['compensate_drift']:
                self.tr.drift.manual=False
                self.tr.drift.window.clear()
            if self.cfg!=before: save_config(self.cfg)
            return True

    def serve(self,server):
        server.settimeout(.2)
        while not self.stopping.is_set():
            try:
                conn,_=server.accept()
                with conn:
                    conn.settimeout(.25)
                    _,uid,_=struct.unpack('3i',conn.getsockopt(socket.SOL_SOCKET,socket.SO_PEERCRED,12))
                    if uid!=os.getuid(): continue
                    data=b''
                    while b'\n' not in data and len(data)<16384:
                        b=conn.recv(4096)
                        if not b: break
                        data+=b
                    if not data: continue
                    msg=json.loads(data.split(b'\n')[0])
                    if not isinstance(msg,dict) or not isinstance(msg.get('data',{}),dict): continue
                    response=self.dispatch(msg.get('method'),msg.get('data',{}))
                    conn.sendall(json.dumps(response,ensure_ascii=False).encode()+b'\n')
            except (TimeoutError,BrokenPipeError,ConnectionResetError): pass
            except Exception as e: print('IPC:',str(e)[:120],file=sys.stderr)

    def poll(self):
        sensor=ctypes.CDLL(str(Path(__file__).resolve().with_name('libRayNeoArm.so')))
        sensor.rn_open.argtypes=[]
        sensor.rn_close.argtypes=[]
        sensor.rn_close.restype=None
        sensor.rn_read.argtypes=[ctypes.POINTER(ctypes.c_float),ctypes.POINTER(ctypes.c_double)]
        rc=sensor.rn_open()
        if rc!=0:
            errors={-3:'Permessi USB insufficienti',-4:'Dispositivo USB disconnesso o non accessibile',
                    -5:'Interfaccia USB del sensore assente',-6:'Sensore occupato da un altro programma',
                    -7:'Il sensore non risponde al comando USB'}
            raise RuntimeError(errors.get(rc,f'Errore apertura sensore USB ({rc})'))
        try:
            rot=(ctypes.c_float*4)()
            stamp=ctypes.c_double()
            start=time.monotonic()
            next_tick=0.
            with self.lock:
                self.tr=Tracker()
                self.status='Tieni fermi gli occhiali per un secondo'
            while not self.stopping.is_set() and not self.reset.is_set():
                rc=sensor.rn_read(rot,ctypes.byref(stamp))
                now=time.monotonic()
                if rc<0: raise RuntimeError(f'Sensore scollegato o errore USB ({rc})')
                if rc==0 and now-start>1.3 and not self.last:
                    self.status='USB rilevata, nessun dato. Verifica che gli occhiali siano attivi.'
                with self.lock:
                    if rc==1 and stamp.value>=next_tick:
                        next_tick=(next_tick if stamp.value-next_tick < 1/POLL_HZ else stamp.value)+1/POLL_HZ
                        if self.tr.feed(rot,stamp.value,self.cfg):
                            self.last=now
                            self.count+=1
                            self.status='Sensore connesso'
                            if not self.ready_reported:
                                self.ready_reported=True
                                print('Primi dati validi dal sensore')
                            if self.enabled and len(self.tr.history)==3:
                                self.writer.write(frame(self.tr.history,self.cfg['follow'],True))
                        else: self.invalid+=1
                    if now-max(start,self.last)>2.8: raise RuntimeError('USB rilevata ma mancano i dati. Verifica lo standby degli occhiali.')
        finally:
            with self.lock:
                self.activate(False)
                self.last=0.
            sensor.rn_close()

    def publish(self):
        # Keep a coherent and short-lived panel snapshot in the user's tmpfs.
        # The socket still handles all commands. Never write sensor samples.
        report=Path(os.environ['XDG_RUNTIME_DIR'])/'rayneo-desktop'/'panel-v2.json'
        tmp=report.with_name('.panel-v2-%d'%os.getpid())
        warned=False
        try:
            while not self.stopping.is_set():
                try:
                    with self.lock:
                        payload={'schema':2,'pid':os.getpid(),'ts':time.monotonic(),
                            'state':self.state(),'config':self.dispatch('retrieve_config',{})}
                    data=json.dumps(payload,ensure_ascii=False,allow_nan=False).encode('utf-8')
                    fd=os.open(tmp,os.O_WRONLY|os.O_CREAT|os.O_TRUNC|os.O_NOFOLLOW|os.O_CLOEXEC,0o600)
                    with os.fdopen(fd,'wb') as f:f.write(data)
                    os.replace(tmp,report)
                    warned=False
                except (OSError,ValueError) as err:
                    if not warned: print('Stato del pannello:',str(err)[:160],file=sys.stderr)
                    warned=True
                self.stopping.wait(.2 if self.connected() else .4)
        finally:
            for path in (tmp,report):
                try:path.unlink(missing_ok=True)
                except OSError:pass

    def watchdog(self):
        while not self.stopping.wait(.06):
            with self.lock:
                if self.enabled and (not self.connected() or (self.test_end and time.monotonic()>=self.test_end)):
                    self.activate(False)
    def run(self,server):
        pub=threading.Thread(target=self.publish,daemon=True)
        pub.start()
        threading.Thread(target=self.serve,args=(server,),daemon=True).start()
        threading.Thread(target=self.watchdog,daemon=True).start()
        try:
            while not self.stopping.is_set():
                self.reset.clear()
                now=time.monotonic()
                node,access=usb_info()
                self.changes=[t for t in self.changes if now-t<45]
                if node and self.last_node and self.last_node!=node: self.changes.append(now)
                if node: self.last_node=node
                self.ready_reported=False
                try:
                    if not node:
                        self.status='Collega gli occhiali RayNeo'
                    elif not access:
                        self.status='RayNeo rilevati, permessi USB insufficienti. Ricollega dopo l’accesso a KDE.'
                    else:
                        self.status='Connessione al sensore…'
                        self.poll()
                except Exception as ex:
                    self.status=str(ex)[:140]
                    if self.issue!=self.status:
                        self.issue=self.status
                        print(self.status,file=sys.stderr)
                if len(self.changes)>=2 and not self.connected():
                    self.status='Collegamento USB intermittente. Controlla standby e alimentazione.'
                if not self.reset.is_set(): self.stopping.wait(1.0)
        finally:
            self.stopping.set()
            pub.join(timeout=1.)
            self.writer.close()

def usb_info():
    for path in Path('/sys/bus/usb/devices').glob('*/idVendor'):
        try:
            d=path.parent
            if int(path.read_text(),16)!=VID or int((d/'idProduct').read_text(),16)!=PID: continue
            node=Path('/dev/bus/usb')/('%03d'%int((d/'busnum').read_text()))/('%03d'%int((d/'devnum').read_text()))
            return str(node), os.access(node,os.R_OK | os.W_OK)
        except (OSError,ValueError): continue
    return '',False

def main():
    if os.environ.get('LISTEN_PID')!=str(os.getpid()) or os.environ.get('LISTEN_FDS')!='1':
        raise SystemExit('Avvia tramite rayneo-desktop.socket')
    server=socket.socket(fileno=3)
    print('Avvio servizio RayNeo Desktop ARM64')
    app=RayNeo()
    for sig in (signal.SIGINT,signal.SIGTERM):
        signal.signal(sig,lambda *_:app.stopping.set())
    app.run(server)

if __name__=='__main__': main()
