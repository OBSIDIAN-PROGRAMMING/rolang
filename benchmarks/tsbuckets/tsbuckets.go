// tsbuckets.go -- per-host timestamp buckets in Go.
// bufio.Scanner + time.Parse(RFC3339) + grid aggregation.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"fmt"
	"os"
	"strconv"
	"strings"
	"time"
)

type Agg struct {
	count int64
	sum   int64
	first int64
	last  int64
}

func main() {
	path := "/tmp/opencode/ts.log"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	var agg [120]Agg
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		line := sc.Text()
		parts := strings.Split(line, " ")
		if len(parts) != 3 {
			continue
		}
		host, tss, vss := parts[0], parts[1], parts[2]
		if !strings.HasPrefix(host, "web-") {
			continue
		}
		hid64, err := strconv.ParseInt(host[4:], 10, 64)
		if err != nil || hid64 < 0 || hid64 >= 120 {
			continue
		}
		tm, err := time.Parse(time.RFC3339, tss)
		if err != nil {
			continue
		}
		val, err := strconv.ParseInt(vss, 10, 64)
		if err != nil {
			continue
		}
		epoch := tm.Unix()
		a := &agg[hid64]
		if a.count == 0 {
			a.first = epoch
			a.last = epoch
		}
		a.count++
		a.sum += val
		if epoch < a.first {
			a.first = epoch
		}
		if epoch > a.last {
			a.last = epoch
		}
	}
	var out strings.Builder
	for id := 0; id < 120; id++ {
		a := &agg[id]
		if a.count == 0 {
			continue
		}
		line := fmt.Sprintf("host=web-%02d count=%d sum=%d span=%d\n", id, a.count, a.sum, a.last-a.first)
		out.WriteString(line)
		fmt.Print(line)
	}
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
