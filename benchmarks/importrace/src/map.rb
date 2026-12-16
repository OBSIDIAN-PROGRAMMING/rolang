keys = (0...300000).map { |i| "key#{i}" }
m = {}
keys.each_with_index { |k, i| m[k] = i }
s = 0
keys.each { |k| s += m.fetch(k, -1) }
puts "s=#{s}"
