import os,math,unittest,struct,tempfile
from functools import reduce
from operator import xor
from core.tracking import Tracker,I,angles,distance,quat,rad,deg
from core.breezy_shm import frame,Writer
from daemon import DEFAULTS,valid

def ray(y,p=0,r=0):
    x,y,z,w=quat(rad(y),rad(p),rad(r))
    return (-y,z,-x,w)

class TestTracking(unittest.TestCase):
    def setUp(self):
        self.cfg=dict(DEFAULTS,threshold=6,use_pitch_adjustment_override=True,pitch_adjustment_degrees=0.)
        self.tr=Tracker()
        self.t=0.
    def feed(self,y,p=0,r=0,n=1):
        for i in range(n):
            self.t+=1/120
            self.assertTrue(self.tr.feed(ray(y,p,r),self.t,self.cfg))
    def test_follow(self):
        self.feed(0)
        self.feed(4,n=100)
        self.assertAlmostEqual(distance(self.tr.anchor,I),0)
        self.feed(20,n=120)
        self.assertLess(deg(distance(self.tr.history[0][2],I)),1.0)
        self.assertAlmostEqual(deg(distance(self.tr.origin,I)),20,places=2)
        self.cfg['follow']=False
        self.feed(20,n=90)
        self.assertAlmostEqual(deg(distance(self.tr.history[0][2],I)),20,places=2)
    def test_axes(self):
        self.feed(0)
        self.feed(0,r=20,n=100)
        self.assertAlmostEqual(distance(self.tr.anchor,I),0)
        self.feed(0,p=18,n=120)
        self.assertGreater(deg(angles(self.tr.anchor)[1]),16)
    def test_bad_samples_and_sign(self):
        self.feed(30)
        self.assertFalse(self.tr.feed((0,0,0,0),self.t+1,self.cfg))
        self.assertFalse(self.tr.feed((0,float('nan'),0,0),self.t+1,self.cfg))
        self.assertFalse(self.tr.feed(ray(32),self.t,self.cfg))
        self.assertTrue(self.tr.feed(tuple(-v for v in ray(30)),self.t+.008,self.cfg))
        self.assertAlmostEqual(distance(self.tr.origin,I),0)
    def test_center(self):
        self.feed(0)
        self.feed(70,20,n=32)
        self.tr.recenter()
        self.feed(70,20)
        self.assertLess(distance(self.tr.origin,I),1e-6)
        self.assertLess(distance(self.tr.anchor,I),1e-6)
    def test_real_motion(self):
        for i in range(1200): self.feed(i*.003)
        self.assertAlmostEqual(self.tr.drift.rate,0)
        self.tr.drift.calibrate()
        self.feed(5)
        self.feed(12,n=20)
        self.assertFalse(self.tr.drift.manual)
        self.assertAlmostEqual(self.tr.drift.rate,0)
    def test_drift(self):
        for i in range(4800): self.feed(i*.04/120)
        residual=deg(distance(self.tr.origin,I))
        print(f'Synthetic yaw drift 40 s at 0.04 deg/s: 1.6 -> {residual:.3f} degrees')
        self.assertLess(residual,.55)
        self.assertAlmostEqual(deg(self.tr.drift.rate),.04,delta=.003)
    def test_cal(self):
        self.tr.drift.calibrate()
        for i in range(780): self.feed(i*.05/120)
        self.assertFalse(self.tr.drift.manual)
        self.assertAlmostEqual(deg(self.tr.drift.rate),.05,places=4)
    def test_file(self):
        for i in range(30): self.feed(i*.1)
        data=frame(self.tr.history,True,True)
        self.assertEqual(len(data),186)
        self.assertEqual(data[0:2],bytes([5,1]))
        self.assertEqual(data[36],1)
        self.assertEqual(reduce(xor,data[113:]),0)
        a,b,c,d=struct.unpack_from('<4f',data,169)
        self.assertTrue(a>b>c)
        self.assertNotEqual(data[121:137],data[137:153])
        with tempfile.TemporaryDirectory() as td:
            path=td+'/imu'
            w=Writer(path)
            ino=os.stat(path).st_ino
            w.write(data)
            w.close()
            self.assertEqual(ino,os.stat(path).st_ino)
            with open(path,'rb') as h: self.assertEqual(h.read()[1],0)
    def test_filter(self):
        self.assertEqual(valid(dict(threshold=-1,response_ms=5000,foo=True)),dict(threshold=1,response_ms=800))
if __name__=='__main__': unittest.main()
