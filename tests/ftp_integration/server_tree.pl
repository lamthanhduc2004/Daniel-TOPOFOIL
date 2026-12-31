# Test server with 100 game folders. mode: tree|ignore|cut|single|deny ; 5 ms per command.
use strict; use IO::Socket::INET; $|=1; my($port,$mode,$log)=@ARGV; my $live=0;
$SIG{CHLD}=sub{ while((my $p=waitpid(-1,1))>0){$live--} };
my $s=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>$port,Listen=>20,ReuseAddr=>1) or die $!; alarm 100;
my %t; $t{'/games'}=[map{"d:Game $_"}1..100]; push @{$t{'/games'}},'d:@eaDir','f:root.nsp';
for(1..100){$t{"/games/Game $_"}=['d:DLC',"f:game $_ [v0].nsp"]; $t{"/games/Game $_/DLC"}=["f:dlc $_.nsz"]} $t{'/games/@eaDir'}=['f:no.nsp'];
sub ls{ my $r="total 1\r\n"; for(@{$t{$_[0]}}){ my($k,$n)=split /:/,$_,2; $r.=($k eq 'd'?'drwxr-xr-x':'-rw-r--r--')." 1 u g 77 Jan  1 2024 $n\r\n"} $r }
while(1){ my $c=$s->accept or next; if($mode eq 'single'&&$live>=1){print $c "421 too many\r\n";close $c;next}
 my $pid=fork; if($pid){$live++;close $c;next} $SIG{CHLD}='DEFAULT'; close $s; $c->autoflush(1); my($cwd,$d)=('/');
 while(1){ last if !defined $cwd; if($cwd eq '/'&&!$d){print $c "220 ready\r\n"; $d=1} my $l=<$c>; last unless defined $l; $l=~s/\r?\n//; my($cmd,$arg)=split / /,$l,2; $cmd=uc $cmd; select undef,undef,undef,0.005;
  open my $f,'>>',$log; print $f "$cmd ".($cmd eq 'PASS'?'*':$arg//'')."\n"; close $f;
  if($cmd eq 'USER'){print $c "331 pw\r\n"} elsif($cmd eq 'PASS'){print $c $arg eq 'secret'?"230 ok\r\n":"530 no\r\n"}
  elsif($cmd eq 'PWD'){print $c "257 \"/\"\r\n"} elsif($cmd eq 'CWD'){ if($t{$arg}||$arg eq '/'){$cwd=$arg;print $c "250 ok\r\n"}else{print $c "550 no\r\n"} }
  elsif($cmd=~/^(TYPE|OPTS)$/){print $c "200 ok\r\n"}
  elsif($cmd eq 'EPSV'){ $d=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',Listen=>1); print $c "229 ok (|||".$d->sockport."|)\r\n"}
  elsif($cmd eq 'LIST'){ my $o=ls($cwd);
    if(($arg//'') eq '-R'){ if($mode eq 'deny'){print $c "550 no options\r\n";next}
      if($mode ne 'ignore'&&$mode ne 'single'){ $o=".:\r\n$o"; for my $p(sort grep{/^\Q$cwd\E\//}keys %t){ my $q=substr $p,length $cwd; $o.="\r\n.$q:\r\n".ls($p)} $o=substr $o,0,int(length($o)/2) if $mode eq 'cut' } }
    print $c "150 go\r\n"; my $x=$d->accept; print $x $o; close $x; print $c "226 done\r\n" }
  elsif($cmd eq 'QUIT'){print $c "221 bye\r\n";exit} else{print $c "502 no\r\n"} } exit }
