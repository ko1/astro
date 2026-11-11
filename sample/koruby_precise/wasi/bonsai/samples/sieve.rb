# エラトステネスの篩: while と配列だけ（内側のループがずっと光る）
def sieve(n)
  flags = Array.new(n + 1, true)
  flags[0] = flags[1] = false
  i = 2
  while i * i <= n
    if flags[i]
      j = i * i
      while j <= n
        flags[j] = false
        j += i
      end
    end
    i += 1
  end
  primes = []
  flags.each_with_index { |f, k| primes << k if f }
  primes
end

ps = sieve(200_000)
puts "#{ps.size} primes"
p ps.last(5)
twins = ps.each_cons(2).count { |a, b| b - a == 2 }
puts "#{twins} twin pairs"
