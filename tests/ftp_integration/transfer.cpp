// Downloads from server_file.pl: exact bytes, resuming, offsets above 4 GB, errors.
#include "util/ftp_client.hpp"
#include <iostream>
#include <cstring>
#include <chrono>
using namespace inst::ftp; static int bad=0;
#define CHECK(c) do{ if(!(c)){bad++; std::cerr<<"FAIL line "<<__LINE__<<"\n";} }while(0)
static std::uint8_t At(std::uint64_t p){ std::uint32_t w; std::uint64_t o=p%65536; w=o<4?std::uint32_t(p/65536):std::uint32_t((o/4)*2654435761u); return std::uint8_t(w>>(24-8*(o%4))); }
static bool Same(std::uint64_t off,const std::uint8_t*d,std::size_t n){for(std::size_t i=0;i<n;i++)if(d[i]!=At(off+i))return false;return true;}
int main(int,char**v){ const std::uint64_t size=std::stoull(v[3]);
 auto P=[&](int port){Profile p;p.host="127.0.0.1";p.port=port;p.username="u";p.password="secret";return p;};
 int good=atoi(v[1]),drop=atoi(v[2]); StreamControl c; c.waitsMs={50,50};
 auto full=[&](int port,std::uint64_t off,std::uint64_t len,int&retries){ StreamControl k=c;k.onRetry=[&](int){retries++;}; RangeReader r(P(port),"/games/my game #1.nsp",k); std::uint64_t pos=off;bool ok=true; auto t=std::chrono::steady_clock::now();
  Status s=r.Stream(off,len,[&](const std::uint8_t*d,std::size_t n){ok=ok&&Same(pos,d,n);pos+=n;return true;}); std::cout<<port<<" "<<len<<" bytes retries="<<retries<<" ok="<<s.ok<<" "<<s.error<<" "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-t).count()<<"s\n"; return s.ok&&ok&&pos==off+len;};
 int n=0; CHECK(full(good,0,size,n)&&n==0); n=0; CHECK(full(good,12345,1000000,n)&&n==0);
 n=0; CHECK(full(drop,777,size-777,n)&&n>3);
 { RangeReader r(P(good),"/games/game.nsp",c); std::uint8_t b[3000]; for(std::uint64_t o:{0ull,16ull,70000ull}){CHECK(r.Read(o,b,sizeof b).ok);CHECK(Same(o,b,sizeof b));}
   CHECK(r.Read(4294967296ull+5,b,sizeof b).ok); CHECK(Same(4294967296ull+5,b,sizeof b)); }
 { Profile p=P(good);p.password="x"; int tries=0; StreamControl k=c;k.onRetry=[&](int){tries++;}; std::uint8_t b[4]; Status s=RangeReader(p,"/game",k).Read(0,b,4); CHECK(!s.ok&&tries==0); std::cout<<s.error<<"\n"; }
 { std::uint8_t b[4]; Status s=RangeReader(P(good),"/missing",c).Read(0,b,4); CHECK(!s.ok&&!s.transient); std::cout<<s.error<<"\n"; }
 { bool stop=false; StreamControl k=c;k.canceled=[&]{return stop;}; std::uint64_t got=0; Status s=RangeReader(P(good),"/game",k).Stream(0,size,[&](const std::uint8_t*,std::size_t m){got+=m; if(got>1000000)stop=true; return !stop;}); CHECK(s.canceled); }
 std::cout<<(bad?"FTP INTEGRATION FAILED":"ftp integration passed")<<"\n"; return bad; }
