red = "\e[31m"
blue = "\e[44m"
reset = "\e[0m"
yellow = "\e[93m"
parts = []
200000.times { parts << "#{red}red #{blue} on blue#{reset} and bright #{yellow}" }
t = parts.sum(&:length)
puts "t=#{t}"
