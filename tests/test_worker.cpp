#include "frontend/worker.h"
#include "iniFile.h"
#include <chrono>
#include <thread>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace frontend;
static void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class Predicate> static Snapshot wait(Worker& worker,Predicate predicate){
    for(int i=0;i<1500;++i){auto s=worker.snapshot();if(predicate(s))return s;std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    auto s=worker.snapshot();
    std::cerr<<"ready="<<s.ready<<" done="<<s.done<<" frames="<<s.frames<<" paused="<<s.paused<<" error="<<s.error<<"\n";
    throw std::runtime_error("Worker timeout");
}
int main(int argc,char** argv){
    if(argc!=3){std::cerr<<"Usage: test_worker ROMDIR OUTPUTDIR\n";return 2;}
    try {
        // Resolve the ROM folder before changing directory: it may be relative.
        const std::string roms=std::filesystem::absolute(argv[1]).u8string()+"/";
        std::filesystem::create_directories(argv[2]);
        std::filesystem::current_path(argv[2]);
        // Start with a folder that holds no ROMs: the worker must report the
        // problem and stay alive, then boot once it is given the real folder.
        Options options; options.roms="no-roms-here/";options.roms_explicit=true;options.config="worker.ini";options.silent=true;
        Worker worker;worker.start(options);
        auto missing=wait(worker,[](auto& s){return s.ready;});
        require(!missing.loaded&&!missing.error.empty(),"Missing ROMs were not reported");
        Command wrong{Action::Roms};wrong.path="still-not-here";worker.post(wrong);
        auto still=wait(worker,[&](auto& s){return s.error_revision>missing.error_revision;});
        require(!still.loaded,"A folder without ROMs booted");
        Command choose{Action::Roms};choose.path=roms;worker.post(choose);
        auto running=wait(worker,[](auto& s){return s.loaded&&s.basic_ready;});require(running.error.empty(),"ROM boot failed");
        require(get_config_string(std::string("Paths"),std::string("RomDir"),std::string())==roms,"ROM folder was not saved");
        worker.post({Action::Key,160,1});worker.post({Action::Key,113,1});
        wait(worker,[](auto& s){return !s.keyboard_released;});
        worker.post({Action::Pause,1});auto paused=wait(worker,[](auto& s){return s.paused;});
        require(paused.keyboard_released,"Pause left keyboard matrix held");
        for(int i=0;i<100;++i)worker.post({Action::Release});
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(worker.snapshot().frames==paused.frames,"Paused commands advanced CPU");
        worker.post({Action::Port,1});wait(worker,[](auto& s){return s.port==1;});
        worker.post({Action::Pal,1});wait(worker,[](auto& s){return s.pal;});
        Command bad{Action::Prg};bad.path="missing.prg";worker.post(bad);
        auto failed=wait(worker,[](auto& s){return !s.error.empty();});
        worker.post(bad);wait(worker,[&](auto& s){return s.error_revision>failed.error_revision;});
        require(worker.snapshot().loaded,"Bad PRG destroyed machine");
        worker.post({Action::Pause,0});wait(worker,[&](auto& s){return s.frames>paused.frames;});
        worker.post({Action::Stop});worker.post({Action::Stop});wait(worker,[](auto& s){return s.done;});worker.join();
        std::cout<<"PASS boot, pause, queued commands, video/port change, invalid file, resume, repeated stop\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
