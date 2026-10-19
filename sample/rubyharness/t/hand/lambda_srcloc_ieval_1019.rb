# a lambda's source_location is the line of its `{` / `do`; instance_eval(&lambda) keeps lambda semantics
l = ->(x,
  y) do
end
p l.source_location[1]
m = -> { }
p m.source_location[1], (->(a) {
}).source_location[1]
x = :ng
begin
  x = instance_eval(&->(_) { return :ok })
rescue LocalJumpError => e
  p e.class
end
p x
p((instance_eval(&->() { 1 }) rescue $!), 1.instance_eval(&->(v) { [v, self] }), "s".instance_eval(&->(v) { next :n }))
def a
  -> do Proc.new { return :a } end.call.call
end
p((a rescue $!.class))
