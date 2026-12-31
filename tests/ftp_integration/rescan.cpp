// Scans server_flat.pl three times: first, unchanged, and with two new files.
#include "util/ftp_library.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
using namespace inst::ftp; using C=std::chrono::steady_clock;
int main(int,char**v){ int bad=0; const std::size_t n=std::stoul(v[2]),per=std::stoul(v[3]); Profile p;p.host="127.0.0.1";p.port=atoi(v[1]);p.username="u";p.password="secret";p.path="/games"; std::string log=v[4];
 auto lists=[&]{std::ifstream f(log);std::string l;int c=0;while(std::getline(f,l))c+=l.rfind("LIST",0)==0||l.rfind("MLSD",0)==0;return c;}; int seen=0;
 auto run=[&](const char*name,const Library*prev,std::size_t want){ Library l;std::size_t un=0;ScanProgress g;ScanCache cache;std::atomic<bool> stop{false},done{false}; double half=-1; auto t=C::now(); auto s=[&]{return std::chrono::duration<double>(C::now()-t).count();};
  std::thread w([&]{while(!done){if(half<0&&g.files>want/2)half=s();std::this_thread::sleep_for(std::chrono::milliseconds(20));}}); Status r=SyncLibrary(p,l,un,g,stop,prev,cache); double all=s(); done=true;w.join();
  Library back; bool ok=r.ok&&l.files.size()==want&&g.files==want&&ParseLibrary(SerializeLibrary(l),back)&&back.files.size()==want; bad+=!ok; int c=lists(); std::cout<<"  "<<name<<": "<<(ok?"ok":"FAILED")<<" "<<all<<"s, half searchable after "<<half<<"s, requests="<<c-seen<<" files="<<l.files.size()<<" "<<r.error<<r.detail<<"\n"; seen=c; return back; };
 Library a=run("first",nullptr,n*per); Library b=run("again",&a,n*per); { std::ofstream(log+".new")<<"x"; } Library c=run("2 changes",&b,n*per+2); auto d=CompareLibraries(b,c); if(d.added!=2||d.removed||d.changed)bad++;
 std::cout<<"  "<<(bad?"INCREMENTAL FAILED":"incremental passed")<<"\n"; return bad; }
