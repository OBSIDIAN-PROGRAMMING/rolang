// usersum.go -- per-user sums in Go.
// bufio.Scanner + strings.Split + ParseInt + map aggregation.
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

type Agg struct {
	count int64
	sum   int64
	max   int64
}

func main() {
	path := "/tmp/opencode/usersum.csv"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	agg := make(map[int64]*Agg)
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		parts := strings.Split(sc.Text(), " ")
		if len(parts) != 3 {
			continue
		}
		if _, err := strconv.ParseInt(parts[0], 10, 64); err != nil {
			continue
		}
		uid, err1 := strconv.ParseInt(parts[1], 10, 64)
		val, err2 := strconv.ParseInt(parts[2], 10, 64)
		if err1 != nil || err2 != nil || uid < 1 || uid > 50000 {
			continue
		}
		a, ok := agg[uid]
		if !ok {
			a = &Agg{}
			agg[uid] = a
		}
		a.count++
		a.sum += val
		if val > a.max {
			a.max = val
		}
	}
	type row struct {
		id int64
		a  *Agg
	}
	rows := make([]row, 0, len(agg))
	for id, a := range agg {
		rows = append(rows, row{id, a})
	}
	sort.Slice(rows, func(i, j int) bool {
		if rows[i].a.sum != rows[j].a.sum {
			return rows[i].a.sum > rows[j].a.sum
		}
		return rows[i].id < rows[j].id
	})
	var out strings.Builder
	for i := 0; i < 10 && i < len(rows); i++ {
		fmt.Fprintf(&out, "user=%d count=%d sum=%d max=%d\n", rows[i].id, rows[i].a.count, rows[i].a.sum, rows[i].a.max)
	}
	fmt.Print(out.String())
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
