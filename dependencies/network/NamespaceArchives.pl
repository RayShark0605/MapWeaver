use strict;
use warnings;
use Getopt::Long qw(GetOptions);
use File::Path qw(make_path);
use File::Spec;
use Digest::SHA qw(sha256_hex);
use JSON::PP;
use FindBin;
use lib $FindBin::Bin;
use NamespaceCoff qw(RewriteObject);

# 只处理显式给出的已构建静态库；不搜索宿主库，不改代码指令或运行时依赖。
# MSVC归档成员可带目录，逐成员处理避免GNU objcopy直接解包这类归档时失败。
my ($nm, $objcopy, $librarian, $style, $output, $imports_file);
my $profile = 'network';
GetOptions('nm=s' => \$nm, 'objcopy=s' => \$objcopy, 'librarian=s' => \$librarian, 'style=s' => \$style, 'output=s' => \$output, 'imports=s' => \$imports_file, 'profile=s' => \$profile) or die "Invalid namespace preparation arguments\n";
defined($_) && length($_) or die "Explicit namespace preparation tools and output are required\n" for ($nm, $librarian, $style, $output, $imports_file);
$style =~ /^(msvc|gnu)$/ or die "Unsupported archive style\n";
defined($objcopy) && length($objcopy) or die "Explicit GNU objcopy is required\n" if $style eq 'gnu';
($profile eq 'network' && @ARGV == 3) || (($profile eq 'jpeg' || $profile eq 'lcms') && @ARGV == 1) || ($profile eq 'webp' && @ARGV == 2) or die "Unexpected archive set for selected backend\n";
!-e $output or die "Namespace output already exists; do not overwrite\n";
make_path($output);
my @libraries;
my %symbols;
my @compiler_constants;
my %imports;
open(my $imports_input, '<:raw', $imports_file) or die "Explicit private C API imports are required\n";
while (my $line = <$imports_input>)
{
    $line =~ s/\r?\n$//;
    $line =~ /^[A-Za-z_]\w*$/ or die "Invalid private C API import\n";
    exists($imports{$line}) and die "Duplicate private C API import\n";
    $imports{$line} = 1;
}
close($imports_input);
for my $argument (@ARGV)
{
    my ($name, $path) = split(/=/, $argument, 2);
    defined($path) && ($profile eq 'network' ? $name =~ /^(crypto|ssl|curl)$/ : $profile eq 'webp' ? $name =~ /^webp(decoder|demux)$/ : $name eq $profile) or die "Invalid native archive input\n";
    $profile ne 'webp' || !grep({ $_->{name} eq $name } @libraries) or die "Duplicate WebP native archive\n";
    open(my $input, '<:raw', $path) or die "Cannot read explicit native archive\n";
    my $bytes = do { local $/; <$input> };
    close($input);
    substr($bytes, 0, 8) eq "!<arch>\n" or die "Unsupported native archive container\n";
    push(@libraries, {name => $name, path => $path, bytes => $bytes, sha256 => sha256_hex($bytes)});
    open(my $pipe, '-|', $nm, '--defined-only', '--extern-only', '--format=posix', $path) or die "Cannot run explicit symbol inventory\n";
    while (my $line = <$pipe>)
    {
        next if $line =~ /^\s*$/ || $line =~ /\]:\s*$/;
        $line =~ /^(\S+)\s+([A-Za-z?])\s+[0-9a-fA-F]*(?:\s+[0-9a-fA-F]*)?\s*$/ or die "Unrecognized symbol inventory line\n";
        my ($symbol, $type) = ($1, $2);
        next if $type eq 'A'; # 编译器/平台绝对元信息不属于后端实例状态。
        next if $symbol =~ /^Rtl/; # Windows头提供的平台内联/弱别名，不是后端拥有的状态。
        next if $symbol =~ /^__isa_available(?:_default)?$/; # MSVC平台CPU能力回退，与库分配/初始化状态无关。
        next if $symbol =~ /^_Avx2WmemEnabled(?:WeakValue)?$/; # 同一平台的wmem CPU分派回退。
        if ($type eq 'R' && $symbol =~ /^(?:\?\?_C\@|__real\@|__xmm\@)/)
        {
            push(@compiler_constants, $symbol);
            next; # 只读、内容寻址的编译器常量可由链接器合并，不共享可变库状态。
        }
        $type =~ /^[TBCDGSRVWuv]$/ or die "Unexpected externally defined symbol category\n";
        $symbol !~ /\s/ or die "Whitespace in external symbol name\n";
        $symbols{$symbol} = $profile eq 'webp' ? "MapWeaverPrivate_Webp_$symbol" : $profile eq 'lcms' ? "MapWeaverPrivate_Lcms_$symbol" : "MapWeaverPrivate_$symbol";
    }
    close($pipe) or die "Native symbol inventory failed\n";
}
my @names = sort(keys(%symbols));
@names > ($profile eq 'network' ? 1000 : 100) or die "Incomplete fixed backend symbol inventory\n";
my $map = File::Spec->catfile($output, 'symbols.map');
my $header = File::Spec->catfile($output, $profile eq 'jpeg' ? 'PrivateJpegSymbols.h' : $profile eq 'webp' ? 'PrivateWebpSymbols.h' : $profile eq 'lcms' ? 'PrivateLcmsSymbols.h' : 'PrivateSymbols.h');
open(my $map_file, '>:raw', $map) or die "Cannot write derived symbol map\n";
open(my $header_file, '>:raw', $header) or die "Cannot write private consumer header\n";
print {$header_file} $profile ne 'network' ? "#pragma once\n" : "#pragma once\n#ifdef _WIN32\n#ifndef NOMINMAX\n#define NOMINMAX\n#endif\n#endif\n#include <curl/curl.h>\n#include <openssl/ssl.h>\n// Private C++14 imports use the real fixed header types, never guessed prototypes.\nextern \"C\"\n{\n";
for my $name (sort(keys(%imports)))
{
    exists($symbols{$name}) or die "Required private C API import is absent from fixed archives\n";
    print {$header_file} "extern decltype(::$name) $symbols{$name};\n" if $profile eq 'network';
}
print {$header_file} "}\n" if $profile eq 'network';
for my $name (@names)
{
    print {$map_file} "$name $symbols{$name}\n";
    print {$header_file} "#define $name $symbols{$name}\n" if exists($imports{$name});
}
close($map_file);
close($header_file);
my @outputs;
for my $library (@libraries)
{
    my $directory = File::Spec->catdir($output, $library->{name});
    make_path($directory);
    my $position = 8;
    my @objects;
    while ($position < length($library->{bytes}))
    {
        my $archive_header = substr($library->{bytes}, $position, 60);
        length($archive_header) == 60 && substr($archive_header, 58, 2) eq "`\n" or die "Malformed native archive header\n";
        my $name = substr($archive_header, 0, 16);
        $name =~ s/\s+$//;
        my $length = substr($archive_header, 48, 10);
        $length =~ /^\s*(\d+)\s*$/ or die "Invalid archive member length\n";
        $length = 0 + $1;
        $length <= length($library->{bytes}) - $position - 60 or die "Truncated native archive member\n";
        my $data = substr($library->{bytes}, $position + 60, $length);
        $position += 60 + $length + ($length % 2);
        next if $name eq '/' || $name eq '//' || $name eq '/SYM64/';
        if ($style eq 'msvc')
        {
            length($data) >= 20 && (unpack('v', substr($data, 0, 2)) == 0x8664 || (substr($data, 0, 4) eq "\0\0\xff\xff" && unpack('v', substr($data, 6, 2)) == 0x8664)) or die "Expected actual x64 COFF object member\n";
        }
        else
        {
            substr($data, 0, 4) eq "\x7fELF" or die "Expected actual ELF object member\n";
        }
        my $index = scalar(@objects);
        my $original = File::Spec->catfile($directory, sprintf('original-%05d.obj', $index));
        my $derived = File::Spec->catfile($directory, sprintf('private-%05d.obj', $index));
        open(my $member, '>:raw', $original) or die "Cannot write isolated archive member\n";
        print {$member} $data;
        close($member);
        if ($style eq 'msvc')
        {
            my $private_data = RewriteObject($data, \%symbols);
            open(my $private_member, '>:raw', $derived) or die "Cannot write isolated COFF member\n";
            print {$private_member} $private_data;
            close($private_member);
        }
        else
        {
            system($objcopy, "--redefine-syms=$map", $original, $derived) == 0 or die "Native object symbol isolation failed\n";
        }
        push(@objects, $derived);
    }
    @objects or die "Empty backend native archive\n";
    my $response = File::Spec->catfile($directory, 'objects.rsp');
    open(my $response_file, '>:raw', $response) or die "Cannot write librarian input\n";
    for my $object (@objects)
    {
        $object =~ tr{\\}{/};
        print {$response_file} "\"$object\"\n";
    }
    close($response_file);
    my $filename = $style eq 'msvc' ? "mapweaver_$library->{name}.lib" : "libmapweaver_$library->{name}.a";
    my $destination = File::Spec->catfile($output, $filename);
    my @arguments = $style eq 'msvc' ? ('/nologo', "/OUT:$destination", "\@$response") : ('rcs', $destination, "\@$response");
    system($librarian, @arguments) == 0 or die "Native archive indexing failed\n";
    open(my $audit, '-|', $nm, '--defined-only', '--extern-only', '--format=posix', $destination) or die "Cannot inspect private archive\n";
    my $num_private = 0;
    while (my $line = <$audit>)
    {
        if ($line =~ /^(\S+)\s+([A-Za-z?])\s/)
        {
            exists($symbols{$1}) and die "Original externally visible backend symbol survived isolation\n";
            $num_private++ if $1 =~ /^MapWeaverPrivate_/;
        }
    }
    close($audit) or die "Private archive audit failed\n";
    $num_private > 0 or die "Private symbol set missing\n";
    open(my $finished, '<:raw', $destination) or die "Private archive disappeared\n";
    my $finished_bytes = do { local $/; <$finished> };
    close($finished);
    push(@outputs, {name => $library->{name}, filename => $filename, sha256 => sha256_hex($finished_bytes), numMembers => scalar(@objects), numPrivateSymbols => $num_private, sourceArchiveSha256 => $library->{sha256}});
}
open(my $receipt, '>:raw', File::Spec->catfile($output, 'namespace-receipt.json')) or die "Cannot write namespace evidence\n";
open(my $header_input, '<:raw', $header) or die "Cannot read private imports header\n";
my $header_bytes = do { local $/; <$header_input> };
close($header_input);
print {$receipt} JSON::PP->new->canonical->pretty->encode({prefix => 'MapWeaverPrivate_', privateHeaderSha256 => sha256_hex($header_bytes), numRenamedSymbols => scalar(@names), numPrivateImports => scalar(keys(%imports)), numReadonlyCompilerConstants => scalar(@compiler_constants), archives => \@outputs});
close($receipt);
print "Prepared and audited private static backend symbol namespace\n";
