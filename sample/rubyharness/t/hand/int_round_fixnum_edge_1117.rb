# Integer#round / floor / ceil with negative digits: a Fixnum near the edge can snap past the Fixnum range (Bignum result)
p((2**62-1).round(-3), (-(2**62)).round(-3), (-(2**62)).floor(-5), (2**62-1).ceil(-2), (2**62-1).floor(-2), (-(2**62)).ceil(-3))
p((2**62-1).truncate(-3), 12345.round(-2), -12345.floor(-2), 12345.ceil(-2), 15.round(-1), 25.round(-1, half: :even), (2**62-1).round(-1, half: :down))
p((2**61).round(-18), (2**62-1).round(-19), (2**62-1).round(-20))
