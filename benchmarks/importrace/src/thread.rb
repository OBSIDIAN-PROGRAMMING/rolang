def work(x)
  s = 0
  i = 0
  while i < x
    s += i % 7
    i += 1
  end
  s
end
threads = (0...8).map { Thread.new { work(30000000) } }
s = threads.sum(&:value)
puts "s=#{s}"
