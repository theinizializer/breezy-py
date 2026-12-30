#include "sensor.cpp"
#include <cassert>
#include <cstdio>
int main(){
    for (int axis=0;axis<3;++axis) {
        Pose p;
        double t=0; float q[4]={};
        unsigned char packet[64]={0x99,0x65};
        assert(p.sample(packet,12,q,&t)==0);
        auto feed=[&](unsigned idx,float rate){
            auto tick=uint32_t(idx*2-300);
            std::memcpy(packet+40,&tick,4);
            std::memcpy(packet+16+axis*4,&rate,4);
            return p.sample(packet,64,q,&t);};
        float a=9.81f;
        std::memcpy(packet+4+axis*4,&a,4);
        for(unsigned i=0;i<500;i++)feed(i,.375f);
        assert(std::abs(q[3]-1.)<1e-5);
        for(unsigned i=500;i<1000;i++)assert(feed(i,90.375f)==1);
        assert(std::abs(q[axis]-std::sqrt(.5))<1e-5&&std::abs(q[3]-std::sqrt(.5))<1e-5);
        assert(std::abs(t-2.)<.0001);
        for(unsigned i=1000;i<1500;i++)assert(feed(i,-89.625f)==1);
        assert(std::abs(q[3]-1.)<1e-5 && std::abs(q[axis])<1e-5);
        assert(feed(1500,NAN)==0);
        assert(feed(1501,10000.)==0);
        printf("IMU OK, asse %d, zero, +90, -90, timestamp e dati non validi\n",axis);
    }
}
