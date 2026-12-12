// errorrate.go -- combined-log error-rate analytics in Go.
// bufio.Scanner + regexp extraction + map aggregation.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"fmt"
	"os"
	"regexp"
	"sort"
	"strconv"
	"strings"
)

var lineRe = regexp.MustCompile(`^[^ ]+ - - \[[^\]]*\] "[^"]* ([^ ?][^ ?]*)(?:\?[^ ]*)? [^"]*" ([0-9]+) ([0-9]+) `)

type Agg struct {
	total  int64
	errors int64
	bytes  int64
}

func main() {
	path := "/tmp/opencode/combined.log"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	agg := make(map[string]*Agg)
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		m := lineRe.FindStringSubmatch(sc.Text())
		if m == nil {
			continue
		}
		st, _ := strconv.ParseInt(m[2], 10, 64)
		byt, _ := strconv.ParseInt(m[3], 10, 64)
		a, ok := agg[m[1]]
		if !ok {
			a = &Agg{}
			agg[m[1]] = a
		}
		a.total++
		a.bytes += byt
		if st >= 400 {
			a.errors++
		}
	}
	type row struct {
		key string
		a   *Agg
	}
	rows := make([]row, 0, len(agg))
	for k, a := range agg {
		rows = append(rows, row{k, a})
	}
	sort.Slice(rows, func(i, j int) bool {
		if rows[i].a.errors != rows[j].a.errors {
			return rows[i].a.errors > rows[j].a.errors
		}
		return rows[i].key < rows[j].key
	})
	var out strings.Builder
	for i := 0; i < 10 && i < len(rows); i++ {
		fmt.Fprintf(&out, "endpoint=%s total=%d errors=%d bytes=%d\n",
			rows[i].key, rows[i].a.total, rows[i].a.errors, rows[i].a.bytes)
	}
	fmt.Print(out.String())
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
