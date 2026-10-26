[-2**63, 2**63 - 1, 2**53 + 1, -(2**53) - 3].each do |s|
  t = Time.at(s).utc
  p [t.to_i == s, t.tv_sec, t.tv_nsec]
  u = Time.at(t.to_i, t.tv_nsec, :nanosecond).utc
  p [u == t, u.eql?(t), (u <=> t)]
end
p Time.at(2**63 - 1) == Time.at(2**63 - 2)
p Time.at(2**63 - 1) <=> Time.at(2**63 - 2)
