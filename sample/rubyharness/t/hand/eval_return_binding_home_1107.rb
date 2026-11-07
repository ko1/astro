# a bare `return` in eval(String, binding) leaves the binding's home method (through its blocks) or lambda;
# a home that has returned, or a top-level block's chain with no method, is a LocalJumpError
def m9 = binding
begin
  eval("return 1", m9)
  p :no
rescue LocalJumpError => e
  p e.class, e.reason, e.exit_value
end

def m9b
  x = 1
  binding
end
begin
  eval("return 2", m9b)
  p :no
rescue LocalJumpError => e
  p e.class
end

# a block's binding whose home is the live top level
pr = proc { binding }
b = pr.call
begin
  eval("return 3", b)
  p :no
rescue LocalJumpError => e
  p e.class
end

# a block's binding whose home method has returned
def mk = proc { binding }
b = mk.call
begin
  eval("return 4", b)
  p :no
rescue LocalJumpError => e
  p e.class, e.reason, e.exit_value
end

# a block's binding inside a live method: the return leaves that method
def m
  b = [1].map { binding }[0]
  eval("return 5", b)
  6
end
p m

# a lambda's binding whose lambda has returned
def mkl = lambda { binding }
b = mkl.call
begin
  eval("return 7", b)
  p :no
rescue LocalJumpError => e
  p e.class
end

# a live method's own binding, with and without locals
def m7
  bd = binding
  eval("return 8", bd)
  9
end
p m7
def m8 = eval("return 10", binding)
p m8
p :after
