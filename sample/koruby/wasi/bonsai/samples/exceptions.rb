# 例外で巻き戻す: raise / rescue / ensure / retry と catch / throw
class Overdrawn < StandardError
  attr_reader :short

  def initialize(short)
    @short = short
    super("short by #{short}")
  end
end

class Account
  attr_reader :balance, :log

  def initialize(balance)
    @balance, @log = balance, []
  end

  def withdraw(n)
    raise ArgumentError, "bad amount" if n <= 0
    raise Overdrawn.new(n - @balance) if n > @balance
    @balance -= n
  ensure
    @log << n
  end
end

acct = Account.new(1000)
stats = Hash.new(0)
srand(5)
3000.times do
  tries = 0
  begin
    tries += 1
    acct.withdraw(rand(-20..60))
    stats[:ok] += 1
  rescue Overdrawn => e
    stats[:overdrawn] += 1
    acct.instance_variable_set(:@balance, acct.balance + e.short + 500)
    retry if tries < 3
  rescue ArgumentError
    stats[:bad] += 1
  end
end

found = catch(:found) do
  acct.log.each_with_index { |n, i| throw :found, i if n == 59 }
  nil
end
p stats.sort.to_h
puts "balance #{acct.balance}, log #{acct.log.size}, first 59 at #{found}"
