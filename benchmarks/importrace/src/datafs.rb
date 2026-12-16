tot = 0
usum = 0
rows = 0
first = true
File.foreach("/tmp/importrace_data.csv") do |line|
  if first
    first = false
    next
  end
  p = line.chomp.split(",")
  next if p.length < 3
  usum += p[1].to_i
  tot += p[2].to_i
  rows += 1
end
avg = rows > 0 ? usum.to_f / rows : 0.0
puts "rows=#{rows} total=#{tot} avg2=#{sprintf('%.2f', avg)}"
