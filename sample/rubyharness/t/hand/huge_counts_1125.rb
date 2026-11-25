# 巨大な数の pack/unpack の個数と sprintf の N$ の桁あふれ（todo「巨大な値の引数」4,5、11/25）
a = "ab".force_encoding("US-ASCII"); b = 1
p "#{a}#{b}".encoding
