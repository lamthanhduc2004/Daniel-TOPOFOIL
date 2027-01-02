# Checks romfs/lang/vi.json: every text has a translation with the same values.
# Usage: perl tests/translations.pl [--list]   (--list prints the missing ones)
use strict;
use warnings;
use JSON::PP;
binmode STDOUT, ":utf8";

sub read_file { open my $file, '<:raw', $_[0] or die "$_[0]: $!"; local $/; my $text = <$file>; $text =~ s/\r\n/\n/g; return $text; }
my ($english, $vietnamese) = map { decode_json(read_file("romfs/lang/$_.json")) } 'en', 'vi';
my @problems;

sub values_of { return join ' ', sort $_[0] =~ /\{(\d)\}/g; }
sub pictures { return join ' ', sort map { sprintf '%04X', ord } $_[0] =~ /([\x{E000}-\x{F8FF}])/g; }
sub compare {
    my ($name, $from, $to) = @_;
    if (!defined $to) { push @problems, "missing: $name"; return; }
    if (ref $from eq 'HASH') { compare("$name.$_", $from->{$_}, $to->{$_}) for sort keys %$from; return; }
    return if ref $from;
    push @problems, "other values: $name" if values_of($from) ne values_of($to);
    push @problems, "other buttons: $name" if pictures($from) ne pictures($to);
}
compare($_, $english->{$_}, $vietnamese->{$_}) for sort keys %$english;

# A C++ literal, which may be continued by the next one.
my $literal = qr/"(?:[^"\\]|\\.)*"(?:\s*"(?:[^"\\]|\\.)*")*/;
sub text_of {
    my ($text) = @_;
    $text =~ s/"\s*"(?=.)//gs;
    $text =~ s/^"|"$//g;
    $text = decode_json("[\"$text\"]")->[0];
    return $text;
}
my %texts;
for my $file (glob('source/*.cpp source/*/*.cpp')) {
    my $code = read_file($file);
    $texts{text_of($1)} //= $file while $code =~ /\bTr\(($literal)/g;
    while ($code =~ /\bTr\(\w+ \? ($literal) : ($literal)/g) { $texts{text_of($_)} //= $file for $1, $2; }
    $texts{text_of($1)} //= $file while $code =~ /\bfailure\.(?:category|summary|recommendation) = ($literal)/g;
}
# Translated where they are shown.
for my $file (map { "source/util/ftp_$_.cpp" } 'client', 'transfer') {
    my $code = read_file($file);
    $texts{text_of($1)} //= $file while $code =~ /(?:Fail\(|\{false, (?:true|false), |refused\.error = .*?[?:] |\? |: )($literal)(?! \+)(?=[);},\s])/g;
}
for my $file ('source/cheat_manager.cpp', 'source/remoteInstall.cpp', map { "source/util/$_.cpp" } 'save_sync', 'lan_discovery_scan', 'offline_db_update') {
    my $code = read_file($file);
    while ($code =~ /\b(?:error|outError|warning) = ($literal);/g) {
        my $text = text_of($1);
        # Only of use to the owner of the server.
        $texts{$text} //= $file unless $file =~ /remoteInstall|offline/ && $text =~ /index|payload|AES|curl|plain size|prebuilt|manifest/i;
    }
}
my $update = read_file('source/util/offline_db_update.cpp');
$texts{text_of($1)} //= 'the offline DB update' while $update =~ /($literal), \d+\.\d+[,)]/g;
my $remote = read_file('source/ui/remoteInstPage.cpp');
$texts{$1} //= 'the sections' while $remote =~ /Section\.title = "([^"]+)"/g;
$texts{$_} //= 'the sections of AeroFoil' for 'All', 'New', 'Recommended';
my $languages = read_file('source/util/ftp_localization.cpp');
$texts{$1} //= 'the languages' while $languages =~ /\{"[^"]+", "([^"]+)"\}/g;
my $side = read_file('source/ui/ftpPage.cpp');
if ($side =~ /for \(const char\* name : \{([^}]+)\}/) { my $names = $1; $texts{$1} //= 'the left menu' while $names =~ /"([^"]+)"/g; }

my $known = $vietnamese->{texts};
for my $text (sort { $texts{$a} cmp $texts{$b} || $a cmp $b } keys %texts) {
    next if $text !~ /[A-Za-z]{2}/ || $text =~ /^(HEAD|PFS0)$/;
    if (@ARGV && !defined $known->{$text}) { print JSON::PP->new->allow_nonref->encode($text), "\n"; next; }
    compare("$texts{$text}: $text", $text, $known->{$text});
}
for my $text (sort keys %$known) { push @problems, "unused: $text" if !exists $texts{$text}; }
print "$_\n" for @problems;
print scalar(keys %texts), " texts checked\n";
exit(@problems ? 1 : 0);
