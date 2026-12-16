# bench.rb -- the Ruby entry in the benchmarks/ speed test (see bench.ro).
def fib(n)
  return n if n < 2

  fib(n - 1) + fib(n - 2)
end

def sieve(n)
  is_prime = Array.new(n + 1, true)
  p = 2
  while p * p <= n
    if is_prime[p]
      m = p * p
      while m <= n
        is_prime[m] = false
        m += p
      end
    end
    p += 1
  end
  count = 0
  sum = 0
  (2..n).each do |i|
    if is_prime[i]
      count += 1
      sum += i
    end
  end
  count * 100000000 + sum % 100000000
end

def mandel(w, h, max_iter)
  total = 0
  (0...h).each do |y|
    (0...w).each do |x|
      cx = x * 3.5 / w - 2.5
      cy = y * 3.5 / h - 1.75
      zx = 0.0
      zy = 0.0
      iter = 0
      while zx * zx + zy * zy <= 4.0 && iter < max_iter
        nx = zx * zx - zy * zy + cx
        zy = 2.0 * zx * zy + cy
        zx = nx
        iter += 1
      end
      total += iter
    end
  end
  total
end

puts "fib=#{fib(32)}"
puts "sieve=#{sieve(5000000)}"
puts "mandel=#{mandel(600, 600, 200)}"
