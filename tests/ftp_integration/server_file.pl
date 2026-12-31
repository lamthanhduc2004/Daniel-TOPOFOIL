# Minimal test FTP server: serves one generated file on 127.0.0.1.
use strict; use IO::Socket::INET; $|=1; $SIG{CHLD}='IGNORE';
my ($port,$size,$drop,$log)=@ARGV; # drop: bytes per RETR before the link is cut (0=never)
my $block=join '',map{pack 'N',$_*2654435761&0xffffffff}0..16383; # 64 KiB, position mixed in below
my $s=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',LocalPort=>$port,Listen=>20,ReuseAddr=>1) or die $!;
my $end=time+100; alarm 100;
while(my $c=$s->accept){ my $pid=fork; if($pid){close $c;next} close $s; $c->autoflush(1); my($rest,$d)=(0);
 print $c "220 ready\r\n";
 while(my $l=<$c>){ $l=~s/\r?\n//; my($cmd,$arg)=split / /,$l,2; $cmd=uc $cmd; open my $f,'>>',$log; print $f "$cmd ".($cmd eq 'PASS'?'*':$arg//'')."\n"; close $f;
  if($cmd eq 'USER'){print $c "331 pw\r\n"} elsif($cmd eq 'PASS'){print $c $arg eq 'secret'?"230 ok\r\n":"530 no\r\n"}
  elsif($cmd eq 'PWD'){print $c "257 \"/\"\r\n"} elsif($cmd=~/^(CWD|TYPE|OPTS)$/){print $c "250 ok\r\n"}
  elsif($cmd eq 'EPSV'){ $d=IO::Socket::INET->new(LocalAddr=>'127.0.0.1',Listen=>1); print $c "229 ok (|||".$d->sockport."|)\r\n"}
  elsif($cmd eq 'SIZE'){print $c "213 $size\r\n"} elsif($cmd eq 'REST'){$rest=$arg;print $c "350 ok\r\n"}
  elsif($cmd eq 'RETR'){ if($arg!~/game/){print $c "550 none\r\n";next}
    print $c "150 go\r\n"; my $x=$d->accept; my $pos=$rest; my $sent=0; $rest=0; local $SIG{PIPE}='IGNORE';
    while($pos<$size){ my $b=int($pos/65536); my $o=$pos%65536; my $chunk=substr(pack('N',$b).substr($block,4),$o); $chunk=substr($chunk,0,$size-$pos) if length $chunk>$size-$pos;
      if($drop && $sent+length $chunk>$drop){$chunk=substr($chunk,0,$drop-$sent)} my $n=length $chunk?syswrite($x,$chunk):0; last unless $n; $pos+=$n;$sent+=$n; last if $drop&&$sent>=$drop }
    close $x; if($pos<$size&&$drop&&$sent>=$drop){close $c;exit} print $c $pos<$size?"426 cut\r\n":"226 done\r\n"; }
  elsif($cmd eq 'QUIT'){print $c "221 bye\r\n";exit} else{print $c "502 no\r\n"} } exit }
