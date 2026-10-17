# ENV: NUL / ASCII-incompatible names and values, frozen strings, ENV.freeze (2026-10-17)
%w[[] fetch delete key? assoc].each { |m| p [m, (ENV.send(m, "foo\0bar") rescue $!)] }
p((begin; ENV["foo\0bar"] = "x"; rescue => e; e; end), (begin; ENV["foo"] = "x\0y"; rescue => e; e; end), (ENV.fetch_values("foo\0bar") rescue $!))
p((ENV.freeze rescue $!).class, ENV.keys.all?(&:frozen?), ENV.values.all?(&:frozen?), ENV.to_h.first.map(&:frozen?), ENV["HOME"].frozen?)
k0 = nil; ENV.each { |k, v| k0 = [k.frozen?, v.frozen?]; break }; p k0
ENV.each_key { |k| p k.frozen?; break }; ENV.each_value { |v| p v.frozen?; break }
v = "\xa1\xa1".force_encoding("UTF-16LE"); p((ENV[v] rescue $!), (ENV["foo".force_encoding("ISO-2022-JP")] rescue $!), (begin; ENV["X_K"] = v; rescue => e; e; end))
