#!/usr/bin/env perl
# Runs and controls the test build (make DEV_REMOTE=1) on a Switch in the same network.
#   start [IP]           first start: Sphaira must be open with NXlink on (the default),
#                        or hbmenu waiting after pressing Y
#   load                 replace the running app with the newest build and restart it
#   press DOWN DOWN A    press buttons one after another (DOWN*5 repeats)
#   hold DOWN 60         hold a button for that many frames (60 = 1 second)
#   touch X Y [FRAMES [X2 Y2]]  a finger on the 1280x720 screen, which can move
#   text WORDS           answer for the next time the app opens the keyboard
#   shot FILE.png        screenshot of the app
#   log | ping | quit
#   download MB [KB [MB]]  download speed: size, curl buffer, offset in the file
#   parallel MB N [MB]   the same over N connections at once
#   receive MB           network speed from this computer, without FTP
#   mode [wlan] [boost]  favour Wi-Fi over Bluetooth, raise the CPU clock
#   udp MB_PER_SECOND    what the Wi-Fi can carry without TCP, for 3 seconds
#   write MB sd|nand     storage speed
#   installed            titles on the console and what the server has for them
#   dryrun [off]         installations stop after reading the file; counts the files on the SD card
#   find TEXT            files in the saved list whose path contains the text
#   tree DEPTH FOLDER    every file below a folder of the FTP server, not only games
#   card FOLDER          files below a folder of the SD card
#   many N SECONDS FOLDER  speed of reading many files with N connections
#   https URL            downloads with a certificate check, as app updates do; shows the SHA-256
#   leak                 does not close the ssl service this time; see "free handles" of ping
#   pretend TITLE_ID     lists updates and DLC as if this game were installed
#   offline SECONDS [break]  no network, except for these commands; "break" ends the connections
#   version X.Y.Z        the app believes to have this version, to test updating
#   unsigned [off]       treats every signature as invalid; shows whether they are checked
#   queue [missing]      files waiting; "missing" adds one that does not exist
#   content TITLE_ID     whether the files of an installed game are all there
#   network [KB KB N]    receive buffer, its maximum, efficiency; applies after load
# Several commands can be joined with "then": press A then shot a.png
use strict;
use warnings;
use Compress::Raw::Zlib;
use IO::Select;
use IO::Socket::INET;
use Time::HiRes qw(time);

my $PORT = $ENV{SWITCH_PORT} || 28780;
my $OUT = 'build/dev';
my $NRO = 'cyberfoil-dev.nro';
$| = 1;

sub saved_ip {
    return $ENV{SWITCH_IP} if $ENV{SWITCH_IP};
    open my $file, '<', "$OUT/switch-ip" or die "Run first: tools/dev.sh switch start IP\n";
    chomp(my $ip = <$file>);
    return $ip;
}

# Returns (text, data), or dies with the answer of the app.
# The network of the Switch may drop a connection. The command is then sent again
# with the same number, so that the app does not carry it out twice.
my $number = 0;
sub request {
    my ($line, $body, $tries, $meanwhile) = @_;
    return request_once(@_) if defined $body || $meanwhile;
    $line = "#$$-" . time . '-' . ++$number . " $line";
    for my $attempt (1 .. 5) {
        my @answer = eval { request_once($line, undef, $tries) };
        return wantarray ? @answer : $answer[0] unless $@;
        die $@ if $attempt == 5 || $@ !~ /closed without an answer|cut off/;
        select undef, undef, undef, 0.5 * $attempt;
    }
}

sub request_once {
    my ($line, $body, $tries, $meanwhile) = @_;
    my ($socket, $problem);
    for (1 .. ($tries || 4)) {
        $socket = IO::Socket::INET->new(PeerAddr => saved_ip(), PeerPort => $PORT, Proto => 'tcp', Timeout => 3) and last;
        $problem = $@;
        select undef, undef, undef, 0.5;
    }
    die "The app does not answer ($problem). Is it running, started from this computer?\n" unless $socket;
    binmode $socket;
    local $SIG{PIPE} = 'IGNORE';
    local $SIG{ALRM} = sub { die "No answer in time\n" };
    alarm 110;
    print $socket "$line\n";
    print $socket $body if defined $body;
    $socket->flush;
    $meanwhile->() if $meanwhile;
    my $header = <$socket>;
    die "The connection was closed without an answer\n" unless defined $header;
    chomp $header;
    my ($state, $size, $text) = split / /, $header, 3;
    my $data = '';
    while (length($data) < $size) {
        my $count = read $socket, $data, $size - length($data), length($data);
        die "The answer was cut off\n" unless $count;
    }
    alarm 0;
    die "$text\n" if $state ne 'OK';
    return ($text, $data);
}

# Asks over UDP whether the launcher is ready. An empty TCP connection would do
# too, but some versions of Sphaira wait on it forever.
sub wait_for_launcher {
    my ($ip, $seconds) = @_;
    my $udp = IO::Socket::INET->new(LocalPort => 28771, Proto => 'udp') or die "Port 28771 is in use: $!\n";
    my $ready = IO::Select->new($udp);
    my $until = time + $seconds;
    while (time < $until) {
        $udp->send('nxboot', 0, pack_sockaddr_in(28280, inet_aton($ip)));
        next unless $ready->can_read(2);
        my $from = $udp->recv(my $answer, 64) or next;
        return if $answer eq 'bootnx' && inet_ntoa((unpack_sockaddr_in($from))[1]) eq $ip;
    }
    die "No launcher is ready at $ip. Open Sphaira (NXlink on), or press Y in hbmenu.\n";
}

