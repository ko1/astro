# 分割統治を 2 つ: 前半はクイックソート、後半はマージソート
def quicksort(a)
  return a if a.size <= 1
  pivot = a[a.size / 2]
  left = []
  mid = []
  right = []
  a.each do |x|
    if x < pivot
      left << x
    elsif x > pivot
      right << x
    else
      mid << x
    end
  end
  quicksort(left) + mid + quicksort(right)
end

def merge_sort(a)
  return a if a.size <= 1
  l = merge_sort(a[0, a.size / 2])
  r = merge_sort(a[a.size / 2..])
  out = []
  i = j = 0
  while i < l.size && j < r.size
    if l[i] <= r[j]
      out << l[i]; i += 1
    else
      out << r[j]; j += 1
    end
  end
  out.concat(l[i..]).concat(r[j..])
end

srand(2)
data = Array.new(3000) { rand(100000) }
q = quicksort(data)
m = merge_sort(data)
p q.first(5), q == m, q == data.sort
