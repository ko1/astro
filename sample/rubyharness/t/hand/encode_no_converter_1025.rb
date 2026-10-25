# encode to an encoding CRuby has no converter for (Windows-1258, GB1988, macCentEuro, macThai): ConverterNotFoundError, ASCII-only still converts (2026-10-25).
%w[CP1258 Windows-1258 GB1988 macCentEuro macThai CP65001].each { |e| r = ("\u00e9".encode(e) rescue $!.class); r2 = ("A".encode(e).encoding rescue $!.class); p [e, r, r2] }
