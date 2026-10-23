# Time.utc / Time.local's usec is range-checked exactly: a Rational just below 1_000_000 (net-ftp's TIME_PARSER of
# "....99999999999999999") rounded up to 1e6 as a double and raised.  Out of range is "subsecx out of range", and a
# String usec is a decimal Integer (obj2subsecx).
u = ".99999999999999999".to_r * 1_000_000
p Time.utc(2037, 12, 31, 0, 0, 0, u), Time.utc(2037, 12, 31, 0, 0, 0, u) == Time.utc(2037, 12, 31, 0, 0, 0, 99999999999999999r / 100000000000)
p [-1, 1_000_000, 999999.9999999999, 1_000_000.0, -0.5, 1000000r, 999999999999r/1000000, "5", 123456].map { |v| (Time.utc(2000, 1, 1, 0, 0, 0, v).nsec rescue "#{$!.class}: #{$!.message}") }
p (Time.utc(2000, 1, 1, 0, 0, 0, "x") rescue [$!.class, $!.message])
