# prelude_ast.so wrote a srcloc's file as the bake's symbol id: a block in the prelude was named after another symbol
# ("$LOADED_FEATURES"), and `warn uplevel: 0` from it pointed there instead of the caller
def Warning.warn(m, **) = puts(m.sub(/\A.*\//, ""))
b = lambda { |x, y, &blk| blk.call(x + y) }.curry
c = b.call(2) { raise }
p c.call(3) { |v| v * 10 }
p [1].map { caller_locations(1, 1)[0].path == __FILE__ }
