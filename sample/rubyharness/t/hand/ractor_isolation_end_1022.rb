# at_exit / fork / END in a non-main Ractor raise Ractor::IsolationError (CRuby); END registers below the EXIT trap.
$VERBOSE = nil
p Ractor.new { at_exit { } rescue $! }.value
p Ractor.new { Process.fork rescue $! }.value
p Ractor.new { fork rescue $! }.value
r = Ractor.new do
  END { nil }
rescue Ractor::IsolationError => e
  e
end
p r.value
END { p :end1 }; at_exit { p :ae }; trap("EXIT") { p :tr }; END { p :end2 }; 2.times { END { p :once } }
eval("END { p :ev }")
