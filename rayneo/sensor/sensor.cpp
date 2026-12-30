// RayNeo Desktop v5, ARM64 backend. Protocol from verncat's RayneoApi.cpp
// (MIT, see LICENSE-verncat). A single synchronous reader owns the IMU.
#include <libusb-1.0/libusb.h>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <array>
using Vec=std::array<double,3>;
static double norm(Vec a){return std::hypot(a[0],a[1],a[2]);}
static Vec cross(Vec a, Vec b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
static Vec operator*(Vec v,double scale){for(auto &x:v)x*=scale;return v;}
static Vec operator+(Vec v,Vec w){for(int i=0;i<3;i++)v[i]+=w[i];return v;}
template<class T> T readLE(const unsigned char *p){
    static_assert(__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);
    T v;std::memcpy(&v,p,sizeof v);return v;
}
struct Pose {
    Vec xyz{}, bias{}, sum{}, gravity{}, accsum{};
    double w=1, elapsed=0, g=0;
    uint32_t last=0;
    unsigned count=0,still=0;
    bool initial=true;
    int sample(const unsigned char *buf,int length,float *out,double *t){
        if(length!=64 || buf[0]!=0x99 || buf[1]!=0x65)return 0;
        Vec rate{},a{};
        for(int i=0;i<3;i++){
            rate[i]=readLE<float>(buf+16+4*i);
            a[i]=readLE<float>(buf+4+4*i);
            if(!std::isfinite(rate[i])||std::abs(rate[i])>3000||!std::isfinite(a[i])||std::abs(a[i])>1e5)return 0;
        }
        const uint32_t tick=readLE<uint32_t>(buf+40),diff=tick-last;
        double dt=count && diff>0 && diff<=15 ? diff*.001 : .002;
        if(diff>=500 && diff<=10000)dt=diff*.000001;
        last=tick; ++count; elapsed+=dt;
        if(initial){
            if(norm(rate)<.7){sum=sum+rate;accsum=accsum+a;++still;}
            else {sum={};accsum={};still=0;}
            if(still>=300){
                bias=sum*(1./still);g=norm(accsum)/still;
                if(g>1e-5)gravity=accsum*(1./(still*g));
                initial=false;
            }else if(elapsed<1.1 && count<550)return 0;
            else {initial=false;g=norm(a);if(g>1e-5)gravity=a*(1./g);}
        }
        Vec omega=(rate+bias*(-1))*(3.141592653589793/180.);
        // Only correct tilt when the measured acceleration is close to 1 g.
        const double mag=norm(a);
        if(g>1e-5 && std::abs(mag-g)<g*.08 && norm(omega)<.45){
            const Vec u=cross(xyz,gravity)*2.;
            const Vec expected=gravity+u*(-w)+cross(xyz,u);
            Vec err=cross(a*(1./mag),expected);
            if(norm(err)<.18)omega=omega+err*.38;
        }
        const double speed=norm(omega),half=speed*dt*.5;
        const Vec v=omega*(speed>1e-10?std::sin(half)/speed:dt*.5);
        const double c=std::cos(half);
        const double nw=w*c-(v[0]*xyz[0]+v[1]*xyz[1]+v[2]*xyz[2]);
        xyz=xyz*c+v*w+cross(xyz,v);
        const double scale=1./std::hypot(norm(xyz),nw);
        xyz=xyz*scale; w=nw*scale;
        std::copy(xyz.begin(),xyz.end(),out);out[3]=w;*t=elapsed;
        return 1;
    }
};
static Pose pose;
static libusb_context *ctx=nullptr;
static libusb_device_handle *dev=nullptr;
static int iface=-1;
static unsigned char epin=0,epout=0;
static bool streaming=false;
static int command(unsigned char cmd){
    unsigned char frame[64]={0x66,cmd,0};
    int sent=0;
    if(epout && !libusb_interrupt_transfer(dev,epout,frame,64,&sent,350) && sent==64)return 0;
    int rc=libusb_control_transfer(dev,0x21,0x09,0x0200,iface,frame,64,400);
    return rc==64?0:rc<0?rc:LIBUSB_ERROR_IO;
}
extern "C" void rn_close(){
    if(dev){
        if(streaming)command(2);
        if(iface>=0)libusb_release_interface(dev,iface);
        libusb_close(dev);
    }
    if(ctx)libusb_exit(ctx);
    ctx=nullptr;dev=nullptr;iface=-1;epin=epout=0;streaming=false;
}
static int fail(int rc){rn_close();return rc;}
extern "C" int rn_open(){
    rn_close(); pose=Pose{};
    int rc=libusb_init(&ctx);if(rc<0)return rc;
    dev=libusb_open_device_with_vid_pid(ctx,0x1bbb,0xaf50);
    if(!dev)return fail(LIBUSB_ERROR_NO_DEVICE);
    libusb_config_descriptor *cfg=nullptr;
    rc=libusb_get_active_config_descriptor(libusb_get_device(dev),&cfg);
    if(rc<0)return fail(rc);
    int target=-1,score=0;
    for(int k=0;k<cfg->bNumInterfaces;k++){
        const auto &it=cfg->interface[k];
        for(int j=0;j<it.num_altsetting;j++){
            const auto &id=it.altsetting[j];
            if(id.bAlternateSetting!=0 || !(id.bInterfaceClass==LIBUSB_CLASS_HID || id.bInterfaceClass==LIBUSB_CLASS_VENDOR_SPEC))continue;
            unsigned char in=0,out=0;
            for(int i=0;i<id.bNumEndpoints;i++){
                const auto &ep=id.endpoint[i];
                if((ep.bmAttributes&3)!=LIBUSB_TRANSFER_TYPE_INTERRUPT || ep.wMaxPacketSize<64)continue;
                if(ep.bEndpointAddress&0x80)in=ep.bEndpointAddress;
                else out=ep.bEndpointAddress;
            }
            int value=in?1+int(out!=0):0;
            if(value>score){epin=in;epout=out;target=id.bInterfaceNumber;score=value;}
        }
    }
    libusb_free_config_descriptor(cfg);
    if(target<0)return fail(LIBUSB_ERROR_NOT_FOUND);
    rc=libusb_set_auto_detach_kernel_driver(dev,1);
    if(rc<0&&rc!=LIBUSB_ERROR_NOT_SUPPORTED)return fail(rc);
    rc=libusb_claim_interface(dev,target);if(rc<0)return fail(rc);
    iface=target;
    rc=command(1);if(rc<0)return fail(rc);
    streaming=true;return 0;
}
extern "C" int rn_read(float *out,double *t){
    if(!streaming)return LIBUSB_ERROR_NO_DEVICE;
    unsigned char packet[64];
    int n=0,rc=libusb_interrupt_transfer(dev,epin,packet,64,&n,50);
    if(rc==LIBUSB_ERROR_TIMEOUT)return 0;
    if(rc<0)return rc;
    return pose.sample(packet,n,out,t);
}
