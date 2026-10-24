# Time#- is the exact rational difference rounded once to a Float: (sec diff) + (ns diff)/1e9 in double rounds twice
# (dry-effects' current_time spec compared `t2 - t1` with a literal and got 1 ulp off)
t1 = Time.at(1_700_000_000, 123_456_789, :nsec)
t2 = Time.at(1_700_000_001, 223_456_789, :nsec)
p t2 - t1, t1 - t2
p Time.at(1_700_000_000, 999_999_999, :nsec) - Time.at(1_700_000_000, 1, :nsec)
p Time.at(0, 300_000_000, :nsec) - Time.at(0, 100_000_000, :nsec)
p Time.at(5, 1, :nsec) - Time.at(5, 0, :nsec)
p Time.at(10**10) - Time.at(0)
p((Time.at(1, 1, :nsec) - Time.at(0)).class)
