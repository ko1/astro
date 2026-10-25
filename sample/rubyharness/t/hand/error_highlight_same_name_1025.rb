# error_highlight: a NameError name used twice on its line points at the first (2026-10-25).
[1].each do |s|
  e = 1
end
begin
  p e.backtrace, e.message
rescue NameError => ex
  p ErrorHighlight.spot(ex)&.slice(:first_column, :last_column)
end
begin
  p zz(1) + zz(2)
rescue NoMethodError, NameError => ex
  p ErrorHighlight.spot(ex)&.slice(:first_column, :last_column)
end
