#pragma once
// Stackful host contexts preserve the existing 1541 one-cycle yield contract:
// the Win32 fiber calls c1541_lle.cpp uses, provided for Linux.
// All contexts are created, resumed and destroyed on the emulator worker.
//
// The low-level drive switches context twice per drive cycle, two million
// times per emulated second. glibc's swapcontext saves and restores the signal
// mask with a system call on every switch, which costs more than the drive
// emulation itself. On x86-64 the switch is therefore done by hand: it saves
// the callee-saved registers on the old stack and loads them from the new one,
// which is all the System V ABI requires of a function call. Other CPUs use
// swapcontext.
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <stdexcept>

#if defined(__x86_64__)
#define HOST_FIBER_NATIVE_SWITCH 1
extern "C" void c64_fiber_switch(void** save_stack_pointer, void* load_stack_pointer);
// %rdi = where to store the outgoing stack pointer, %rsi = the incoming one.
// .weak: this header may be compiled into more than one object file.
__asm__(
    ".text\n"
    ".weak c64_fiber_switch\n"
    ".type c64_fiber_switch,@function\n"
    "c64_fiber_switch:\n"
    "    pushq %rbp\n"
    "    pushq %rbx\n"
    "    pushq %r12\n"
    "    pushq %r13\n"
    "    pushq %r14\n"
    "    pushq %r15\n"
    "    movq %rsp, (%rdi)\n"
    "    movq %rsi, %rsp\n"
    "    popq %r15\n"
    "    popq %r14\n"
    "    popq %r13\n"
    "    popq %r12\n"
    "    popq %rbx\n"
    "    popq %rbp\n"
    "    ret\n"
    ".size c64_fiber_switch, .-c64_fiber_switch\n"
    ".section .note.GNU-stack,\"\",@progbits\n"
    ".text\n");
#else
#include <ucontext.h>
#endif

struct HostFiber {
#ifdef HOST_FIBER_NATIVE_SWITCH
    void* stack_pointer=nullptr;     // saved while the context is not running
#else
    ucontext_t context{};
#endif
    std::unique_ptr<unsigned char[]> stack;
    void (*entry)(void*)=nullptr;
    void* argument=nullptr;
};
inline constexpr std::size_t host_fiber_stack_size=1024*1024;
inline thread_local HostFiber caller_fiber;
inline thread_local HostFiber* current_fiber=&caller_fiber;
using LPVOID=void*;
inline bool IsThreadAFiber(){return true;}
inline void* GetCurrentFiber(){return current_fiber;}
inline void* ConvertThreadToFiber(void*){return current_fiber;}
// First code a new context runs. A context never returns: there is nothing to return to.
inline void host_fiber_entry(){auto f=current_fiber;f->entry(f->argument);std::terminate();}
inline void* CreateFiber(std::size_t,void (*entry)(void*),void* argument){
    auto f=std::make_unique<HostFiber>();
    f->stack=std::make_unique<unsigned char[]>(host_fiber_stack_size);
    f->entry=entry;f->argument=argument;
#ifdef HOST_FIBER_NATIVE_SWITCH
    // Lay out the new stack as c64_fiber_switch leaves a suspended one: six
    // saved registers, then the address its `ret` jumps to. Above that sits one
    // empty slot, so the stack pointer is 8 below a 16-byte boundary when
    // host_fiber_entry starts, exactly as after a `call`.
    auto top=reinterpret_cast<std::uintptr_t>(f->stack.get()+host_fiber_stack_size)&~std::uintptr_t(15);
    auto slot=reinterpret_cast<void**>(top);
    *--slot=nullptr;                                         // no return address
    *--slot=reinterpret_cast<void*>(&host_fiber_entry);      // `ret` target
    for(int saved=0;saved<6;++saved)*--slot=nullptr;         // rbp, rbx, r12-r15
    f->stack_pointer=slot;
#else
    if(getcontext(&f->context)!=0)throw std::runtime_error("Cannot create drive context");
    f->context.uc_stack.ss_sp=f->stack.get();f->context.uc_stack.ss_size=host_fiber_stack_size;
    makecontext(&f->context,host_fiber_entry,0);
#endif
    return f.release();
}
inline void DeleteFiber(void* fiber){delete static_cast<HostFiber*>(fiber);}
inline void SwitchToFiber(void* pointer){
    auto next=static_cast<HostFiber*>(pointer);auto previous=current_fiber;current_fiber=next;
#ifdef HOST_FIBER_NATIVE_SWITCH
    c64_fiber_switch(&previous->stack_pointer,next->stack_pointer);
#else
    if(swapcontext(&previous->context,&next->context)!=0)throw std::runtime_error("Cannot switch drive context");
#endif
    current_fiber=previous;   // running again: someone switched back to this context
}
