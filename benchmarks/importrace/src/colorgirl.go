package main

import "fmt"

func main() {
	red := "\x1b[31m"
	blue := "\x1b[44m"
	reset := "\x1b[0m"
	yellow := "\x1b[93m"
	parts := make([]string, 0, 200000)
	for i := 0; i < 200000; i++ {
		parts = append(parts, fmt.Sprintf("%sred %s on blue%s and bright %s", red, blue, reset, yellow))
	}
	var t int64
	for _, p := range parts {
		t += int64(len(p))
	}
	fmt.Printf("t=%d\n", t)
}
