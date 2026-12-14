import ipaddress

t = 0
for _ in range(20000):
    t += int(ipaddress.IPv4Address("10.20.30.40"))
    t += ipaddress.ip_interface("192.168.1.0/24").network.prefixlen
    if ipaddress.ip_address("10.9.8.7") in ipaddress.ip_network("10.0.0.0/8"):
        t += 1
    if ipaddress.ip_address("172.16.5.4").is_private:
        t += 2
print(f"t={t}")
