package main

import (
	"bufio"
	"fmt"
	"os"
	"strconv"
	"strings"
)

func main() {
	f, err := os.Open("/tmp/importrace_data.csv")
	if err != nil { panic(err) }
	defer f.Close()
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 1<<20), 1<<20)
	var tot, usum, rows int64
	first := true
	for sc.Scan() {
		if first { first = false; continue }
		parts := strings.Split(sc.Text(), ",")
		if len(parts) < 3 { continue }
		u, _ := strconv.ParseInt(parts[1], 10, 64)
		r, _ := strconv.ParseInt(parts[2], 10, 64)
		usum += u; tot += r; rows++
	}
	avg := 0.0
	if rows > 0 { avg = float64(usum) / float64(rows) }
	fmt.Printf("rows=%d total=%d avg2=%.2f\n", rows, tot, avg)
}
