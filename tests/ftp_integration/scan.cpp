// Scans server_tree.pl, whose modes imitate servers with different abilities.
#include "util/ftp_library.hpp"
#include <chrono>
#include <iostream>
#include <thread>
using namespace inst::ftp;
int main(int c,char**v){ int bad=0; std::vector<LibraryFile> first;
 for(int i=1;i<c;i++){ Profile p;p.host="127.0.0.1";p.port=atoi(v[i]);p.username="u";p.password="secret";p.path="/games";
  Library l;std::size_t un=0;ScanProgress g;ScanCache cache;std::atomic<bool> stop{false}; auto t=std::chrono::steady_clock::now(); Status s=SyncLibrary(p,l,un,g,stop,nullptr,cache);
  bool ok=s.ok&&l.files.size()==201&&un==0&&g.Found().size()==201; if(ok){ if(first.empty())first=l.files; for(size_t k=0;k<l.files.size();k++) ok=ok&&l.files[k].path==first[k].path&&l.files[k].size==77; }
  std::cout<<p.port<<" "<<(ok?"ok":"FAILED")<<" files="<<l.files.size()<<" "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-t).count()<<"s "<<s.error<<" "<<s.detail<<"\n"; bad+=!ok; }
 // A translation needs every file, whatever its name, or an error.
 for(int i=1;i<c;i++){ Profile p;p.host="127.0.0.1";p.port=atoi(v[i]);p.username="u";p.password="secret";
  std::atomic<bool> stop{false}; std::vector<LibraryFile> all; Status s=ListAllFiles(p,"/games",all,stop); std::size_t found=0; for(const auto& f:all) for(const auto& g:first) found+=f.path==g.path;
  const bool ok=s.ok&&found==first.size()&&all.size()>=first.size(); std::cout<<p.port<<" all files "<<(ok?"ok":"FAILED")<<" "<<all.size()<<" "<<s.error<<"\n"; bad+=!ok; }
 if(c>1) { Profile p;p.host="127.0.0.1";p.port=atoi(v[1]);p.username="u";p.password="secret"; std::atomic<bool> stop{false}; std::vector<LibraryFile> all; if(ListAllFiles(p,"/missing",all,stop).ok){bad++;std::cout<<"missing folder FAILED\n";} }
 if(c>2) { Profile p;p.host="127.0.0.1";p.port=atoi(v[1]);p.username="u";p.password="x";p.path="/games"; Library l;std::size_t un=0;ScanProgress g;ScanCache cache;std::atomic<bool> stop{false}; Status s=SyncLibrary(p,l,un,g,stop,nullptr,cache); if(s.ok)bad++; std::cout<<s.error<<"\n"; }
 if(c>2) { Profile p;p.host="127.0.0.1";p.port=atoi(v[2]);p.username="u";p.password="secret";p.path="/games"; Library l;std::size_t un=0;ScanProgress g;ScanCache cache;std::atomic<bool> stop{false}; std::thread k([&]{while(g.files<20)std::this_thread::sleep_for(std::chrono::milliseconds(5));stop=true;}); Status s=SyncLibrary(p,l,un,g,stop,nullptr,cache); k.join(); if(!s.canceled||g.Found().size()<20)bad++; std::cout<<"cancel: kept "<<g.Found().size()<<" found files\n"; }
 std::cout<<(bad?"SCAN INTEGRATION FAILED":"scan integration passed")<<"\n"; return bad; }
