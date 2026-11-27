#include "microtest.h"
#include "cia_6526.h"
#include <vector>

struct Edge { int cycle; bool sp, cnt; };
struct SerialRig {
    CIA_6526 c;
    int cycle=0, irq_cycle=-1;
    bool irq=false;
    std::vector<Edge> edges;
    SerialRig(bool newer=false) {
        c.set_new_model(newer);
        c.irq_callback=[this](bool on){ if(on&&!irq)irq_cycle=cycle; irq=on; };
        c.serial_output_callback=[this](bool sp,bool cnt){edges.push_back({cycle,sp,cnt});};
    }
    void step(int n=1){while(n--){++cycle;c.execute_cycle();}}
    void start(uint8_t byte,int latch=5) {
        c.write(CIA_6526::TALO,latch); c.write(CIA_6526::TAHI,0);
        c.write(CIA_6526::ICR,0x88); c.write(CIA_6526::CRA,0x41);
        c.write(CIA_6526::SDR,byte);
    }
};
static void transmit() {
    for(bool newer:{false,true}) {
        SerialRig r(newer); r.start(0xa5);
        // Timer latch 5: underflows at 7,13,...; CNT changes in the cycle after each
        // underflow (VICE ciacore_intta schedules TOGGLE_CNT1, which acts one cycle
        // later), and the SDR flag follows the last falling edge by two cycles.
        r.step(7); CHECK(r.edges.empty()); CHECK(!r.irq);
        r.step(86); // t93: last falling edge t92, no serial flag yet.
        CHECK(!r.irq); CHECK_EQ(r.c.read(CIA_6526::ICR)&8,0);
        r.step(1); CHECK_EQ(r.c.read(CIA_6526::ICR)&8,8);
        r.step(10);
        CHECK_EQ(r.edges.size(),16u);
        for(size_t i=0;i<r.edges.size();++i) {
            CHECK_EQ(r.edges[i].cycle,8+int(i)*6);
            CHECK_EQ(r.edges[i].cnt,(i&1)!=0);
            CHECK_EQ(r.edges[i].sp,((0xa5>>(7-i/2))&1)!=0);
        }
        CHECK(r.c.get_cnt_output()); CHECK(r.c.get_sp_output());
        // Separate rig: ICR polling above can cancel the pending old-CIA IRQ.
        SerialRig q(newer); q.start(0xa5); q.step(110);
        CHECK_EQ(q.irq_cycle,newer?94:95);
        CHECK_EQ(q.c.read(CIA_6526::ICR)&0x88,0x88);
        q.step(50); CHECK_EQ(q.edges.size(),16u); // no phantom repeats
    }
}
static void buffering_and_pause() {
    SerialRig r; r.start(0xa5); r.step(25);
    r.c.write(CIA_6526::SDR,0x3c); // buffered, must not restart current byte
    r.step(180);
    CHECK_EQ(r.edges.size(),32u);
    for(size_t i=0;i<r.edges.size();++i) {
        int byte=i<16?0xa5:0x3c;
        CHECK_EQ(r.edges[i].cycle,8+int(i)*6);
        CHECK_EQ(r.edges[i].sp,((byte>>(7-(i%16)/2))&1)!=0);
    }
    SerialRig p; p.start(0x80); p.step(20);
    p.c.write(CIA_6526::CRA,0x40); p.step(10);
    size_t stopped=p.edges.size(); p.step(100); CHECK_EQ(p.edges.size(),stopped);
    p.c.write(CIA_6526::CRA,0x41); p.step(120); CHECK_EQ(p.edges.size(),16u);
}
static void receive() {
    for(bool newer:{false,true}) {
        SerialRig r(newer); r.c.write(CIA_6526::ICR,0x88);
        r.c.write(CIA_6526::SDR,0x33);
        for(int byte:{0xa5,0x3c}) {
            for(int b=7;b>=0;--b) {
                r.c.set_cnt_input(false); r.step(2);
                r.c.set_sp_input((byte&(1<<b))!=0);
                r.c.set_cnt_input(true);
                r.step(); CHECK(!r.irq);
                r.step(); // synchronized SP sample
                if(b) CHECK(!r.irq);
            }
            CHECK_EQ(r.c.read(CIA_6526::SDR),byte);
            r.step(); CHECK(r.irq);
            CHECK_EQ(r.c.read(CIA_6526::ICR)&0x88,0x88);
            r.step(3);
        }
        CHECK(r.edges.empty()); // input never drives the pins
    }
    // SP is sampled after synchronization, not captured at the CNT edge.
    SerialRig r;
    for(int b=0;b<8;++b){
        r.c.set_cnt_input(false);r.step(2);r.c.set_sp_input(false);
        r.c.set_cnt_input(true);r.step();r.c.set_sp_input(true);r.step(2);
    }
    CHECK_EQ(r.c.read(CIA_6526::SDR),0xff);
}
static void cnt_timers() {
    SerialRig r;
    r.c.write(CIA_6526::TALO,10);r.c.write(CIA_6526::TAHI,0);
    r.c.write(CIA_6526::TBLO,10);r.c.write(CIA_6526::TBHI,0);
    r.c.write(CIA_6526::CRA,0x21);r.c.write(CIA_6526::CRB,0x21);
    r.step(20);CHECK_EQ(r.c.read(CIA_6526::TALO),10);
    for(int i=0;i<3;++i){r.c.set_cnt_input(false);r.step(3);r.c.set_cnt_input(true);r.step(4);}
    CHECK_EQ(r.c.read(CIA_6526::TALO),7);CHECK_EQ(r.c.read(CIA_6526::TBLO),7);
    SerialRig g;g.c.set_cnt_input(false);
    g.c.write(CIA_6526::TBLO,20);g.c.write(CIA_6526::TBHI,0);g.c.write(CIA_6526::CRB,0x61);
    g.c.write(CIA_6526::TALO,2);g.c.write(CIA_6526::TAHI,0);g.c.write(CIA_6526::CRA,1);
    g.step(30);CHECK_EQ(g.c.read(CIA_6526::TBLO),20);
    g.c.set_cnt_input(true);g.step(12);CHECK(g.c.read(CIA_6526::TBLO)<20);
}
static void reset_and_direction() {
    SerialRig r;r.start(0);r.step(10);CHECK(!r.c.get_cnt_output());
    r.c.reset();CHECK(r.c.get_cnt_output());CHECK(r.c.get_sp_output());
    size_t n=r.edges.size();r.step(150);CHECK_EQ(r.edges.size(),n);CHECK(!r.irq);
    SerialRig q;q.start(0);q.step(22);
    q.c.write(CIA_6526::CRA,1); // direction abort releases outputs
    CHECK(q.c.get_cnt_output());CHECK(q.c.get_sp_output());
    n=q.edges.size();q.step(100);CHECK_EQ(q.edges.size(),n);
    q.c.read(CIA_6526::ICR);q.step(3);q.c.write(CIA_6526::SDR,0x55);q.step(100);
    CHECK_EQ(q.c.read(CIA_6526::ICR)&8,0);
}
static void boundary_cases() {
    // Fastest supported continuous serial clock (Timer A latch 1).
    SerialRig fast;fast.start(0x96,1);fast.step(60);
    CHECK_EQ(fast.edges.size(),16u);CHECK_EQ(fast.irq_cycle,35);
    for(size_t i=0;i<fast.edges.size();++i)CHECK_EQ(fast.edges[i].cycle,4+int(i)*2);
    SerialRig zero;zero.start(0xff,0);zero.step(200);
    CHECK(!zero.irq);CHECK(zero.edges.size()<=1); // no detectable repeated TA edge
    // Writes whose two-cycle buffer load coincides with final fall/rise.
    for(int when:{90,96}){
        SerialRig r;r.start(0xa5);r.step(when);r.c.write(CIA_6526::SDR,0x3c);r.step(210-when);
        CHECK_EQ(r.edges.size(),32u);
        for(size_t i=16;i<r.edges.size();++i){
            CHECK_EQ(r.edges[i].cycle,8+int(i)*6);
            CHECK_EQ(r.edges[i].sp,((0x3c>>(7-(i%16)/2))&1)!=0);
        }
    }
    // A direction switch in the middle of a received byte abandons it without an
    // SDR flag, wherever in the bit it happens (VICE: only the output-side quirk
    // in strange_extra_sdr_flags can raise one).

    for(bool final_fall:{false,true}){
        SerialRig r;r.c.write(CIA_6526::ICR,0x88);
        for(int bit=0;bit<7;++bit){r.c.set_cnt_input(false);r.step(3);r.c.set_cnt_input(true);r.step(3);}
        if(final_fall){r.c.set_cnt_input(false);r.step(3);}
        r.c.write(CIA_6526::CRA,0x40);r.step(4);
        CHECK_EQ(r.c.read(CIA_6526::ICR)&8,0);
    }
}
static void run_all(){transmit();buffering_and_pause();receive();cnt_timers();reset_and_direction();boundary_cases();}
TEST_MAIN()
