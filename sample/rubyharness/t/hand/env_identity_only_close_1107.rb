# the identity-only env of a non-capturing block sits in its frame's EP and closes at the frame's exit:
# "is the home frame still there" is read from the env, never from a stale cell of a dead frame
# 1. `$~` home one level deeper than the call site's cursor (used to read the caller's `$~`)
def mk3 = proc { $~ && $~[0] }
def mk_outer = mk3
def run3(x) = ("zzz" =~ /z/; x.call)
def run_deep(x) = run3(x)
"abc" =~ /b/
pr = mk_outer
p run3(pr)                            # nil
pr = mk_outer
p run_deep(pr)                        # nil
pr = mk3
p run_deep(pr)                        # nil

# 2. binding taken after the block param was reified: the shared level is widened, locals survive the return
def m1(&b)
  x = 10
  bd = binding
  [b, bd]
end
b1, bd1 = m1 {}
p bd1.local_variable_get(:x)          # 10

# 3. binding first, then a depth-0 proc in the same frame
def m2
  x = 20
  bd = binding
  pr = proc { 1 }
  [pr, bd]
end
pr2, bd2 = m2
p bd2.local_variable_get(:x)          # 20
p pr2.call                            # 1

# 4. a capturing closure after an identity-only env in the same frame
def m3(&b)
  x = 30
  pr = proc { x }
  [b, pr]
end
b3, pr3 = m3 {}
p pr3.call                            # 30
p b3.call                             # nil

# 5. nested block: a depth-0 proc, then a capturing one, in the same block frame
def m4
  r = nil
  [1].each { |a| pr0 = proc { 4 }; r = [pr0, proc { a + 40 }] }
  r
end
p m4[1].call                          # 41
p m4[0].call                          # 4

# 6. `$~` home of a proc made in a block of a method that returned
def mk5 = [1].map { |a| proc { $~ && $~[0] } }[0]
def outer5 = mk5
def run5(x) = ("zzz" =~ /z/; x.call)
"abc" =~ /b/
p run5(outer5)                        # nil
p run5(mk5)                           # nil

# 7. the backtrace label of a proc whose home returned
def mk6 = proc { raise "boom" }
pr6 = mk6
begin
  pr6.call
rescue => e
  p e.backtrace_locations[0].label
end

# 8. `return` in an eval through a binding of a live method frame, with and without locals
def m7
  bd = binding
  eval("return 7", bd)
  8
end
p m7                                  # 7
def m8 = eval("return 9", binding)
p m8                                  # 9

# 9. the same frame reifies two depth-0 blocks: both outlive it and still name the owner
def m10(&b)
  [b, proc { __method__ }]
end
a10, c10 = m10 { }
p c10.call                            # :m10
p a10.call                            # nil

# 10. many reifications with GC pressure
def m11(&b) = b
acc = 0
2000.times { |i| acc += 1 if m11 { i }.call == i; "x" * 64 }
p acc                                 # 2000
