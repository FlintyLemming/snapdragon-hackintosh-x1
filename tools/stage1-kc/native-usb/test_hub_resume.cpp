// SPDX-License-Identifier: MIT
// Host test:
//   c++ -std=c++14 -fsanitize=address,undefined test_hub_resume.cpp -o /tmp/test_hub_resume
//   c++ -std=c++14 -DX1_BOARD_ASUS_X1407QA=1 -fsanitize=address,undefined test_hub_resume.cpp -o /tmp/test_hub_resume_purwa
#include <cstring>
#include <cassert>
#include <cstdio>
#include <cstdint>
#define OSDynamicCast(type,value) static_cast<type*>(value)
#define OSSafeReleaseNULL(o) do { if(o)(o)->release(); o=nullptr; }while(0)
#define IOLog(...) do{}while(0)
void IOSleep(int){}
struct OSData { unsigned p=4;unsigned getLength(){return 4;}void *getBytesNoCopy(){return &p;}void release(){} };
using OSObject=OSData;
struct IOService {
 IOService *up=nullptr; unsigned refs=1,loc=0; OSData p; bool gone=false;
 IOService *getProvider(){return up;} bool isInactive(){return gone;} void retain(){refs++;} void release(){refs--;}
 OSObject *copyProperty(const char*){return &p;}
};
namespace StandardUSB {struct DeviceRequest {uint8_t type,cmd;uint16_t val,index,len;};}
bool ss=true;
unsigned usbProperty(IOService *s,const char *k){
 if(!strcmp(k,"bDeviceClass"))return 9;
 if(!strcmp(k,"kUSBCurrentConfiguration"))return 1;
 if(!strcmp(k,"bDeviceProtocol"))return ss?3:1;
 if(!strcmp(k,"bcdUSB"))return ss?0x320:0x210;
 return s->loc;
}
bool displayHub(IOService*){return false;}
struct IOUSBHostDevice:IOService {
 unsigned calls=0,writes=0,st=0,ch=0,nret=4;bool fail=false,stuck=false;
 int deviceRequest(IOService*sender,StandardUSB::DeviceRequest r,void *b,uint32_t&n,uint32_t timeout){
  ++calls;assert(sender==this&&timeout==100&&r.index==4);
  if(r.type==0xa3){
   assert(r.cmd==0&&!r.val&&r.len==4&&b);auto a=(uint8_t*)b;a[0]=st;a[1]=st>>8;a[2]=ch;a[3]=ch>>8;n=nret;return fail?-1:0;
  }
  assert(r.type==0x23&&!b&&!r.len&&r.cmd==(ss?3:1)&&r.val==(ss?5:2));
  ++writes;if(!stuck)st=ss?0x203:0x103;return 0;
 }
};
#include "X1HubResume.hpp"

static void testTopologyMatrix()
{
 // Lenovo 83ED (3 controllers, all 2-port: port 1 USB2, port 2 USB3).
 for (uint32_t bus = 1u; bus <= 3u; ++bus) {
  const uint32_t hsRoot = (bus << 24) | 0x100000u;
  const uint32_t ssRoot = (bus << 24) | 0x200000u;
  assert(X1HubResume::child(hsRoot, hsRoot | (4u << 16), 4u, false, 3u, 0u));
  assert(!X1HubResume::child(hsRoot, hsRoot | (4u << 16), 4u, true, 3u, 0u));
  assert(X1HubResume::child(ssRoot, ssRoot | (4u << 16), 4u, true, 3u, 0u));
  assert(!X1HubResume::child(ssRoot, ssRoot | (4u << 16), 4u, false, 3u, 0u));
  assert(!X1HubResume::child((bus << 24) | 0x300000u, (bus << 24) | 0x340000u, 4u, true, 3u, 0u));
 }
 // Bus 0 and Bus 4 rejected on 83ED.
 assert(!X1HubResume::child(0x00100000u, 0x00140000u, 4u, false, 3u, 0u));
 assert(!X1HubResume::child(0x04100000u, 0x04140000u, 4u, false, 3u, 0u));
 assert(!X1HubResume::child(0x04200000u, 0x04240000u, 4u, true, 3u, 0u));

 // ASUS X1407QA / Purwa (4 controllers; bus 2 is 4-port dwc3-mp: ports 1-2 USB2, ports 3-4 USB3).
 // Bus 1, 3, 4 (2-port DWC3 including bus 4 Type-C 1 @ 0x0A800000):
 const uint32_t twoPortBuses[] = {1u, 3u, 4u};
 for (uint32_t bus : twoPortBuses) {
  const uint32_t hsRoot = (bus << 24) | 0x100000u;
  const uint32_t ssRoot = (bus << 24) | 0x200000u;
  assert(X1HubResume::child(hsRoot, hsRoot | (4u << 16), 4u, false, 4u, 2u));
  assert(!X1HubResume::child(hsRoot, hsRoot | (4u << 16), 4u, true, 4u, 2u));
  assert(X1HubResume::child(ssRoot, ssRoot | (4u << 16), 4u, true, 4u, 2u));
  assert(!X1HubResume::child(ssRoot, ssRoot | (4u << 16), 4u, false, 4u, 2u));
  assert(!X1HubResume::child((bus << 24) | 0x300000u, (bus << 24) | 0x340000u, 4u, true, 4u, 2u));
 }
 // Bus 2 (4-port dwc3-mp @ 0x0A400000):
 assert(X1HubResume::child(0x02100000u, 0x02140000u, 4u, false, 4u, 2u));  // port 1 USB2
 assert(X1HubResume::child(0x02200000u, 0x02240000u, 4u, false, 4u, 2u));  // port 2 USB2
 assert(!X1HubResume::child(0x02100000u, 0x02140000u, 4u, true, 4u, 2u));  // port 1 != USB3
 assert(!X1HubResume::child(0x02200000u, 0x02240000u, 4u, true, 4u, 2u));  // port 2 != USB3
 assert(X1HubResume::child(0x02300000u, 0x02340000u, 4u, true, 4u, 2u));   // port 3 USB3
 assert(X1HubResume::child(0x02400000u, 0x02440000u, 4u, true, 4u, 2u));   // port 4 USB3
 assert(!X1HubResume::child(0x02300000u, 0x02340000u, 4u, false, 4u, 2u)); // port 3 != USB2
 assert(!X1HubResume::child(0x02400000u, 0x02440000u, 4u, false, 4u, 2u)); // port 4 != USB2
 assert(!X1HubResume::child(0x02500000u, 0x02540000u, 4u, true, 4u, 2u));  // port 5 out of range
 // Bus 5 and second-tier hubs rejected on Purwa too:
 assert(!X1HubResume::child(0x05100000u, 0x05140000u, 4u, false, 4u, 2u));
 assert(!X1HubResume::child(0x02120000u, 0x02124000u, 4u, false, 4u, 2u));
 assert(!X1HubResume::child(0x04210000u, 0x04214000u, 4u, true, 4u, 2u));
}

