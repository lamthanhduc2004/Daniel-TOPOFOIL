# Flat library: N game folders. mode: tree (LIST -R) | list (no -R) | mlsd (dates in UTC) | nested (tree with DLC folders). 3 ms per command.
# "SITE NEW" adds one game folder and one file to an existing folder.
use strict; use IO::Socket::INET; $|=1; my($port,$mode,$n,$slow,$log)=@ARGV; $SIG{CHLD}='IGNORE';
my $s=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>$port,Listen=>20,ReuseAddr=>1) or die $!; alarm 110; my $new="$log.new"; unlink $new;
sub kids{ my $p=shift; my $a=-e $new; if($p eq '/games'){return((map{["d","Game $_",$_==5&&$a?1:0]}1..$n),$a?["d","Added",1]:())}
 if($p=~m{^/games/Game (\d+)$}){return(["f","game $1 [v0].nsp"],($1==5&&$a?["f","extra.nsp"]:()),($mode eq 'nested'?["d","DLC",0]:()))}
 if($p=~m{^/games/Game \d+/DLC$}){return(["f","dlc.nsz"])} return $p eq '/games/Added'&&$a?(["f","added.nsp"]):() }
my @now=gmtime; my @m=qw(Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec);
sub ls{ my $r="total 1\r\n"; for(kids($_[0])){ my($k,$nm,$a)=@$_; $r.=($k eq 'd'?'drwxr-xr-x':'-rw-r--r--')." 1 u g 77 ".($a?sprintf("%s %2d %02d:%02d",$m[$now[4]],@now[3,2,1]):"Jan  1  2024")." $nm\r\n"} $r }
sub ml{ join '',map{ my($k,$nm,$a)=@$_; 'type='.($k eq 'd'?'dir':'file;size=77').';modify='.($a?sprintf("%04d%02d%02d%02d%02d%02d",$now[5]+1900,$now[4]+1,@now[3,2,1,0]):'20240101000000')."; $nm\r\n"}kids($_[0]) }
while(1){ my $c=$s->accept or next; my $pid=fork; if($pid){close $c;next} close $s; $c->autoflush(1); my($cwd,$d)=('/'); print $c "220 ready\r\n"; $SIG{PIPE}='IGNORE';
 while(my $l=<$c>){ $l=~s/\r?\n//; my($cmd,$arg)=split / /,$l,2; $cmd=uc $cmd; select undef,undef,undef,0.003; open my $f,'>>',$log; print $f "$cmd ".($cmd eq 'PASS'?'*':$arg//'')."\n"; close $f;
  if($cmd eq 'USER'){print $c "331 pw\r\n"} elsif($cmd eq 'PASS'){print $c "230 ok\r\n"} elsif($cmd eq 'PWD'){print $c "257 \"/\"\r\n"}
  elsif($cmd eq 'CWD'){$cwd=$arg;print $c "250 ok\r\n"} elsif($cmd=~/^(TYPE|OPTS)$/){print $c "200 ok\r\n"} elsif($cmd eq 'SITE'){open my $x,'>',$new;print $c "200 ok\r\n"}
  elsif($cmd eq 'EPSV'){ $d=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',Listen=>1); print $c "229 ok (|||".$d->sockport."|)\r\n"}
  elsif($cmd eq 'MLSD'&&$mode eq 'mlsd'){print $c "150 go\r\n"; my $x=$d->accept; print $x ml($cwd); close $x; print $c "226 done\r\n"}
  elsif($cmd eq 'LIST'){ print $c "150 go\r\n"; my $x=$d->accept; if(($arg//'') eq '-R'&&$mode=~/tree|nested/){ my $i=0; print $x ".:\r\n".ls($cwd); my $w=$slow/($n/200+1);
     for(1..$n){ print $x "\r\n./Game $_:\r\n".ls("$cwd/Game $_"); print $x "\r\n./Game $_/DLC:\r\n".ls("$cwd/Game $_/DLC") if $mode eq 'nested'; select undef,undef,undef,$w if ++$i%200==0} print $x "\r\n./Added:\r\n".ls("$cwd/Added") if -e $new }
    else{print $x ls($cwd)} close $x; print $c "226 done\r\n" }
  elsif($cmd eq 'QUIT'){print $c "221 bye\r\n";exit} else{print $c "502 no\r\n"} } exit }
