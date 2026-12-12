// ipv4agg.go -- IPv4 /24 aggregation in Go.
// bufio.Scanner + manual octet parsing + grid arrays.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"fmt"
	"os"
	"strings"
)

func parseOctets(s string) (int, int, bool) {
	// returns (o1*256+o2, bytes, ok) for "<ip> <status> <bytes>"
	parts := strings.Split(s, " ")
	if len(parts) != 3 {
		return 0, 0, false
	}
	ip := strings.Split(parts[0], ".")
	if len(ip) != 4 {
		return 0, 0, false
	}
	oct := make([]int, 4)
	for i, p := range ip {
		if p == "" || len(p) > 3 {
			return 0, 0, false
		}
		v := 0
		for j := 0; j < len(p); j++ {
			c := p[j]
			if c < '0' || c > '9' {
				return 0, 0, false
			}
			v = v*10 + int(c-'0')
		}
		if v > 255 {
			return 0, 0, false
		}
		oct[i] = v
	}
	for _, tok := range parts[1:] {
		if tok == "" {
			return 0, 0, false
		}
		for j := 0; j < len(tok); j++ {
			if tok[j] < '0' || tok[j] > '9' {
				return 0, 0, false
			}
		}
	}
	byt := 0
	for j := 0; j < len(parts[2]); j++ {
		byt = byt*10 + int(parts[2][j]-'0')
	}
	return oct[0]*256 + oct[1], byt, true
}

func main() {
	path := "/tmp/opencode/ipv4.log"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	var counts [65536]int64
	var sums [65536]int64
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		sub, byt, ok := parseOctets(sc.Text())
		if !ok {
			continue
		}
		counts[sub]++
		sums[sub] += int64(byt)
	}
	subnets := 0
	for i := 0; i < 65536; i++ {
		if counts[i] > 0 {
			subnets++
		}
	}
	var out strings.Builder
	fmt.Fprintf(&out, "subnets=%d\n", subnets)
	var used [65536]bool
	for printed := 0; printed < 10 && printed < subnets; printed++ {
		best := -1
		for i := 0; i < 65536; i++ {
			if counts[i] == 0 || used[i] {
				continue
			}
			if best < 0 || counts[i] > counts[best] {
				best = i
			}
		}
		used[best] = true
		fmt.Fprintf(&out, "subnet=%d.%d.0.0 count=%d bytes=%d\n", best/256, best%256, counts[best], sums[best])
	}
	fmt.Print(out.String())
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
