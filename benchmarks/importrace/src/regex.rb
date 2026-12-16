text = "abc123def456ghi789jkl012" * 150
total = 0
lens = 0
re = /[0-9]+/
3000.times do
  found = text.scan(re)
  total += found.length
  found.each { |f| lens += f.length }
end
puts "total=#{total} lens=#{lens}"
