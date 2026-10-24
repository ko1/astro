# Date#== is Comparable's, through #<=>: a #<=> a program defines decides it (ActiveSupport's DateTime#<=> takes a
# Time through to_datetime; koruby's own Date#== only compared Dates)
require "date"
d = Date.new(2016, 1, 1)
p d == Date.new(2016, 1, 1), d == DateTime.new(2016, 1, 1), d == DateTime.new(2016, 1, 1, 1), d == d.ajd, d == 1, d == nil
class DateTime
  def <=>(other) = other.respond_to?(:to_datetime) ? (super(other.to_datetime) rescue nil) : super
end
p DateTime.civil(2016, 4, 23, 14, 11, 12) == Time.utc(2016, 4, 23, 14, 11, 12), Date.instance_method(:==).owner
