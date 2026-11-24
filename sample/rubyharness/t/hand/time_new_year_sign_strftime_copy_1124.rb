# Time.new(str) の「year must be 4 or more digits」は符号も見せる（+00）。strftime は zone の #abbr が書式を書き換えても呼んだ時の書式で（CRuby は写しを読む。test_time の test_new_from_string / test_strftime_drop_bytes_from_format、11/24）
fmt = "x" * 10 + "%Z"
zone = Object.new
zone.define_singleton_method(:utc_to_local) { |t| t }
zone.define_singleton_method(:local_to_utc) { |t| t }
zone.define_singleton_method(:abbr) { |t| fmt[0, 5] = ""; "ZZ" }
p Time.at(0, in: zone).strftime(fmt), fmt
p Time.at(0).utc.strftime("%Y %Z")
%w[+00 -1 000 00].each { |s| p((Time.new(s) rescue $!.message)) }
