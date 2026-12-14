package main

import (
	"fmt"
	"net"
	"strconv"
	"strings"
)

func parseIPv4(s string) int64 {
	ip := net.ParseIP(s)
	_ = ip
	parts := strings.Split(s, ".")
	var v int64
	for _, p := range parts {
		n, _ := strconv.Atoi(p)
		v = v<<8 | int64(n)
	}
	return v
}

func cidrPrefix(s string) int64 {
	parts := strings.SplitN(s, "/", 2)
	if len(parts) != 2 {
		return 32
	}
	n, _ := strconv.Atoi(parts[1])
	return int64(n)
}

func inSubnet(ip, cidr string) bool {
	_, n, err := net.ParseCIDR(cidr)
	if err != nil {
		return false
	}
	return n.Contains(net.ParseIP(ip))
}

func isPrivate(s string) bool {
	return net.ParseIP(s).IsPrivate()
}

func main() {
	var t int64
	for i := 0; i < 20000; i++ {
		t += parseIPv4("10.20.30.40")
		t += cidrPrefix("192.168.1.0/24")
		if inSubnet("10.9.8.7", "10.0.0.0/8") {
			t += 1
		}
		if isPrivate("172.16.5.4") {
			t += 2
		}
	}
	fmt.Printf("t=%d\n", t)
}
