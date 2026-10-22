# Range#bsearch probes the same points as CRuby's BSEARCH (an open (low - 1, high] interval, the midpoint by the
# signs, over double_as_int64 for Float): the find-any mode returns the same zero, (0.0...) the same Float.
p (0.0...).bsearch { 0 }
p (0.0..).bsearch { |x| x >= 1.5 }
p (1.0...).bsearch { |x| x >= 1e10 }
p (-1.0..).bsearch { 0 }
p (..0.0).bsearch { 0 } rescue p $!
p (0.0..10.0).bsearch { 0 }
p (0.0..Float::INFINITY).bsearch { 0 }
seen = []; p (0..100).bsearch { |x| seen << x; x.between?(30, 70) ? 0 : (x < 30 ? 1 : -1) }; p seen
seen = []; p (0...100).bsearch { |x| seen << x; x >= 37 }; p seen
seen = []; p (-50..50).bsearch { |x| seen << x; x >= -7 }; p seen
seen = []; p (0.0..1.0).bsearch { |x| seen << x; x >= 0.3 }; p seen.size
seen = []; p (-1.0...2.0).bsearch { |x| seen << x; x >= 0.5 }; p seen.first(4)
p (1..1).bsearch { true }, (1...1).bsearch { true }, (5..1).bsearch { true }
p (0.0...0.0).bsearch { true }, (1.0..1.0).bsearch { |x| x >= 1 }
