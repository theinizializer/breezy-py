"""RayNeo Desktop v5 local extension. NWU quaternions use (x,y,z,w)."""
import math
from collections import deque
from .imu import ImuDriver, _eus_to_nwu

I=(0.,0.,0.,1.)
mul=ImuDriver._quat_multiply
inv=ImuDriver._quat_conjugate
unit=ImuDriver._quat_normalize
rad=math.radians
deg=math.degrees

def clip(v,a,b):
    return min(b,max(a,v))

def dot(a,b):
    return sum(i*j for i,j in zip(a,b))

def close_to(q,ref):
    return q if dot(q,ref)>=0 else tuple(-v for v in q)

def distance(a,b):
    return 2*math.acos(clip(abs(dot(a,b)),0.,1.))

def blend(a,b,t):
    b=close_to(b,a)
    half=math.acos(clip(dot(a,b),0.,1.))
    if half < .001:
        return unit(tuple(x+t*(y-x) for x,y in zip(a,b)))
    s=math.sin(half)
    left,right=math.sin((1-t)*half)/s,math.sin(t*half)/s
    return unit(tuple(i*left+j*right for i,j in zip(a,b)))

def yaw_q(theta):
    return (0.,0.,math.sin(theta/2),math.cos(theta/2))

def angles(q):
    x,y,z,w=q
    return (math.atan2(2*(w*z+x*y),1-2*(z*z+y*y)),
            math.asin(clip(2*(w*y-z*x),-1.,1.)),
            math.atan2(2*(w*x+z*y),1-2*(x*x+y*y)))

def quat(y,p,r):
    return mul(mul(yaw_q(y),(0.,math.sin(p/2),0.,math.cos(p/2))),
               (math.sin(r/2),0.,0.,math.cos(r/2)))

class Drift:
    """Estimate only very slow yaw from a stationary window. Never calibrate during motion."""
    def __init__(self):
        self.rate=0.
        self.offset=0.
        self.message='In attesa di una pausa stabile'
        self.window=[]
        self.manual=False
        self.last_good=None

    def calibrate(self):
        self.manual=True
        self.window.clear()
        self.message='Tieni fermi gli occhiali per 6 secondi'

    def reset(self):
        self.__init__()

    def step(self,q,t,dt,enabled):
        if not enabled:
            self.window.clear()
            return mul(yaw_q(-self.offset),q)
        if self.last_good is not None and not self.manual and t-self.last_good>120:
            self.rate*=math.exp(-dt/45)
        self.offset+=dt*self.rate
        if not self.window or t-self.window[-1][0] >= .04:
            if not self.window:
                self.origin=q
            y,p,r=angles(unit(mul(q,inv(self.origin))))
            manual=self.manual
            if abs(deg(y))>(1.2 if manual else .33) or deg(math.hypot(p,r))>(.14 if manual else .055):
                if manual:
                    self.message='Movimento rilevato. Ripeti la calibrazione.'
                    self.manual=False
                self.window.clear()
            else:
                self.window.append((t,y))
                elapsed=t-self.window[0][0]
                if elapsed >= (6 if manual else 4) and len(self.window)>20:
                    mt=sum(v[0] for v in self.window)/len(self.window)
                    my=sum(v[1] for v in self.window)/len(self.window)
                    slope=sum((a-mt)*(b-my) for a,b in self.window)/sum((a-mt)**2 for a,b in self.window)
                    rms=math.sqrt(sum((b-my-(a-mt)*slope)**2 for a,b in self.window)/len(self.window))
                    if abs(deg(slope))<(.18 if manual else .065) and deg(rms)<(.04 if manual else .016):
                        self.rate=slope if manual else self.rate+.35*(slope-self.rate)
                        self.last_good=t
                        self.message='Calibrazione completata' if manual else 'Stima automatica aggiornata'
                    elif manual:
                        self.message='Misura instabile. Riprova con gli occhiali fermi.'
                    self.window.clear()
                    self.manual=False
        return unit(mul(yaw_q(-self.offset),q))

class Tracker:
    def __init__(self):
        self.drift=Drift()
        self.center=None
        self.previous=None
        self.last_time=None
        self.reset_pose()
        self.hz=0.
        self.periods=deque(maxlen=120)
        self.recenters=0

    def reset_pose(self):
        self.origin=I
        self.anchor=I
        self.following=False
        self.history=deque(maxlen=3)

    def recenter(self):
        self.center=None
        self.recenters+=1

    def feed(self, rotation,t,cfg):
        if not .90 < math.hypot(*rotation) < 1.1 or not math.isfinite(t): return False
        if self.last_time is not None and t<=self.last_time: return False
        dt=t-self.last_time if self.last_time is not None else 1/120
        if dt>.15:
            self.center=None
            self.drift.window.clear()
            self.previous=None
            dt=1/120
        self.last_time=t
        self.periods.append(dt)
        self.hz=len(self.periods)/sum(self.periods)
        pitch=cfg['pitch_adjustment_degrees'] if cfg['use_pitch_adjustment_override'] else -14.
        raw=unit(mul(_eus_to_nwu(*rotation),ImuDriver._euler_pitch_quat(pitch)))
        if self.previous is not None:
            raw=close_to(raw,self.previous)
        self.previous=raw
        q=self.drift.step(raw,t,dt,cfg['compensate_drift'])
        if self.center is None:
            self.center=q
            self.reset_pose()
        rel=unit(mul(inv(self.center),q))
        if (cfg['neck_saver_horizontal_multiplier']!=1. or cfg['neck_saver_vertical_multiplier']!=1.
            or cfg['invert_x'] or cfg['invert_y'] or cfg['invert_z']):
            y,p,r=angles(rel)
            rel=quat(y*cfg['neck_saver_horizontal_multiplier']*(-1 if cfg['invert_z'] else 1),
                     p*cfg['neck_saver_vertical_multiplier']*(-1 if cfg['invert_y'] else 1),
                     -r if cfg['invert_x'] else r)
        # Adaptive low-pass: damp small jitter, minimize latency while turning.
        delta=distance(self.origin,rel)
        zone=rad(cfg['dead_zone_threshold_deg'])
        if delta>zone:
            tau=.002+.020/(1+(deg(delta)/.09)**2)
            self.origin=blend(self.origin,rel,(1-math.exp(-dt/tau))*(1-zone/delta))
        follow=cfg['follow']
        if follow:
            err=unit(mul(inv(self.anchor),self.origin))
            y,p,r=angles(err)
            target=quat(y if cfg['smooth_follow_track_yaw'] else 0.,
                        p if cfg['smooth_follow_track_pitch'] else 0.,
                        r if cfg['smooth_follow_track_roll'] else 0.)
            arc=distance(I,target)
            threshold=rad(cfg['threshold'])
            if arc>threshold: self.following=True
            if arc<max(rad(.04),threshold*.12): self.following=False
            if self.following:
                gain=1-math.exp(-dt/(cfg['response_ms']*.001))
                self.anchor=unit(mul(self.anchor,blend(I,target,gain)))
        else:
            self.following=False
            self.anchor=blend(self.anchor,I,1-math.exp(-dt/.055))
            if distance(self.anchor,I)<.00001: self.anchor=I
        view=unit(mul(inv(self.anchor),self.origin))
        self.history.appendleft((t,self.origin,view))
        return True
