// Stops scans of server_flat.pl halfway and continues them, also from the saved list.
#include "util/ftp_library.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
using namespace inst::ftp;
int main(int,char**v){ int bad=0; const std::size_t n=std::stoul(v[2]); Profile p;p.host="127.0.0.1";p.port=atoi(v[1]);p.username="u";p.password="secret";p.path="/games"; std::string log=v[3]; const bool tree=v[4][0]=='t';
 auto lists=[&]{std::ifstream f(log);std::string l;int c=0;while(std::getline(f,l))c+=l.rfind("LIST",0)==0||l.rfind("MLSD",0)==0;return c;}; int seen=0;
 auto run=[&](const char*name,const Library*prev,ScanCache&cache,std::size_t stopAt,std::size_t&got){ Library l;std::size_t un=0;ScanProgress g;std::atomic<bool> stop{false},done{false}; std::thread w([&]{while(!done){if(stopAt&&g.files>=stopAt)stop=true;std::this_thread::sleep_for(std::chrono::milliseconds(5));}});
  auto t=std::chrono::steady_clock::now(); Status r=SyncLibrary(p,l,un,g,stop,prev,cache); done=true;w.join(); if(stopAt?!r.canceled:(!r.ok||l.files.size()!=n)){bad++;std::cout<<"  FAILED "<<r.error<<r.detail<<"\n";} got=l.files.size(); int c=lists(); std::cout<<"  "<<name<<": "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-t).count()<<"s list="<<l.files.size()<<" searchable="<<g.files<<" requests="<<c-seen<<"\n"; int used=c-seen; seen=c; Library back; if(!ParseLibrary(SerializeLibrary(l),back))bad++; return std::make_pair(back,used); };
 std::size_t got=0; ScanCache cache; { std::vector<Entry> e; std::atomic<bool> no{false}; ListDirectory(p,"/games",e,no); cache.Put("/games",e); seen=lists(); }
 auto a=run("stopped",nullptr,cache,n/2,got); auto b=run("continued",&a.first,cache,0,got); if(!tree&&b.second>int(n/2)+20)bad++;
 ScanCache fresh; auto c=run("stopped after restart",nullptr,fresh,n/2,got); ScanCache other; auto d=run("continued after restart",tree?nullptr:&c.first,other,0,got); if(!tree&&d.second>int(n/2)+20)bad++;
 std::cout<<"  "<<(bad?"RESUME FAILED":"resume passed")<<"\n"; return bad; }
