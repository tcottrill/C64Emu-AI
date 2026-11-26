#include "host/window/monitor_select.h"
#include <iostream>
int main() {
    const auto monitors=monsel::Enumerate();
    if(monitors.empty()||!monitors.front().primary||monitors.front().number!=1)return 1;
    if(monsel::Select(99999,"").handle!=monitors.front().handle)return 2;
    if(monsel::Select(0,"missing-device").handle!=monitors.front().handle)return 3;
    for(const auto& m:monitors){
        if(monsel::Select(m.number,"").handle!=m.handle)return 4;
        if(!m.deviceId.empty()&&monsel::Select(99999,m.deviceId).handle!=m.handle)return 5;
        const auto r=monsel::CenterInWorkArea(640,480,m);
        if(!monsel::IsRectVisible(r)||r.left<m.monitorRect.left||r.top<m.monitorRect.top)return 6;
        std::cout<<"monitor "<<m.number<<(m.primary?" primary":"")<<" rect="<<m.monitorRect.left<<","<<m.monitorRect.top<<"\n";
    }
    std::cout<<"PASS stable selection, missing-device fallback and centering\n";
}
