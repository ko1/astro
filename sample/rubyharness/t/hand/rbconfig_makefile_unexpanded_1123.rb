# RbConfig::MAKEFILE_CONFIG の *arch*dir は CRuby と同じ $(arch) / $(sitearch) の形のまま（展開済みの絶対パスにしない）、
# 展開すると CONFIG と一致する（test_rbconfig の test_archdirs / sitearchdirs / vendorarchdirs、11/23）
require "rbconfig"
mk = RbConfig::MAKEFILE_CONFIG
p mk.select { |k, _| /\A(?!site|vendor|archdir\z).*arch.*dir\z/ =~ k }.all? { |k, v| /\$\(arch|\$\(rubyarchprefix\)/ =~ v }
p mk.select { |k, _| /\A(site|vendor).*arch.*dir\z/ =~ k }.all? { |k, v| /\$\(sitearch|\$\(rubysitearchprefix\)/ =~ v }
dup = ->(h) { h.transform_values { |x| x.is_a?(String) ? x.dup : x } }
p RbConfig::CONFIG.select { |k, v| v.is_a?(String) && v.start_with?("/") && mk.key?(k) }
  .all? { |k, v| RbConfig.expand(mk[k].dup, dup.(mk)) == v }
