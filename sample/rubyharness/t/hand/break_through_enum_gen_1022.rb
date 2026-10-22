# A block's break passing through an Enumerator generator run (to_a / take) reaches the call that was given the block,
# and leaves no claim behind (ice_cube's each_occurrence: every later `loop { break v }` became LocalJumpError).
# A &b passed on without a Proc (kp_blk_passthru) and made into one further in breaks to the caller that got the literal.
def nt(t) = loop { break(t <= 3 ? t : nil) }
def m2 = loop { break 7 }
def en
  Enumerator.new do |y|
    t = 0
    loop do
      break unless (t0 = nt(t))
      y << (block_given? ? yield(t0) : t0)
      t = t0 + 1
    end
  end
end
def each_occ(&b) = (en(&b).to_a; self)
def conf
  each_occ { |t| break if t > 1 }
  :done
end
p nt(0)
p conf
p((m2 rescue $!), (nt(2) rescue $!), loop { break 5 })
p en.take(2), en.to_a

def a1(&b) = ([1, 2].each { |x| b.(x) }; :a1_end)
p(a1 { break :brk1 })
def a2(&b) = (pr = proc { |x| b.(x) }; [1].each(&pr); :a2_end)
p(a2 { break :brk2 })
def a3(&b) = (Enumerator.new { |y| b.(1) }.to_a; :a3_end)
p((a3 { break :brk3 } rescue $!))
def a4(&b) = (Enumerator.new { |y| b.(1) }.each { }; :a4_end)
p((a4 { break :brk4 } rescue $!))
def a5(&b) = (pr = proc { b.(1) }; pr.call; :a5_end)
p((a5 { break :brk5 } rescue $!))

def mm(&b) = b
pr = mm { break 1 }
p((pr.call rescue $!))
def mm2(&b) = mm(&b)
pr2 = mm2 { break 2 }
p((pr2.call rescue $!))
def mm3(&b) = mm3i(&b)
def mm3i(&b) = b.call
p(mm3 { break 3 })
def mm4(&b) = [1].each { mm3i(&b) }
p(mm4 { break 4 })

def en7(&b) = Enumerator.new { |y| t = 0; while t < 3; y << b.(t); t += 1; end }
def en7_call(&b) = (en7(&b).to_a; :not_reached)
p(en7_call { |t| break [:brk7, t] if t > 1 })
p((m2 rescue $!))
