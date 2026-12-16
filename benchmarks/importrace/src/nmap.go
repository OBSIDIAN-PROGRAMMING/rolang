package main

import (
	"fmt"
	"os/exec"
	"strings"
)

func main() {
	out, _ := exec.Command("nmap", "-p", "22,80,443", "--open", "-T4", "127.0.0.1").Output()
	s := string(out)
	fmt.Printf("p22=%v p80=%v p443=%v len=%v\n",
		strings.Contains(s, "22/tcp"), strings.Contains(s, "80/tcp"),
		strings.Contains(s, "443/tcp"), len(s) > 0)
}