static void testWakeAtLocation(uint32_t rootLoc, bool isSs, bool expectWake)
{
 ss = isSs;
 IOUSBHostDevice h;
 IOService d, p;
 d.up = &h;
 p.up = &d;
 h.loc = rootLoc;
 p.loc = rootLoc | (4u << 16);
 h.st = isSs ? 0x263u : 0x107u;
 h.calls = h.writes = 0;
 X1HubResume::wake(&p);
 assert(h.writes == (expectWake ? 1u : 0u));
 assert(h.calls == (expectWake ? 3u : 0u));
 assert(h.refs == 1u && p.refs == 1u && d.refs == 1u);
}

int main(){
 testTopologyMatrix();
 unsigned tests=0;
 for(unsigned sup=0;sup<2;sup++){
  ss=sup;IOUSBHostDevice h;IOService d,p;
  d.up=&h;p.up=&d;h.loc=ss?0x01200000:0x01100000;p.loc=h.loc+0x40000;
  for(unsigned i=0;i<65536;i++){
   h.st=i;h.calls=h.writes=0;X1HubResume::wake(&p);
   bool hit=ss?(i%1024==0x263):((i&0x11f)==0x107);
   assert(h.writes==hit&&h.calls==(hit?3:1)&&h.refs==1&&p.refs==1&&d.refs==1);tests++;
  }
  h.st=ss?0x263:0x107;h.writes=0;
  for(unsigned i=1;i<65536;i++){h.ch=i;X1HubResume::wake(&p);assert(!h.writes);tests++;}
  h.ch=0;h.fail=true;X1HubResume::wake(&p);h.fail=false;h.nret=3;X1HubResume::wake(&p);h.nret=4;
  p.gone=true;X1HubResume::wake(&p);p.gone=false;p.p.p=5;X1HubResume::wake(&p);p.p.p=4;
  p.loc++;X1HubResume::wake(&p);p.loc--;assert(h.writes==0);
  h.stuck=true;h.calls=0;X1HubResume::wake(&p);assert(h.calls==6&&h.writes==1);
  X1HubResume::wake(nullptr);X1HubResume::wake(&d);
 }
#ifdef X1_BOARD_ASUS_X1407QA
 // Exercise wake() directly on Purwa bus 4 (Type-C 1) and bus 2 (4-port dwc3-mp ports 1-4).
 testWakeAtLocation(0x04100000u, false, true);
 testWakeAtLocation(0x04200000u, true, true);
 testWakeAtLocation(0x02100000u, false, true);
 testWakeAtLocation(0x02200000u, false, true);
 testWakeAtLocation(0x02200000u, true, false);
 testWakeAtLocation(0x02300000u, true, true);
 testWakeAtLocation(0x02400000u, true, true);
 testWakeAtLocation(0x02300000u, false, false);
#else
 // On 83ED, bus 4 and dwc3-mp ports 3-4 are not woken.
 testWakeAtLocation(0x04100000u, false, false);
 testWakeAtLocation(0x02200000u, false, false);
 testWakeAtLocation(0x02300000u, true, false);
 testWakeAtLocation(0x02200000u, true, true);
#endif
 printf("PASS %u status and change cases + 83ED/Purwa topology, timeout/short/unrelated/detached and bounded stuck paths\n",tests);
}
