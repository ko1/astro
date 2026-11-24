# ENV.replace は組を検査しながら順に入れ、最後に言及の無い名前を消す（env_replace）: 途中の例外の前の組は残り、削除は起きない。名前はバイト列で突き合わせる（11/24）
ENV["KZ_KEEP"] = "k"; ENV["KZ_OLD"] = "o"
before = ENV.to_hash
p((ENV.replace(before.merge("KZ_NEW" => "1", Object.new => "x")) rescue [$!.class, $!.message]))
p ENV["KZ_NEW"], ENV["KZ_OLD"], ENV["KZ_KEEP"]
ENV.replace(before.reject { |k, _| k == "KZ_OLD" })
p ENV["KZ_OLD"], ENV["KZ_KEEP"], ENV.key?("KZ_NEW")
key = "KZ_ÜBER"; ENV[key] = "v"
ENV.replace(ENV.to_hash.merge(key.b => "bin"))
p ENV[key]
p ENV.replace(ENV).equal?(ENV)
