# SyntaxError for `yield` in an eval'd class body: backtrace is the eval path alone, no locations; other eval syntax errors keep the caller's (2026-10-25).
[ '/(/', 'class Foo; yield; end', '/\\k<x>/', 'def m(...) = foo(...); def n = foo(...)' ].each do |src|
  e = begin eval(src); rescue SyntaxError => ex; ex; end
  p [src, e.class, e.backtrace, e.backtrace_locations.nil?]
end
e = begin eval "class Foo; yield; end"; rescue SyntaxError => ex; ex; end
p e.backtrace, e.message
def m = eval("def x; yield; end; class Q; yield; end")
e = begin m; rescue SyntaxError => ex; ex; end
p e.backtrace, e.backtrace_locations
e = begin eval("break"); rescue SyntaxError => ex; ex; end
p e.backtrace, e.backtrace_locations&.size, e.message
