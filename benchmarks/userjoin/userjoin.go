// userjoin.go -- two-section user join in Go.
// bufio.Scanner + strings.Split + map lookups/sums.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"fmt"
	"os"
	"sort"
	"strconv"
	"strings"
)

func main() {
	path := "/tmp/opencode/join.csv"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	names := make(map[int64]string)
	sums := make(map[int64]int64)
	phaseE := false
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		line := sc.Text()
		if line == "" {
			continue
		}
		if !phaseE && line == "E" {
			phaseE = true
			continue
		}
		parts := strings.Split(line, " ")
		if !phaseE {
			if len(parts) != 3 || parts[0] != "U" || parts[2] == "" {
				continue
			}
			id, err := strconv.ParseInt(parts[1], 10, 64)
			if err != nil || id < 1 || id > 100000 {
				continue
			}
			names[id] = parts[2]
		} else {
			if len(parts) != 2 {
				continue
			}
			id, err1 := strconv.ParseInt(parts[0], 10, 64)
			val, err2 := strconv.ParseInt(parts[1], 10, 64)
			if err1 != nil || err2 != nil || id < 1 || id > 100000 {
				continue
			}
			sums[id] += val
		}
	}
	type row struct {
		id  int64
		sum int64
	}
	rows := make([]row, 0, len(sums))
	for id, s := range sums {
		if s > 0 {
			rows = append(rows, row{id, s})
		}
	}
	sort.Slice(rows, func(i, j int) bool {
		if rows[i].sum != rows[j].sum {
			return rows[i].sum > rows[j].sum
		}
		return rows[i].id < rows[j].id
	})
	var out strings.Builder
	for i := 0; i < 10 && i < len(rows); i++ {
		fmt.Fprintf(&out, "%d %s %d\n", rows[i].id, names[rows[i].id], rows[i].sum)
	}
	fmt.Print(out.String())
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
