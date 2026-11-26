#pragma once
// Stackful host contexts preserve the existing 1541 one-cycle yield contract.
// All contexts are created, resumed and destroyed on the emulator worker.
#include <ucontext.h>
#include <memory>
#include <stdexcept>
struct HostFiber {
    ucontext_t context{};
    std::unique_ptr<unsigned char[]> stack;
    void (*entry)(void*)=nullptr;
    void* argument=nullptr;
};
inline thread_local HostFiber caller_fiber;
inline thread_local HostFiber* current_fiber=&caller_fiber;
using LPVOID=void*;
inline bool IsThreadAFiber(){return true;}
inline void* GetCurrentFiber(){return current_fiber;}
inline void* ConvertThreadToFiber(void*){return current_fiber;}
inline void host_fiber_entry(){auto f=current_fiber;f->entry(f->argument);std::terminate();}
inline void* CreateFiber(size_t,void (*entry)(void*),void* argument){
    auto f=std::make_unique<HostFiber>();
    if(getcontext(&f->context)!=0)throw std::runtime_error("Cannot create drive context");
    f->stack=std::make_unique<unsigned char[]>(1024*1024);
    f->context.uc_stack.ss_sp=f->stack.get();f->context.uc_stack.ss_size=1024*1024;
    f->entry=entry;f->argument=argument;
    makecontext(&f->context,host_fiber_entry,0);
    return f.release();
}
inline void DeleteFiber(void* fiber){delete static_cast<HostFiber*>(fiber);}
inline void SwitchToFiber(void* pointer){
    auto next=static_cast<HostFiber*>(pointer);auto previous=current_fiber;current_fiber=next;
    if(swapcontext(&previous->context,&next->context)!=0)throw std::runtime_error("Cannot switch drive context");
    current_fiber=previous;
}