# The nxlink protocol, spoken directly: nxlink itself can hang without a message.
sub send_to_launcher {
    my ($ip, $name) = @_;
    open my $file, '<:raw', $NRO or die "Build first: tools/dev.sh switch build\n";
    my $socket = IO::Socket::INET->new(PeerAddr => $ip, PeerPort => 28280, Proto => 'tcp', Timeout => 5)
        or die "Nothing is waiting at $ip. Open Sphaira, or press Y in hbmenu.\n";
    binmode $socket;
    my $step = 'greeting';
    local $SIG{PIPE} = 'IGNORE';
    local $SIG{ALRM} = sub { die "The launcher stopped answering (step: $step)\n" };
    my $answer = sub {
        alarm 20;
        my $got = read $socket, my $bytes, 4;
        alarm 0;
        die "The launcher closed the connection (step: $step)\n" unless $got && $got == 4;
        my $code = unpack 'l<', $bytes;
        die "The launcher refused the file (step: $step, code $code)\n" if $code;
    };
    print $socket pack('V', length $name), $name, pack('V', -s $file);
    $socket->flush;
    $answer->();
    $step = 'upload';
    my ($zlib) = Compress::Raw::Zlib::Deflate->new(-Level => 1, -AppendOutput => 1);
    my $packed = '';
    my $flush = sub {
        while (length($packed) >= $_[0] && length $packed) {
            my $part = substr $packed, 0, 16384, '';
            alarm 20;
            print $socket pack('V', length $part), $part or die "The launcher closed the connection (step: $step)\n";
        }
        alarm 0;
    };
    while (read $file, my $block, 65536) {
        $zlib->deflate($block, $packed);
        $flush->(16384);
    }
    $zlib->flush($packed);
    $flush->(0);
    $socket->flush;
    $answer->();
    print $socket pack('V', 0);
    $socket->flush;
    print "sent, waiting for the app\n";
}

sub wait_for_app {
    my $slot = shift;
    for (1 .. 40) {
        sleep 1;
        my ($text) = eval { request('PING', undef, 1) };
        if ($text && (!$slot || index($text, $slot) == 0)) { print "$text\n"; return; }
    }
    die "The app did not come back within 40 seconds\n";
}

sub run {
    my ($name, @rest) = @_;
    if ($name eq 'start') {
        my $ip = shift @rest || saved_ip();
        mkdir 'build'; mkdir $OUT;
        wait_for_launcher($ip, $ENV{SWITCH_WAIT} || 30);
        send_to_launcher($ip, 'cyberfoil-dev-a.nro');
        open my $file, '>', "$OUT/switch-ip" or die $!;
        print $file "$ip\n";
        close $file;
        wait_for_app('cyberfoil-dev-a');
    } elsif ($name eq 'load') {
        open my $file, '<:raw', $NRO or die "Build first: tools/dev.sh switch build\n";
        my $body = do { local $/; <$file> };
        my ($slot) = request('LOAD ' . length $body, $body);
        wait_for_app($slot);
    } elsif ($name eq 'press') {
        for (@rest) {
            my ($button, $count) = split /\*/, uc;
            request("PRESS $button") for 1 .. ($count || 1);
        }
    } elsif ($name eq 'hold') {
        request('PRESS ' . uc($rest[0]) . ' ' . ($rest[1] || 60));
    } elsif ($name eq 'touch') {
        request("TOUCH @rest");
    } elsif ($name eq 'text') {
        request("TEXT @rest");
    } elsif ($name eq 'shot') {
        my $path = $rest[0] || "$OUT/screen.png";
        my (undef, $data) = request('SHOT');
        open my $file, '>:raw', $path or die "$path: $!\n";
        print $file $data;
        close $file;
        print "$path (", length $data, " bytes)\n";
    } elsif ($name eq 'find' || $name eq 'tree' || $name eq 'card') {
        print +(request(uc($name) . " @rest"))[1];
    } elsif ($name eq 'log' || $name eq 'installed') {
        print +(request(uc $name))[1];
    } elsif ($name eq 'ping' || $name eq 'quit') {
        print +(request(uc $name))[0], "\n";
    } elsif ($name =~ /^(download|parallel|write|network|mode|content|queue|pretend|leak|many|unsigned|offline|version|dryrun|https)$/) {
        print "$name @rest: ", (request(join ' ', uc $name, @rest))[0], "\n";
    } elsif ($name eq 'receive') {
        my $size = ($rest[0] || 50) * 1024 * 1024;
        print "receive: ", (request("RECEIVE $size", "\0" x $size))[0], "\n";
    } elsif ($name eq 'udp') {
        my $rate = ($rest[0] || 15) * 1024 * 1024;
        my $udp = IO::Socket::INET->new(PeerAddr => saved_ip(), PeerPort => 28781, Proto => 'udp') or die $@;
        my ($sent, $seconds) = (0, 0);
        my ($text) = request('UDP 3', undef, undef, sub {
            select undef, undef, undef, 0.3;
            my $packet = "\0" x 1400;
            my $start = time;
            while (($seconds = time - $start) < 3) {
                if ($sent > $rate * $seconds) { select undef, undef, undef, 0.001; next }
                $sent += 1400 if defined $udp->send($packet);
            }
        });
        printf "udp: sent %.1f MB/s, %s\n", $sent / 1048576 / $seconds, $text;
    } elsif ($name eq 'wait') {
        select undef, undef, undef, $rest[0] || 1;
    } else {
        die "Unknown command $name\n";
    }
}

my @command;
if (!@ARGV) { open my $self, '<', $0; while (<$self>) { print if /^#/ && !/^#!/; last if /^use/ } exit 2 }
for (@ARGV, 'then') {
    if ($_ ne 'then') { push @command, $_; next }
    next unless @command;
    eval { run(@command); 1 } or do { print STDERR "$command[0]: $@"; exit 1 };
    @command = ();
}
