require "ipaddr"
t = 0
20000.times do
  t += IPAddr.new("10.20.30.40").to_i
  t += IPAddr.new("192.168.1.0/24").prefix
  t += 1 if IPAddr.new("10.0.0.0/8").include?(IPAddr.new("10.9.8.7"))
  t += 2 if IPAddr.new("172.16.5.4").private?
end
puts "t=#{t}"
