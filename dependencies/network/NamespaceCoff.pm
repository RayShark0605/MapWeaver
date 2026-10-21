package NamespaceCoff;
use strict;
use warnings;
use Exporter 'import';
our @EXPORT_OK = qw(RewriteObject);

sub Invalid
{
    die "CoffNamespaceInvalid: $_[0]\n";
}

# 保留符号记录数量、顺序、辅助记录和全部重定位索引；只改外部名称及尾部字符串表。
# 不让通用objcopy重写COFF弱别名辅助记录，也不改指令/段内容或注入运行时代码。
sub RewriteObject
{
    my ($data, $mapping) = @_;
    length($data) >= 20 or Invalid('short object');
    my ($header_size, $symbol_size, $symbol_offset, $num_symbols, $num_sections);
    if (substr($data, 0, 4) eq "\0\0\xff\xff")
    {
        length($data) >= 56 && unpack('v', substr($data, 6, 2)) == 0x8664 or Invalid('unsupported bigobj');
        ($header_size, $symbol_size) = (56, 20);
        ($num_sections, $symbol_offset, $num_symbols) = unpack('VVV', substr($data, 44, 12));
    }
    else
    {
        unpack('v', substr($data, 0, 2)) == 0x8664 or Invalid('unsupported machine');
        $header_size = 20 + unpack('v', substr($data, 16, 2));
        $symbol_size = 18;
        $num_sections = unpack('v', substr($data, 2, 2));
        ($symbol_offset, $num_symbols) = unpack('VV', substr($data, 8, 8));
    }
    $num_sections <= (length($data) - $header_size) / 40 or Invalid('section table escapes object');
    return $data if $symbol_offset == 0 && $num_symbols == 0;
    $symbol_offset >= $header_size + $num_sections * 40 && $symbol_offset <= length($data) - 4 or Invalid('symbol offset');
    $num_symbols <= (length($data) - $symbol_offset - 4) / $symbol_size or Invalid('truncated symbol table');
    my $strings_offset = $symbol_offset + $num_symbols * $symbol_size;
    my $strings_size = unpack('V', substr($data, $strings_offset, 4));
    $strings_size >= 4 && $strings_offset + $strings_size == length($data) or Invalid('unsupported string table layout');
    for my $index (0 .. $num_sections - 1)
    {
        my $section = substr($data, $header_size + $index * 40, 40);
        next unless substr($section, 0, 8) eq '.drectve';
        my ($size, $offset) = unpack('VV', substr($section, 16, 8));
        $offset <= length($data) && $size <= length($data) - $offset or Invalid('directive section bounds');
        my $directives = substr($data, $offset, $size);
        while ($directives =~ m{/(?:alternatename|include|export):([^\s]+)}ig)
        {
            for my $name (split(/[=,]/, $1))
            {
                exists($mapping->{$name}) and Invalid("owned symbol requires directive adaptation: $name");
            }
        }
    }
    my $symbols = substr($data, $symbol_offset, $num_symbols * $symbol_size);
    my $strings = substr($data, $strings_offset, $strings_size);
    my %offsets;
    my $index = 0;
    while ($index < $num_symbols)
    {
        my $position = $index * $symbol_size;
        my ($storage, $num_auxiliary) = unpack('CC', substr($symbols, $position + $symbol_size - 2, 2));
        $index + $num_auxiliary < $num_symbols or Invalid('auxiliary records escape symbol table');
        my $name;
        if (unpack('V', substr($symbols, $position, 4)) == 0)
        {
            my $offset = unpack('V', substr($symbols, $position + 4, 4));
            if ($offset == 0)
            {
                $name = '';
            }
            else
            {
                $offset >= 4 && $offset < $strings_size or Invalid('symbol name offset');
                my $end = index($strings, "\0", $offset);
                $end >= $offset && $end < $strings_size or Invalid('unterminated symbol name');
                $name = substr($strings, $offset, $end - $offset);
            }
        }
        else
        {
            $name = substr($symbols, $position, 8);
            $name =~ s/\0.*$//s;
        }
        if (($storage == 2 || $storage == 105) && exists($mapping->{$name}))
        {
            my $replacement = $mapping->{$name};
            length($replacement) > 0 && $replacement !~ /\0/ or Invalid('invalid replacement name');
            if (!exists($offsets{$replacement}))
            {
                $offsets{$replacement} = length($strings);
                $strings .= $replacement . "\0";
            }
            substr($symbols, $position, 8, pack('VV', 0, $offsets{$replacement}));
        }
        $index += 1 + $num_auxiliary;
    }
    length($strings) <= 0xffffffff or Invalid('string table overflow');
    substr($strings, 0, 4, pack('V', length($strings)));
    return substr($data, 0, $symbol_offset) . $symbols . $strings;
}

1;
